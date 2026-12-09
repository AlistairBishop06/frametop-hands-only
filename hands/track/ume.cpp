#include "ume.h"

#include <chrono>
#include <dlfcn.h>

namespace {
bool has_files(const std::filesystem::path &dir, std::initializer_list<const char *> files) {
    return std::all_of(files.begin(), files.end(), [&](const char *file) {
        std::error_code error;
        return std::filesystem::is_regular_file(dir / file, error);
    });
}
}

UmeTracker::~UmeTracker() {
    if (engine_) close_(engine_);
    if (library_) dlclose(library_);
}

bool UmeTracker::open(const std::filesystem::path &runtime, const std::filesystem::path &home,
                      const std::string &choice, const std::string &preset, int threads,
                      const std::map<std::string, Camera> &cameras, std::string &error) {
    for (const char *name : {"slam_left", "slam_right", "upper_left", "upper_right"})
        if (const auto it = cameras.find(name); it != cameras.end()) cameras_.push_back(it->second);
    if (cameras_.empty()) {
        error = "UmeFrame needs a calibrated mono camera";
        return false;
    }
    std::vector<UmeCamera> rig;
    for (const auto &cam : cameras_) {
        UmeCamera out{cam.name.c_str(), cam.width, cam.height, cam.fx, cam.fy, cam.cx, cam.cy,
                      {cam.k[0], cam.k[1], cam.k[2], cam.k[3]}, {}};
        for (int row = 0; row < 3; ++row) {
            std::copy_n(cam.R[row], 3, out.camera_to_head[row]);
            out.camera_to_head[row][3] = cam.origin[row];
        }
        rig.push_back(out);
    }
    images_.resize(rig.size());
    struct Candidate { const char *model, *label; std::filesystem::path directory; };
    std::vector<Candidate> candidates;
    const auto cache = home / ".cache/framehands/models/ume";
    const auto upstream = home / ".local/share/frame-hand-tracking/models/umetrack";
    if (choice == "auto" || choice == "quest3") {
        for (const auto &dir : {cache / "quest3", upstream}) {
            if (has_files(dir, {"hand_model.json", "fwdpe_1view_int8.onnx", "fwdpe_2view_int8.onnx"}))
                candidates.push_back({"meta_int8", "Quest 3 (UmeFrame, INT8)", dir});
            if (has_files(dir, {"hand_model.json", "fwdpe_1view.onnx", "fwdpe_2view.onnx"}))
                candidates.push_back({"meta", "Quest 3 (UmeFrame, float)", dir});
        }
    }
    if (choice == "auto" || choice == "umetrack") {
        for (const auto &dir : {cache / "umetrack", upstream})
            if (has_files(dir, {"umetrack_1view_int8.onnx", "umetrack_2view_int8.onnx"}) &&
                (has_files(dir, {"umetrack_hand_model.json"}) || has_files(dir, {"hand_model.json"})))
                candidates.push_back({"int8", "UmeTrack (UmeFrame, INT8)", dir});
    }
    if (choice == "mediapipe") candidates.push_back({"mediapipe", "MediaPipe (UmeFrame)", runtime / "models"});
    if (candidates.empty()) {
        if (choice != "auto") error = "model files are missing (see hands/README.md for the model folder)";
        return false;
    }
    library_ = dlopen((runtime / "libfh_ume.so").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library_) {
        error = dlerror();
        return false;
    }
    const auto open_ = reinterpret_cast<decltype(&fh_ume_open_v1)>(dlsym(library_, "fh_ume_open_v1"));
    close_ = reinterpret_cast<decltype(close_)>(dlsym(library_, "fh_ume_close"));
    reset_ = reinterpret_cast<decltype(reset_)>(dlsym(library_, "fh_ume_reset"));
    step_ = reinterpret_cast<decltype(step_)>(dlsym(library_, "fh_ume_step_v1"));
    if (!open_ || !close_ || !reset_ || !step_) {
        error = "UmeFrame engine has an incompatible interface";
        return false;
    }
    for (const auto &candidate : candidates) {
        char message[1024]{};
        engine_ = open_(rig.data(), rig.size(), candidate.directory.c_str(), (runtime / "models").c_str(),
                        candidate.model, preset.c_str(), threads, message, sizeof message);
        if (engine_) {
            name_ = candidate.label;
            return true;
        }
        std::fprintf(stderr, "%s could not load models in %s: %s\n", candidate.label, candidate.directory.c_str(), message);
    }
    error = "no requested UmeFrame model could load";
    return false;
}

