#include "ume.h"

#include <chrono>
#include <dlfcn.h>
#include <string_view>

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
    for (const char *name : kUmeCameras)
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
                candidates.push_back({"meta_int8", "Quest 3 (UmeFrame)", dir});
            if (has_files(dir, {"hand_model.json", "fwdpe_1view.onnx", "fwdpe_2view.onnx"}))
                candidates.push_back({"meta", "Quest 3 (UmeFrame)", dir});
        }
    }
    if (choice == "auto" || choice == "umetrack") {
        for (const auto &dir : {cache / "umetrack", upstream, runtime / "models/umetrack"})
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
    step_ = reinterpret_cast<decltype(step_)>(dlsym(library_, "fh_ume_step_v3"));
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
            stereo_acquisition_ = std::string_view(candidate.model) == "int8";
            refine_fingers_ = preset == "quality" && std::string_view(candidate.model) != "mediapipe";
            std::fprintf(stderr, "%s model files: %s\n", name_, candidate.directory.c_str());
            return true;
        }
        std::fprintf(stderr, "%s could not load %s models in %s: %s\n", candidate.label, candidate.model,
                     candidate.directory.c_str(), message);
    }
    error = "no requested UmeFrame model could load";
    return false;
}

void UmeTracker::reset() {
    reset_(engine_);
    hands_ = {};
    fingers_ = {};
    last_probe_ = {};
}

bool UmeTracker::observe_fingers(const V3 (&model)[21], UmeFingers &fingers, int64_t capture) {
    struct View {
        const Camera *camera;
        Image image;
        Roi roi;
        V3 ray;
        double score;
    };
    std::vector<View> candidates;
    const auto palm = mercury_tracking::palm_axes(model);
    for (size_t i = 0; i < cameras_.size(); ++i) {
        if (!images_[i].data) continue;
        const auto &cam = cameras_[i];
        const auto &im = images_[i];
        V2 pixels[21];
        int visible = 0;
        for (int j = 0; j < 21; ++j) {
            double depth = 0;
            pixels[j] = cam.project(model[j], &depth);
            visible += depth > 0 && pixels[j][0] >= 4 && pixels[j][0] < im.width - 4 &&
                       pixels[j][1] >= 4 && pixels[j][1] < im.height - 4;
        }
        if (visible < 18) continue;
        const Roi roi = roi_from_points(pixels);
        if (roi.size < 60 || roi.size > im.width * 1.4) continue;
        const V3 ray = unit(model[0] - cam.origin);
        const double facing = std::abs(dot(ray, palm.normal));
        candidates.push_back({&cam, {im.data, im.width, im.height, im.stride}, roi, ray, 2 * visible + 5 * facing});
    }
    const View *best[2]{};
    double score = 0;
    for (size_t i = 0; i < candidates.size(); ++i)
        for (size_t j = i + 1; j < candidates.size(); ++j) {
            const auto &a = candidates[i], &b = candidates[j];
            const double cross = norm(mercury_tracking::cross(a.ray, b.ray));
            if (cross < 0.13) continue;
            const double value = a.score + b.score + 12 * cross;
            if (value > score) best[0] = &a, best[1] = &b, score = value;
        }
    if (!best[1]) return false;

    Landmarks found[2];
    std::vector<std::function<void()>> jobs;
    for (int i = 0; i < 2; ++i)
        jobs.emplace_back([&, i] { found[i] = nets_.landmarks(best[i]->image, best[i]->roi); });
    pool_.run(jobs);
    if (found[0].presence < 0.83 || found[1].presence < 0.83) return true;

    mercury_tracking::ObservedJoint seen[21];
    const Camera &a = *best[0]->camera, &b = *best[1]->camera;
    for (int j = 0; j < 21; ++j) {
        const auto in_image = [&](int i) {
            const auto &p = found[i].pts[j];
            return p[0] >= 0 && p[0] < best[i]->image.width && p[1] >= 0 && p[1] < best[i]->image.height;
        };
        if (!in_image(0) || !in_image(1)) continue;
        // A deeply curled fingertip can be well away from a model that
        // predicted it straight. Its knuckle still has to match the palm.
        const double radius = j == 0 ? 0.030 : 0.030 + 0.018 * ((j - 1) % 4);
        seen[j].valid = mercury_tracking::stereo_landmark(a.origin, b.origin, a.ray(found[0].pts[j]),
                                                        b.ray(found[1].pts[j]), model[j], radius, seen[j].point);
    }
    fingers.observe(model, seen, capture);
    return true;
}

