#include "../track/mercury_pose.h"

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

static void test_stereo_pose() {
    V3 open[21], corrected[21];
    hand_at(open, {0, 0, -0.40});
    constexpr int bases[] = {5, 9, 13, 17};
    for (int base : bases)
        for (int i = 1; i <= 3; ++i) open[base + i] = open[base] + V3{0, 0, -0.022 * i};
    ObservedJoint observations[21]{};
    for (int j = 0; j < 21; ++j) observations[j] = {open[j], true};
    for (int j = 0; j < 21; ++j) {
        const V3 d = open[j] - open[0];
        corrected[j] = open[0] + V3{-d[0], -d[1], d[2]};
    }
    const V3 mirrored_index = corrected[5];
    observations[17].valid = false;
    align_palm(corrected, observations);
    assert(corrected[5] == mirrored_index);
    observations[17].valid = true;
    align_palm(corrected, observations);
    assert(norm(corrected[5] - open[5]) < 1e-9);

    for (bool fist : {false, true}) {
        std::copy_n(open, 21, corrected);
        for (int base : bases) {
            if (!fist && (base == 5 || base == 17)) continue;
            observations[base + 1].point = open[base] + V3{0, -0.0176, -0.0132};
            observations[base + 2].point = observations[base + 1].point + V3{0, -0.022, 0};
            observations[base + 3].point = observations[base + 2].point + V3{0, -0.0176, 0.0132};
        }
        align_fingers(corrected, observations);
        for (int base : bases) {
            if (!fist && (base == 5 || base == 17)) {
                assert(corrected[base + 3] == open[base + 3]);
                continue;
            }
            assert(norm(corrected[base + 3] - observations[base + 3].point) < 0.018);
            for (int j = base + 1; j <= base + 3; ++j)
                assert(std::abs(norm(corrected[j] - corrected[j - 1]) - 0.022) < 1e-9);
        }
    }
    std::copy_n(open, 21, corrected);
    observations[6].valid = observations[7].valid = false;
    align_fingers(corrected, observations);
    assert(corrected[8] == open[8]); // a lone tip cannot close a finger

    PoseRefinement refinement;
    constexpr int64_t start = 1'000'000'000, tick = 33'000'000;
    auto apply = [&](const ObservedJoint (&seen)[21], int64_t time) {
        refinement.stabilize_palm(corrected, seen, time);
        refinement.stabilize_fingers(corrected, seen, time);
    };
    std::copy_n(open, 21, corrected);
    apply(observations, start);
    assert(norm(corrected[12] - observations[12].point) < norm(open[12] - observations[12].point));
    const V3 held = corrected[12];
    ObservedJoint occluded[21]{};
    const V3 movement{0.07, 0, 0};
    for (int j = 0; j < 21; ++j) corrected[j] = open[j] + movement;
    apply(occluded, start + tick);
    assert(norm(corrected[12] - held - movement) < 1e-8);
    for (int j = 10; j <= 12; ++j)
        assert(std::abs(norm(corrected[j] - corrected[j - 1]) - 0.022) < 1e-8);
    std::copy_n(open, 21, corrected);
    apply(observations, start + 2 * tick);
    std::copy_n(open, 21, corrected);
    apply(occluded, start + 3 * tick);
    assert(norm(corrected[12] - held) < 1e-8); // an alternating pose never wins
    std::copy_n(open, 21, corrected);
    apply(occluded, start + 4 * tick);
    assert(norm(corrected[12] - open[12]) < norm(held - open[12]));

    PoseRefinement wrist;
    for (int j = 0; j < 21; ++j) observations[j] = {open[j], true};
    for (int frame = 0; frame <= 2; ++frame) {
        for (int j = 0; j < 21; ++j) {
            const V3 d = open[j] - open[0];
            corrected[j] = open[0] + V3{-d[0], -d[1], d[2]};
        }
        wrist.stabilize_palm(corrected, frame < 2 ? observations : occluded, start + frame * tick);
        wrist.stabilize_fingers(corrected, occluded, start + frame * tick);
        assert(norm(corrected[5] - (frame ? open[5] : mirrored_index)) < 1e-9);
    }
}

static void test_pinch_finger_stability() {
    V3 open[21], points[21];
    hand_at(open, {0, 0, -0.40});
    open[1] = {-0.027, 0, -0.432};
    for (int base = 1; base < 21; base += 4)
        for (int j = 1; j <= 3; ++j) open[base + j] = open[base] + V3{0, 0, -0.020 * j};
    V3 closed[21];
    std::copy_n(open, 21, closed);
    for (int base : {1, 5})
        for (int j = 1; j <= 3; ++j) closed[base + j] = closed[base] + V3{0, -0.016 * j, -0.012 * j};

    PoseRefinement filter;
    ObservedJoint unseen[21]{};
    constexpr int64_t start = 1'000'000'000, tick = 33'000'000;
    // Both the thumb and index must hold steady across alternating open/closed
    // readings. Once closure is consistent, the tracked pose follows it.
    for (int frame = 0; frame < 6; ++frame) {
        std::copy_n(frame % 2 ? closed : open, 21, points);
        filter.stabilize_fingers(points, unseen, start + frame * tick);
        for (int tip : {4, 8}) assert(norm(points[tip] - open[tip]) < 1e-9);
    }
    std::copy_n(closed, 21, points);
    filter.stabilize_fingers(points, unseen, start + 6 * tick);
    for (int tip : {4, 8}) assert(norm(points[tip] - closed[tip]) < 1e-9);
}

static int accepted_per_second(int source_hz, int limit) {
    constexpr uint64_t second = 1'000'000'000;
    FrameCadence cadence;
    uint64_t next = 0;
    int accepted = 0;
    for (int i = 0; i < source_hz; ++i) {
        const uint64_t capture = second + uint64_t(i) * second / source_hz;
        if (capture >= next) {
            ++accepted;
            next = cadence.next(capture, next, second / limit);
        }
    }
    return accepted;
}

int main() {
    test_stereo_pose();
    test_pinch_finger_stability();
    assert(framehands::TrackingHz("") == 30);
    assert(framehands::TrackingHz("nan") == 30);
    assert(framehands::TrackingHz("60") == 60);
    assert(framehands::TrackingHz("144") == 60);
    assert(framehands::TrackingHz("0") == 15);
    assert(accepted_per_second(30, 30) == 30);
    assert(accepted_per_second(60, 30) == 30);
    assert(accepted_per_second(60, 20) == 20);
    assert(accepted_per_second(40, 40) == 40);
    assert(accepted_per_second(60, 40) == 40);
    assert(accepted_per_second(60, 60) == 60);
    assert(accepted_per_second(30, 60) == 30);
    V2 landmarks[21];
    std::fill_n(landmarks, 21, V2{110, 110});
    landmarks[0] = {110, 132};
    landmarks[17] = {123, 110};
    landmarks[8] = {107, 90};
    V2 center, with_outlier;
    const double crop = seed_bounds(landmarks, 320, 240, center);
    landmarks[20] = {-230, 400};
    assert(crop == 42 && seed_bounds(landmarks, 320, 240, with_outlier) == crop && with_outlier == center);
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
    assert(stereo_landmark(left, right, unit(tip - left), unit(tip - right), tip + V3{0, 0, 0.017}, 0.04, measured));
    assert(norm(measured - tip) < 1e-9);
    assert(!stereo_landmark(left, right, unit(tip - left), unit(tip - left), tip, 0.04, measured));
    assert(!stereo_landmark(left, right, unit(tip - left), unit(tip - right + V3{0, 0.04, 0}), tip, 0.04, measured));
}
