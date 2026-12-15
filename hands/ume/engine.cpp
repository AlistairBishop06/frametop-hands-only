#include "engine.h"
#include "head_pose_mode.h"

#include "backends/backend.h"
#include "backends/mediapipe/hand_fusion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string_view>

#define EXPORT __attribute__((visibility("default")))

namespace {
struct Engine {
    fht::CameraRig rig;
    fht::Config config;
    std::string backend;
    std::unique_ptr<fht::Backend> tracker;
    fht::BackendInput input;
    UmeHeadPoseMode head_pose;

    bool start(std::string &error) {
        auto next = fht::make_backend(backend);
        if (!next || !next->init(rig, config, error)) return false;
        tracker = std::move(next);
        return true;
    }
};

template<class T>
fht::Pose pose(const T (&m)[3][4]) {
    const auto column = [&](int c) { return fht::Vec3{float(m[0][c]), float(m[1][c]), float(m[2][c])}; };
    // Capture-time interpolation blends two matrices. Restore an orthonormal basis.
    const auto x = fht::normalize(column(0), {1, 0, 0});
    const auto z = fht::normalize(fht::cross(x, column(1)), {0, 0, 1});
    return {column(3), fht::quat_from_basis(x, fht::cross(z, x), z)};
}
}

extern "C" EXPORT void *fh_ume_open_v1(const UmeCamera *cameras, size_t count, const char *models,
                                       const char *detector, const char *model, const char *preset,
                                       int threads, char *error, size_t error_size) {
    try {
        auto engine = std::make_unique<Engine>();
        for (size_t i = 0; i < count; ++i) {
            const auto &cam = cameras[i];
            auto &out = engine->rig.cameras.emplace_back();
            out.name = cam.name;
            out.width = cam.width;
            out.height = cam.height;
            out.kb4 = {cam.fx, cam.fy, cam.cx, cam.cy, {cam.k[0], cam.k[1], cam.k[2], cam.k[3]}};
            out.head_from_camera = pose(cam.camera_to_head);
            out.calibrated = out.kb4.valid() && out.width > 0 && out.height > 0;
        }
        engine->input.frames.reserve(count);
        const std::string choice = model;
        const std::string_view performance = preset;
        auto &cfg = engine->config;
        engine->backend = choice == "mediapipe" ? "mediapipe" : "umetrack";
        cfg.set("umetrack_model", choice);
        cfg.set("umetrack_models", models);
        cfg.set("mediapipe_models", detector);
        cfg.set("mediapipe_meta_detector_model", std::string(models) + "/det_v81_int8.onnx");
        cfg.set("umetrack_threads", std::to_string(std::clamp(threads, 1, 2)));
        if (choice == "int8") cfg.set("mediapipe_hand_finder", "palm");
        const char *suffix = choice == "meta" ? ".onnx" : "_int8.onnx";
        const char *prefix = choice == "int8" ? "umetrack_" : "fwdpe_";
        const auto folder = std::filesystem::path(models);
        if (!std::filesystem::is_regular_file(folder / (std::string(prefix) + "scale" + suffix)))
            cfg.set("umetrack_hand_scale", "1");
        if (performance != "power") {
            cfg.set("umetrack_half_rate", "0");
            cfg.set("umetrack_low_hand_m", "0");
        }
        // Retain UmeFrame's real camera-frame tracking. FrameHands runs its own
        // interpolation, gesture thresholds and prediction from measured poses.
        if (performance == "quality" && (choice == "meta" || choice == "meta_int8")) {
            const auto have = [&](const char *file) {
                std::error_code ec;
                return std::filesystem::is_regular_file(folder / file, ec);
            };
            const bool finder_can_split = !have("det_v81_int8.onnx") ||
                (have("det_v81_backbone.ncnn.param") && have("det_v81_backbone.ncnn.bin") && have("det_v81_head.onnx"));
            if (finder_can_split && have("fwdpe_backbone.ncnn.param") && have("fwdpe_backbone.ncnn.bin") &&
                have("fwdpe_1view_head.onnx") && have("fwdpe_2view_head.onnx"))
                cfg.set("umetrack_backbone", "ncnn_fp16");
            const auto motion = folder / "emm_v1_q.onnx";
            if (have("emm_v1_q.onnx")) {
                cfg.set("umetrack_emm", "1");
                cfg.set("umetrack_emm_model", motion.string());
                cfg.set("umetrack_emm_half_rate", "0");
                cfg.set("umetrack_emm_bridge", "0");
                cfg.set("umetrack_emm_lookahead", "0");
            }
        }
        std::string reason;
        if (engine->start(reason)) return engine.release();
        std::snprintf(error, error_size, "%s", reason.c_str());
    } catch (const std::exception &exception) {
        std::snprintf(error, error_size, "%s", exception.what());
    }
    return nullptr;
}