bool UmeTracker::needs_seed(int side, int64_t capture) const {
    return !hands_[side].id || capture - hands_[side].seen_ns > 120'000'000;
}

bool UmeTracker::needs_stereo_acquisition(int64_t capture) const {
    return stereo_acquisition_ && (needs_seed(0, capture) || needs_seed(1, capture));
}

bool UmeTracker::step(const std::map<std::string, Image> &images, uint64_t capture, uint64_t now,
                      skel::Skeleton &skeleton, bool fit, const std::vector<const Hand *> &acquired,
                      std::vector<const Hand *> &active,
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
    UmeHand seeds[2]{};
    if (stereo_acquisition_ && views_ >= 2) {
        double best_residual[2]{0.025, 0.025};
        for (const Hand *hand : acquired) {
            const int side = hand->right();
            if (!needs_seed(side, int64_t(capture)) || hand->nviews < 2 ||
                !(hand->residual >= 0 && hand->residual < best_residual[side])) continue;
            const auto finite = [](V3 p) {
                return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
            };
            if (!std::all_of(std::begin(hand->pts), std::end(hand->pts), finite)) continue;
            auto &seed = seeds[side];
            seed.tracked = true;
            best_residual[side] = hand->residual;
            for (size_t j = 0; j < 21; ++j)
                for (size_t axis = 0; axis < 3; ++axis) seed.joints[j][axis] = float(hand->pts[j][axis]);
        }
    }
    float head[3][4];
    UmeHand output[2]{};
    int view_counts[2]{};
    if (!step_(engine_, images_.data(), int64_t(capture), head_.At(capture, now, head) ? head : nullptr,
               seeds, output, view_counts))
        return false;

    int probe = -1;
    const double infer_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (fit && refine_fingers_ && views_ >= 2 && infer_ms + probe_ms_ < 25) {
        for (int side = 0; side < 2; ++side)
            if (output[side].tracked && int64_t(capture) - last_probe_[side] >= 62'000'000 &&
                (probe < 0 || last_probe_[side] < last_probe_[probe])) probe = side;
    }
    for (int side = 0; side < 2; ++side) {
        auto &hand = hands_[side];
        if (!output[side].tracked) continue;
        const int64_t gap = int64_t(capture) - hand.seen_ns;
        if (!hand.id || gap <= 0 || gap > 250'000'000) {
            hand = {};
            fingers_[side] = {};
            hand.id = next_id_++;
            ++stats.created;
        }
        hand.side = side;
        hand.right_score = side;
        hand.has_pts = true;
        hand.ume = true;
        // Use the views that solved this hand, which can differ from the cameras available to the tracker.
        hand.nviews = std::max(1, view_counts[side]);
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
            if (side == probe) {
                last_probe_[side] = int64_t(capture);
                const auto began = std::chrono::steady_clock::now();
                if (observe_fingers(hand.pts, fingers_[side], int64_t(capture))) {
                    const double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - began).count();
                    probe_ms_ += 0.2 * (std::min(18.0, ms) - probe_ms_);
                    ++stats.hand_batches;
                    stats.hand_ms += ms;
                }
            }
            if (refine_fingers_) fingers_[side].apply(model, int64_t(capture));
            if (skeleton.calibration(signed_side).settled() == 1) {
                const auto shape = skeleton.shape(signed_side, hand.scale);
                for (int j = 20; j >= 1; --j) {
                    const int parent = j % 4 == 1 ? 0 : j - 1;
                    const V3 bone = model[j] - model[parent];
                    const double length = norm(bone);
                    model[j] = length > 1e-6 ?
                        bone * (shape.len[j - 1] / length) : bone;
                }
                for (int j = 1; j < 21; ++j) model[j] = model[j] + model[j % 4 == 1 ? 0 : j - 1];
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