void UmeTracker::reset() {
    reset_(engine_);
    hands_ = {};
}

bool UmeTracker::step(const std::map<std::string, Image> &images, uint64_t capture, uint64_t now,
                      skel::Skeleton &skeleton, bool fit, std::vector<const Hand *> &active,
                      std::vector<Seen> *flag_views) {
    const auto start = std::chrono::steady_clock::now();
    views_ = 0;
    for (size_t i = 0; i < cameras_.size(); ++i) {
        if (const auto it = images.find(cameras_[i].name); it != images.end()) {
            const auto &frame = it->second;
            images_[i] = {frame.data, frame.width, frame.height, frame.stride};
            ++views_;
        } else images_[i] = {};
    }
    float head[3][4];
    UmeHand output[2]{};
    if (!step_(engine_, images_.data(), int64_t(capture), head_.At(capture, now, head) ? head : nullptr, output))
        return false;

    for (int side = 0; side < 2; ++side) {
        auto &hand = hands_[side];
        if (!output[side].tracked) continue;
        const int64_t gap = int64_t(capture) - hand.seen_ns;
        if (!hand.id || gap <= 0 || gap > 250'000'000) {
            hand = {};
            hand.id = next_id_++;
            ++stats.created;
        }
        hand.side = side;
        hand.right_score = side;
        hand.has_pts = true;
        hand.ume = true;
        // The backend may use different cameras for each hand. It reports a
        // native model pose, with no stereo residual or per-hand view mask.
        hand.nviews = 1;
        for (int j = 0; j < 21; ++j) {
            const auto &p = output[side].joints[j];
            hand.pts[j] = hand.smooth[j] = {p[0], p[1], p[2]};
        }
        const auto palm = (hand.pts[0] + hand.pts[5] + hand.pts[9] + hand.pts[13] + hand.pts[17]) * 0.2;
        if (hand.frames) hand.speed = 0.5 * (hand.speed + std::min(norm(palm - hand.last_palm) * (1e9 / gap), 5.0));
        hand.last_palm = palm;
        hand.seen_ns = int64_t(capture);
        ++hand.frames;
        if (fit) {
            const int signed_side = side ? 1 : -1;
            V3 model[21];
            std::copy_n(hand.pts, 21, model);
            if (skeleton.calibration(signed_side).settled() == 1) {
                const auto shape = skeleton.shape(signed_side, hand.scale);
                for (int j = 1; j < 21; ++j) {
                    const int parent = j % 4 == 1 ? 0 : j - 1;
                    const V3 bone = hand.pts[j] - hand.pts[parent];
                    const double length = norm(bone);
                    model[j] = model[parent] + (length > 1e-6 ?
                        bone * (shape.len[j - 1] / length) : bone);
                }
            }
            skeleton.observe(hand.fit, model, signed_side, -1, int64_t(capture));
        }
        active.push_back(&hand);
        if (!flag_views) continue;
        for (size_t i = 0; i < cameras_.size(); ++i) {
            if (!images_[i].data) continue;
            const auto &cam = cameras_[i];
            Seen view;
            view.cam = cam.name;
            view.hand = hand.id;
            view.lm.right = side;
            view.lm.presence = 1;
            int inside = 0;
            for (int j = 0; j < 21; ++j) {
                double depth = 0;
                const auto uv = cam.project(hand.pts[j], &depth);
                view.lm.pts[j] = uv;
                inside += depth > 0 && uv[0] >= 0 && uv[0] < cam.width && uv[1] >= 0 && uv[1] < cam.height;
            }
            if (inside < 11) continue;
            view.roi = roi_from_points(view.lm.pts);
            flag_views->push_back(std::move(view));
        }
    }
    ++stats.sets;
    stats.step_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return true;
}
