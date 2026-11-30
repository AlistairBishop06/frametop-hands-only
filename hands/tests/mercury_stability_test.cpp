#include "../track/mercury_stability.h"

#include <cassert>

using namespace mercury_tracking;

static void hand_at(V3 (&points)[21], V3 wrist, double index_offset = 0.04, bool flipped = false) {
    for (auto &point : points) point = wrist;
    const double side = flipped ? -1 : 1;
    points[5] = wrist + V3{-0.03 * side, 0, -0.07};
    points[9] = wrist + V3{0, 0, -0.08};
    points[13] = wrist + V3{0.015 * side, 0, -0.075};
    points[17] = wrist + V3{0.03 * side, 0, -0.065};
    points[8] = wrist + V3{0, index_offset, 0};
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
    assert(motion.restarted());

    hand_at(points, {0.4, 0, -0.4}, 0.04, true);
    assert(!motion.accept(points, {}, 1, -1, false, start + 6 * tick));
    assert(!motion.accept(points, {}, 1, -1, false, start + 7 * tick));
    assert(motion.accept(points, {}, 1, -1, false, start + 8 * tick));
    assert(!motion.restarted());
    hand_at(points, {0, 0, -2.0});
    assert(!motion.accept(points, {}, 3, 0.003, false, start + 30 * tick));

    const V3 left{-0.06, 0, 0}, right{0.06, 0, 0}, tip{0.02, 0.03, -0.40};
    V3 measured;
    assert(stereo_tip(left, right, unit(tip - left), unit(tip - right), tip + V3{0, 0, 0.017}, measured));
    assert(norm(measured - tip) < 1e-9);
    assert(!stereo_tip(left, right, unit(tip - left), unit(tip - left), tip, measured));
    assert(!stereo_tip(left, right, unit(tip - left), unit(tip - right + V3{0, 0.04, 0}), tip, measured));
}
