#include "engine.h"

#include <iostream>
#include <vector>

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    UmeCamera camera{"slam_left", 640, 480, 330, 330, 320, 240, {},
                     {{1, 0, 0, -.06}, {0, -1, 0, 0}, {0, 0, -1, 0}}};
    char error[1024]{};
    if (auto *missing = fh_ume_open_v1(&camera, 1, argv[1], argv[1], "meta_int8", "balanced", 1,
                                      error, sizeof error)) {
        fh_ume_close(missing);
        std::cerr << "Quest 3 model loading accepted a directory without weights\n";
        return 1;
    }
    auto *engine = fh_ume_open_v1(&camera, 1, argv[1], argv[1], "mediapipe", "balanced", 1, error, sizeof error);
    if (!engine) {
        std::cerr << "MediaPipe smoke test could not load the bundled models: " << error << '\n';
        return 1;
    }
    std::vector<uint8_t> pixels(640 * 480, 128);
    UmeImage image{pixels.data(), 640, 480, 640};
    UmeHand hands[2]{};
    const float head[3][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    const bool before = fh_ume_step_v1(engine, &image, 1'000'000'000, head, hands) &&
                        !hands[0].tracked && !hands[1].tracked;
    fh_ume_reset(engine);
    const bool after = fh_ume_step_v1(engine, &image, 2'000'000'000, head, hands) &&
                       !hands[0].tracked && !hands[1].tracked;
    fh_ume_close(engine);
    return before && after ? 0 : 1;
}
