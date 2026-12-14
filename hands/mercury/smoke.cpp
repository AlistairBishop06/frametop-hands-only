#include "engine.h"

#include <cstdio>
#include <fstream>
#include <vector>

int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) {
        std::fprintf(stderr, "Usage: mercury-smoke MODEL_DIRECTORY [320x240_GRAYSCALE_FRAME]\n");
        return 2;
    }
    const MercuryCamera cameras[] = {
        {320, 240, 175, 175, 160, 120, {}, {{1, 0, 0}, {0, -1, 0}, {0, 0, -1}}, {-0.055, 0, 0}},
        {320, 240, 175, 175, 160, 120, {}, {{1, 0, 0}, {0, -1, 0}, {0, 0, -1}}, {0.055, 0, 0}},
    };
    void *tracker = fh_mercury_create(cameras, argv[1]);
    if (!tracker) return 1;
    const std::vector<uint8_t> pixels(320 * 240);
    const MercuryFrame frame{pixels.data(), 320, 240, 320};
    const MercuryFrame valid[]{frame, frame};
    const MercuryFrame mismatched[]{frame, {pixels.data(), 320, 200, 320}};
    MercuryPose poses[2]{};
    const bool rejected = !fh_mercury_track_v4(tracker, mismatched, 1'000'000'000, nullptr, nullptr, poses);
    const bool processed = fh_mercury_track_v4(tracker, valid, 1'033'333'333, nullptr, nullptr, poses);
    bool ok = rejected && processed && !poses[0].views && !poses[1].views && !poses[0].warming && !poses[1].warming;
    if (ok && argc == 3) {
        std::vector<uint8_t> hand(pixels.size());
        std::ifstream file(argv[2], std::ios::binary);
        if (!file.read(reinterpret_cast<char *>(hand.data()), hand.size()) || file.peek() != EOF) {
            std::fprintf(stderr, "Expected exactly 320x240 bytes of grayscale image data\n");
            ok = false;
        } else {
            // Replay a hand visible exclusively to the left camera.
            const MercuryFrame one_visible[]{{hand.data(), 320, 240, 320}, frame};
            const auto acquire = [&](int64_t first) {
                bool acquired = false, warming = false;
                for (int i = 0; i < 5; ++i) {
                    if (!fh_mercury_track_v4(tracker, one_visible, first + i * 33'333'333, nullptr, nullptr, poses))
                        return false;
                    warming = warming || poses[0].warming || poses[1].warming;
                    acquired = acquired || poses[0].views == 1 || poses[1].views == 1;
                }
                return warming && acquired;
            };
            ok = acquire(1'066'666'666) &&
                 fh_mercury_track_v4(tracker, valid, 1'500'000'000, nullptr, nullptr, poses) &&
                 !poses[0].views && !poses[1].views && acquire(1'533'333'333);
        }
    }
    fh_mercury_destroy(tracker);
    if (!ok) {
        std::fprintf(stderr, "Mercury stereo smoke test failed\n");
        return 1;
    }
    std::puts("Mercury loaded both models, rejected a mismatched pair and processed a blank stereo frame.");
    if (argc == 3) std::puts("Mercury acquired a one-camera hand and reacquired it after a tracking gap.");
}