extern "C" EXPORT void fh_ume_close(void *engine) {
    delete static_cast<Engine *>(engine);
}

extern "C" EXPORT void fh_ume_reset(void *engine) {
    auto &state = *static_cast<Engine *>(engine);
    state.tracker.reset();
    state.head_pose = {};
}

extern "C" EXPORT bool fh_ume_step_v1(void *engine, const UmeImage *images, int64_t capture_ns,
                                       const float (*head)[4], UmeHand *hands) {
    return fh_ume_step_v2(engine, images, capture_ns, head, nullptr, hands);
}

extern "C" EXPORT bool fh_ume_step_v2(void *engine, const UmeImage *images, int64_t capture_ns,
                                       const float (*head)[4], const UmeHand *stereo_seeds, UmeHand *hands) {
    return fh_ume_step_v3(engine, images, capture_ns, head, stereo_seeds, hands, nullptr);
}

extern "C" EXPORT bool fh_ume_step_v3(void *engine, const UmeImage *images, int64_t capture_ns,
                                       const float (*head)[4], const UmeHand *stereo_seeds, UmeHand *hands,
                                       int *view_counts) {
    auto &state = *static_cast<Engine *>(engine);
    hands[0] = hands[1] = {};
    if (view_counts) view_counts[0] = view_counts[1] = 0;
    try {
        if (!state.tracker) {
            std::string error;
            if (!state.start(error)) {
                std::fprintf(stderr, "UmeFrame could not reset: %s\n", error.c_str());
                return false;
            }
        }
        auto &in = state.input;
        in.frames.clear();
        in.stereo_hands = {};
        head = state.head_pose.update(capture_ns, head);
        in.head_valid = head != nullptr;
        in.head = {};
        if (head) {
            float matrix[3][4];
            for (int row = 0; row < 3; ++row) std::copy_n(head[row], 4, matrix[row]);
            in.head = pose(matrix);
        }
        for (size_t i = 0; i < state.rig.cameras.size(); ++i) {
            const auto &image = images[i];
            const auto &cam = state.rig.cameras[i];
            if (image.data && image.width == cam.width && image.height == cam.height && image.stride >= image.width)
                in.frames.push_back({int(i), capture_ns, image.width, image.height, image.stride, image.data});
        }
        if (in.frames.empty()) return true;
        if (stereo_seeds && in.frames.size() >= 2) {
            for (int side = 0; side < 2; ++side) {
                const auto &seed = stereo_seeds[side];
                if (!seed.tracked) continue;
                fht::mediapipe::Hand3D hand;
                hand.right = side == 1;
                hand.presence = 1;
                hand.cameras = 2;
                for (size_t j = 0; j < hand.joints.size(); ++j)
                    hand.joints[j] = {seed.joints[j][0], seed.joints[j][1], seed.joints[j][2]};
                in.stereo_hands[side] = fht::mediapipe::to_openxr(hand, capture_ns);
            }
        }
        const auto result = state.tracker->process(in);
        for (int side = 0; side < 2; ++side) {
            if (!result.hands[side].tracked) continue;
            const auto joints = fht::mediapipe::from_openxr(result.hands[side]);
            auto &hand = hands[side];
            hand.tracked = std::all_of(joints.begin(), joints.end(), [](fht::Vec3 v) {
                return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
            });
            if (!hand.tracked) continue;
            if (view_counts) view_counts[side] = result.hands[side].camera_views;
            for (size_t j = 0; j < joints.size(); ++j) {
                hand.joints[j][0] = joints[j].x;
                hand.joints[j][1] = joints[j].y;
                hand.joints[j][2] = joints[j].z;
            }
        }
        return true;
    } catch (const std::exception &exception) {
        std::fprintf(stderr, "UmeFrame inference failed: %s\n", exception.what());
        return false;
    }
}
