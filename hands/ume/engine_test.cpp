#include "engine.h"
#include "head_pose_mode.h"

#include <iostream>
#include <vector>

namespace {
constexpr UmeCamera cameras[]{
    {"slam_left", 640, 480, 330, 330, 320, 240, {}, {{1, 0, 0, -.06}, {0, -1, 0, 0}, {0, 0, -1, 0}}},
    {"slam_right", 640, 480, 330, 330, 320, 240, {}, {{1, 0, 0, .06}, {0, -1, 0, 0}, {0, 0, -1, 0}}},
};

bool check_head_pose_mode() {
    constexpr int64_t ms = 1'000'000;
    float pose[3][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    UmeHeadPoseMode mode;
    if (mode.update(1000 * ms, pose) || mode.update(1033 * ms, nullptr) || mode.update(1066 * ms, pose) ||
        mode.update(1099 * ms, nullptr) || mode.update(1132 * ms, pose) || mode.update(1165 * ms, pose)) return false;
    if (!mode.update(1198 * ms, pose)) return false;
    const auto held = mode.update(1264 * ms, nullptr);
    if (!held || held[0][3] != 0) return false;
    pose[0][3] = 0.1f;
    const auto resumed = mode.update(1297 * ms, pose);
    if (!resumed || resumed[0][3] != 0.1f) return false;
    return !mode.update(1462 * ms, nullptr) && !mode.update(1495 * ms, pose) && !mode.update(900 * ms, pose);
}

bool check_model(const char *model, const char *model_dir, const char *detector_dir) {
    char error[1024]{};
    auto *engine = fh_ume_open_v1(cameras, 2, model_dir, detector_dir, model, "quality", 1, error, sizeof error);
    if (!engine) {
        std::cerr << model << " smoke test could not load the bundled models: " << error << '\n';
        return false;
    }
    std::vector<uint8_t> pixels(640 * 480, 128);
    UmeImage images[]{{pixels.data(), 640, 480, 640}, {pixels.data(), 640, 480, 640}};
    UmeHand hands[2]{};
    const float head[3][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    const bool before = fh_ume_step_v1(engine, images, 1'000'000'000, head, hands) &&
                        !hands[0].tracked && !hands[1].tracked;
    fh_ume_reset(engine);
    int view_counts[2]{2, 2};
    const bool after = fh_ume_step_v3(engine, images, 2'000'000'000, head, nullptr, hands, view_counts) &&
                       !hands[0].tracked && !hands[1].tracked && view_counts[0] == 0 && view_counts[1] == 0;
    fh_ume_close(engine);
    return before && after;
}
}

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    if (!check_head_pose_mode()) {
        std::cerr << "UmeFrame changed reference space during a brief head pose dropout\n";
        return 1;
    }
    char error[1024]{};
    if (auto *missing = fh_ume_open_v1(cameras, 2, argv[1], argv[1], "meta_int8", "balanced", 1,
                                      error, sizeof error)) {
        fh_ume_close(missing);
        std::cerr << "Quest 3 model loading accepted a directory without weights\n";
        return 1;
    }
    return check_model("mediapipe", argv[1], argv[1]) && check_model("int8", argv[2], argv[1]) ? 0 : 1;
}
