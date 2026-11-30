#include "engine.h"

#include <cstdio>
#include <vector>

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: mercury-smoke MODEL_DIRECTORY\n");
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
    const bool rejected = !fh_mercury_process(tracker, mismatched, 1'000'000'000, poses);
    const bool processed = fh_mercury_process(tracker, valid, 1'033'333'333, poses);
    fh_mercury_destroy(tracker);
    if (!rejected || !processed || poses[0].views || poses[1].views) {
        std::fprintf(stderr, "Mercury stereo smoke test failed\n");
        return 1;
    }
    std::puts("Mercury loaded both models, rejected a mismatched pair and processed a blank stereo frame.");
}
