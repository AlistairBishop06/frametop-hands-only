#include "../track/mercury_stability.h"

#include <cassert>

using namespace mercury_tracking;

static void hand_at(V3 (&points)[21], V3 palm, double index_offset = 0.04) {
    for (auto &point : points) point = palm;
    points[8] = palm + V3{0, index_offset, 0};
}

int main() {
    constexpr int64_t start = 1'000'000'000, tick = 33'000'000;
    PoseContinuity depth;
    V3 points[21];
    hand_at(points, {0, 0, -0.4});
    assert(depth.accept(points, {}, 3, 0.003, false, start));
    // Losing stereo must not send the hand 30 cm away. Its pointing finger
    // can still move freely relative to the rest of the hand.
    hand_at(points, {0, 0, -0.7}, 0.065);
    assert(depth.accept(points, {}, 1, -1, false, start + tick));
    assert(points[0][2] > -0.44);
    assert(std::abs((points[8] - points[0])[1] - 0.065) < 1e-9);
    // A newly chosen pair may have a different depth estimate even in stereo.
    hand_at(points, {0, 0, -0.7});
    assert(depth.accept(points, {}, 3, 0.003, true, start + 2 * tick));
    assert(points[0][2] > -0.5);

    PoseContinuity motion;
    hand_at(points, {0, 0, -0.4});
    assert(motion.accept(points, {}, 3, 0.003, false, start));
    hand_at(points, {0.06, 0, -0.4});
    assert(motion.accept(points, {}, 3, 0.003, false, start + tick));
    assert(points[0][0] == 0.06);
    // Reject an isolated spatial glitch. Two consistent frames can still
    // recover a real hand after it has moved quickly.
    hand_at(points, {0.35, 0, -0.4});
    assert(!motion.accept(points, {}, 3, 0.003, false, start + 2 * tick));
    hand_at(points, {0.08, 0, -0.4});
    assert(motion.accept(points, {}, 3, 0.003, false, start + 3 * tick));
    hand_at(points, {0.4, 0, -0.4});
    assert(!motion.accept(points, {}, 3, 0.003, false, start + 4 * tick));
    assert(motion.accept(points, {}, 3, 0.003, false, start + 5 * tick));

    Fallback fallback;
    assert(!fallback.prefer_legacy(start, true));
    assert(!fallback.prefer_legacy(start + tick, false));
    assert(!fallback.prefer_legacy(start + 2 * tick, true));
    assert(fallback.prefer_legacy(start + 6 * tick, false));
    assert(fallback.prefer_legacy(start + 7 * tick, true));
    assert(fallback.prefer_legacy(start + 8 * tick, false));
    assert(fallback.prefer_legacy(start + 9 * tick, true));
    assert(!fallback.prefer_legacy(start + 10 * tick, true));
}
