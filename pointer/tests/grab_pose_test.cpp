#include "../helper/gaze_pointer.h"
#include "../helper/gesture_rules.h"
#include "../helper/quick_menu_input.h"
#include "../helper/touch_contact.h"
#include "../../config/quick_menu.h"

#include <cassert>
#include <iostream>
#include <utility>

using namespace pointer_pose;

static Quaternion Roll(double radians) {
    return {std::cos(radians / 2), 0, 0, std::sin(radians / 2)};
}

static Quaternion Pitch(double radians) {
    return {std::cos(radians / 2), std::sin(radians / 2), 0, 0};
}

static void CheckLaser(PointerPose device, PointerPose laser) {
    const auto offset = RelativePose(device, laser);
    const auto origin = device.origin + Rotate(device.rotation, offset.origin);
    const auto rotation = device.rotation * offset.rotation;
    assert(Length(origin - laser.origin) < 1e-8);
    assert(RotationDistance(rotation, laser.rotation) < 1e-6);
}

static void CheckAim() {
    HandAim aim;
    const V stillHand{0.17, -0.16, -0.52};
    const V headRight{1, 0, 0};
    int64_t ns = 1'000'000'000;
    const auto initial = aim.Step(stillHand, {}, headRight, true, 1, true, ns, ns, 50).value();
    assert(Length(initial.origin - (stillHand + initial.direction * 0.03)) < 1e-8);
    // A head turn and small head translation should leave a stationary room-space hand aimed.
    ns += 33'000'000;
    const auto headTurn = aim.Step(stillHand, {0.03, 0.02, -0.05}, {0, 0, 1}, true, 1, true, ns, ns, 50).value();
    assert(Length(headTurn.origin - initial.origin) < 1e-8);
    assert(Length(headTurn.direction - initial.direction) < 1e-8);

    double peakOrigin = 0, peakDirection = 0;
    for (int i = 0; i < 50; ++i) {
        ns += 33'000'000;
        const auto jitter = V{i % 2 ? 0.006 : -0.006, 0, 0};
        const auto ray = aim.Step(stillHand + jitter, {}, headRight, true, 1, true, ns, ns, 50).value();
        if (i >= 10) {
            peakOrigin = std::max(peakOrigin, Length(ray.origin - initial.origin));
            peakDirection = std::max(peakDirection, Length(ray.direction - initial.direction));
            assert(!AimMoved(initial, ray));
        }
    }
    assert(peakOrigin < 0.003);
    assert(peakDirection < 0.006);

    const V offset{0.12, 0.03, 0};
    aim.Step(stillHand, {}, headRight, true, 1, true, ns, ns + 21'000'000, 50);
    ns += 33'000'000;
    const auto sweep = aim.Step(stillHand + offset, {}, headRight, true, 1, true, ns, ns, 50).value();
    assert(sweep.origin.x - initial.origin.x > 0.10);
    assert(AimMoved(initial, sweep));
    // Between camera frames the aim still advances toward the last sample.
    // Polling the same frame cannot introduce a new target or new velocity.
    const auto repeated = aim.Step(stillHand, {}, headRight, true, 1, true, ns, ns + 12'000'000, 50).value();
    assert(repeated.origin.x > sweep.origin.x);
    assert(repeated.origin.x - initial.origin.x < 0.13);

    ns += 33'000'000;
    const auto refound = aim.Step(stillHand + offset + V{0.04, 0, 0}, {}, headRight, true, 2, false, ns, ns, 50).value();
    assert(Length(refound.origin - repeated.origin) < 0.017);
    assert(Length(refound.direction - repeated.direction) < 0.035);
}

static void CheckPointWithHand() {
    for (const bool right : {false, true}) {
        HandAim point, move;
        const V knuckle{right ? 0.17 : -0.17, -0.16, -0.52};
        const V moved = knuckle + V{0.12, 0.03, 0};
        const auto neutral = Roll(right ? 0.50 : -0.50) * Pitch(-0.65);
        const auto tilt = Pitch(0.30);
        const auto tilted = tilt * neutral;
        int64_t now = 1'000'000'000;
        const auto step = [&](V at, std::optional<Quaternion> wrist, uint32_t handId = 1) {
            now += 33'000'000;
            const V headRight{1, 0, 0};
            const auto regular = move.Step(at, {}, headRight, right, handId, true, now, now, 50).value();
            const auto pointing = point.Step(at, {}, headRight, right, handId, true, now, now, 50, wrist).value();
            assert(Length(pointing.origin - regular.origin) < 1e-8);
            return std::pair{pointing, regular};
        };
        const auto [initial, regular] = step(knuckle, neutral);
        assert(Length(initial.direction - regular.direction) < 1e-8);
        const auto [translated, regularMoved] = step(moved, neutral);
        assert(Length(translated.direction - regularMoved.direction) < 1e-8);
        assert(AimMoved(initial, translated));

        const auto [turnStarted, regularStill] = step(moved, tilted);
        assert(turnStarted.direction.y > regularStill.direction.y + 0.10);
        for (int i = 0; i < 18; ++i) step(moved, tilted);
        const auto [held, regularHeld] = step(moved, std::nullopt);
        assert(Length(held.direction - Rotate(tilt, regularHeld.direction)) < 0.001);
        for (int i = 0; i < 18; ++i) step(moved, neutral);
        const auto [relaxed, regularRelaxed] = step(moved, neutral);
        assert(Length(relaxed.direction - regularRelaxed.direction) < 0.001);

        now += 250'000'000;
        const auto [reacquired, regularReacquired] = step(moved, tilted);
        assert(Length(reacquired.direction - regularReacquired.direction) < 1e-8);
    }
}

static void CheckPointWristJitter() {
    HandAim aim;
    const V knuckle{0.17, -0.16, -0.52}, headRight{1, 0, 0};
    int64_t now = 1'000'000'000;
    const auto step = [&](Quaternion wrist) {
        now += 33'000'000;
        return aim.Step(knuckle, {}, headRight, true, 1, true, now, now, 50, wrist).value();
    };
    const auto initial = step(Pitch(0));
    for (int i = 0; i < 50; ++i) {
        const auto ray = step(Pitch(i % 2 ? 0.052 : -0.052));
        if (i > 10) assert(Length(ray.direction - initial.direction) < 0.010);
    }
    const auto turned = step(Pitch(0.3));
    assert(turned.direction.y > initial.direction.y + 0.16);
    assert(Length(turned.origin - initial.origin) < 1e-8);
}

static void CheckPointPinch() {
    PinchAimHistory history;
    PointDragIntent drag;
    const int64_t start = 1'000'000'000;
    const auto time = [&](int ms) { return start + ms * 1'000'000ll; };
    const AimRay previous{{0, 0, 0}, {0, 0, -1}};
    const AimRay button{{0.020, 0, 0}, {0, 0, -1}};
    const AimRay closing{{0.028, 0, 0}, Rotate(Pitch(0.04), button.direction)};
    history.Remember(previous, 1, time(0));
    history.Remember(button, 1, time(33));
    history.Remember(closing, 1, time(66));
    history.Remember(closing, 1, time(99));
    assert(Length(history.BeforePinch(1, time(100))->origin - button.origin) < 1e-8);
    assert(!history.BeforePinch(2, time(100)));
    assert(!history.BeforePinch(1, time(300)));

    // The drag check begins at trigger down so the pinch's initial shift
    // cannot be counted as movement away from the older click target.
    drag.Begin(closing, Roll(0));
    const AimRay twitch{{0.037, 0, 0}, Rotate(Pitch(0.06), button.direction)};
    assert(!drag.Update(twitch, Roll(0.08), time(100), time(220)));
    const AimRay pull{{0.060, 0, 0}, closing.direction};
    assert(!drag.Update(pull, Roll(0), time(100), time(230)));
    assert(!drag.Update(closing, Roll(0), time(100), time(249)));
    assert(!drag.Update(pull, Roll(0), time(100), time(260)));
    assert(drag.Update(pull, Roll(0), time(100), time(300)));

    drag.Begin(closing, Roll(0));
    assert(!drag.Update(closing, Roll(0.15), time(350), time(410)));
    assert(!drag.Update(closing, Roll(0.15), time(350), time(455)));
    assert(!drag.Update(closing, Roll(0.31), time(350), time(470)));
    assert(drag.Update(closing, Roll(0.31), time(350), time(510)));
}

static void CheckGrabJitter(int cameraTicks) {
    const Quaternion neutral = Roll(0);
    const PointerPose start{{0, 0, 0}, neutral};
    const V handStart{0.17, -0.16, -0.52};
    const int64_t begin = 1'000'000'000, tickNs = 11'000'000;
    GrabPose grab(start, {handStart, {}, neutral, begin, true}, begin);
    for (int tick = 1; tick <= 180; ++tick) {
        const int frame = tick / cameraTicks;
        const int64_t capture = begin + frame * cameraTicks * tickNs;
        const V moved{0.002 * frame * cameraTicks, 0, 0};
        const auto pose = grab.Step({handStart + moved, {}, Roll(frame % 2 ? 0.052 : -0.052),
                                     capture, true}, begin + tick * tickNs);
        // The hand is translating and the wrist estimate alternates by
        // about three degrees. A metre-away panel should barely wobble.
        assert(RotationDistance(pose.rotation, neutral) < 0.019);
    }
    assert(grab.Pose().origin.x > 0.34);
}

static void CheckGrab() {
    const Quaternion neutral = Roll(0);
    const PointerPose start{{0, 0, 0}, neutral};
    const V handStart{0.17, -0.16, -0.52};
    const int64_t begin = 1'000'000'000, frameNs = 33'000'000;
    GrabPose grab(start, {handStart, {}, neutral, begin, true}, begin);

    // Pan and tilt together. The panel should respond to each pose and
    // continue closing the gap during the next tick of the same camera frame.
    const V movement{0.25, 0.12, -0.05};
    const Quaternion tilt = Roll(0.75);
    for (int frame = 1; frame <= 6; ++frame) {
        const double progress = frame / 6.0;
        const int64_t capture = begin + frame * frameNs;
        const auto first = grab.Step({handStart + movement * progress, {}, Roll(0.75 * progress),
                                      capture, true}, capture);
        const auto next = grab.Step({handStart, {}, std::nullopt, capture, true}, capture + 11'000'000);
        assert(next.origin.x > first.origin.x);
    }
    assert(grab.Pose().origin.x > 0.20);
    assert(grab.WristAngle() > 0.55);
    const int64_t lastCapture = begin + 6 * frameNs;
    for (int tick = 2; tick <= 14; ++tick)
        grab.Step({handStart + movement, {}, tilt, lastCapture, true}, lastCapture + tick * 11'000'000);
    const auto target = grab.Pose();
    assert(Length(target.origin - movement) < 0.003);
    assert(RotationDistance(target.rotation, tilt) < 0.025);

    // Mouse-up can be followed immediately by upright hover or tracking loss.
    // The drag's final pose must survive SteamVR's deferred read.
    const int64_t mouseUp = lastCapture + 155'000'000;
    grab.Release(mouseUp);
    assert(grab.HoldingRelease(mouseUp + 150'000'000));
    const auto frozen = grab.Step({handStart, {}, std::nullopt, mouseUp, true}, mouseUp + frameNs);
    assert(Length(frozen.origin - target.origin) == 0);
    assert(RotationDistance(frozen.rotation, target.rotation) < 1e-6);
    assert(!grab.HoldingRelease(mouseUp + 250'000'000));

    // The laser still sees the new aim while the window sees its frozen pose.
    CheckLaser(frozen, start);
    CheckLaser(frozen, {{0.4, -0.1, 0.3}, AimRotation({0.48, -0.36, -0.8})});
    CheckLaser(target, target);

    GrabPose tap(start, {handStart, {}, neutral, begin, true}, begin);
    tap.Step({handStart + V{0.002, 0, 0}, {}, Roll(0.006), begin + frameNs, true}, begin + frameNs);
    tap.Release(mouseUp);
    assert(!tap.HoldingRelease(mouseUp));
}

static void CheckGrabReacquisition() {
    const PointerPose start{{}, Roll(0)};
    const int64_t frameNs = 33'000'000;
    int64_t now = 1'000'000'000;
    GrabSample sample{{0, 0, -0.52}, {}, Roll(0), now, true};
    GrabPose grab(start, sample, now);
    const auto step = [&](int64_t interval = 33'000'000) {
        now += interval;
        sample.captureNs = now;
        return grab.Step(sample, now);
    };
    const V panelOffset{0, 0.3, -1.8};
    const auto checkStationary = [&](PointerPose pose) {
        assert(Length(pose.origin + Rotate(pose.rotation, panelOffset) - panelOffset) < 1e-6);
        assert(grab.WristAngle() < 1e-6);
    };
    const V originalHand = sample.knuckle;

    // A single bad frame should not displace the window, even if the helper
    // publishes multiple poses from that camera sample.
    sample.knuckle = {0.20, 0, -0.84};
    sample.wrist = Pitch(1.2);
    checkStationary(step());
    now += 11'000'000;
    checkStationary(grab.Step(sample, now));
    sample.knuckle = originalHand;
    sample.wrist = Quaternion{-1, 0, 0, 0};
    checkStationary(step(22'000'000));

    // A persistent shifted fit is a new baseline. Its difference from the
    // old fit is not a hand movement, even after two agreeing frames.
    sample.knuckle = {0, 0, -0.85};
    sample.wrist = Pitch(1.2);
    for (int frame = 0; frame < 4; ++frame) checkStationary(step());

    // Camera source changes and bad mono range estimates cannot move the
    // window forward/back, even when the hand has the same ID throughout.
    sample.stereo = false;
    sample.knuckle.z = -0.65;
    sample.wrist = Roll(0);
    checkStationary(step());
    for (double range : {0.82, 0.43, 0.65}) {
        sample.knuckle.z = -range;
        checkStationary(step());
    }
    sample.stereo = true;
    sample.knuckle.z = -0.50;
    sample.wrist.reset();
    checkStationary(step(frameNs * 6));
    sample.wrist = Pitch(-0.9);
    checkStationary(step());

    // Deliberate stereo depth motion and pitch still work after rebasing.
    for (int frame = 1; frame <= 8; ++frame) {
        sample.knuckle.z -= 0.016;
        sample.wrist = Pitch(-0.9 + 0.07 * frame);
        step();
    }
    for (int frame = 0; frame < 20; ++frame) step();
    const auto farther = grab.Pose();
    assert(std::abs(farther.origin.z + 0.128) < 0.003);
    assert(RotationDistance(farther.rotation, Pitch(0.56)) < 0.025);
    assert(grab.HasDragged());

    // Pull the window back while keeping the same wrist tilt.
    for (int frame = 0; frame < 5; ++frame) {
        sample.knuckle.z += 0.016;
        step();
    }
    for (int frame = 0; frame < 20; ++frame) step();
    const auto moved = grab.Pose();
    assert(std::abs(moved.origin.z + 0.048) < 0.003);
    assert(RotationDistance(moved.rotation, Pitch(0.56)) < 0.025);
    assert(grab.HasDragged());

    // A fit switch preserves the existing tilt. A turn around a different
    // axis then applies relative to that tilt, including in mono.
    sample.stereo = false;
    sample.knuckle = {0, 0, -0.52};
    sample.wrist = Roll(0.8);
    for (int frame = 0; frame < 12; ++frame) step();
    assert(Length(grab.Pose().origin - moved.origin) < 0.003);
    assert(RotationDistance(grab.Pose().rotation, moved.rotation) < 0.003);
    for (int frame = 1; frame <= 8; ++frame) {
        sample.knuckle.x += 0.016;
        sample.wrist = Roll(0.8 + 0.07 * frame);
        step();
    }
    for (int frame = 0; frame < 20; ++frame) step();
    assert(grab.Pose().origin.x > 0.12);
    assert(RotationDistance(grab.Pose().rotation, Roll(0.56) * Pitch(0.56)) < 0.025);
}

static void CheckGaze() {
    const auto first = HeadGazeRay({0, 1.6, 0}, {0, 0, -1}).value();
    const auto moved = HeadGazeRay({0.02, 1.6, 0}, {0.4, 0, -0.8}).value();
    assert(!HeadGazeRay({}, {}));
    assert(Length(Rotate(AimRotation(moved.direction), {0, 0, -1}) - moved.direction) < 1e-8);
    const V hit = moved.origin + moved.direction * 0.9;
    const auto depth = GazeCursorDepth(moved, hit);
    assert(depth && std::abs(*depth - 0.9) < 1e-8);
    assert(!GazeCursorDepth(moved, hit + V{0, 0.02, 0}));
    assert(!GazeCursorDepth(moved, moved.origin - moved.direction * 0.9));
    assert(!GazeCursorDepth(moved, hit, 0.895));
    const GazeDepth exact{*depth, GazeSurface::Compositor};
    const auto shortened = GazeScreenRay(moved, exact);
    // Moving the beam origin leaves the hit position and direction intact.
    assert(Length(shortened.origin + shortened.direction * 0.023 - hit) < 1e-8);
    const auto offScreen = GazeScreenRay(moved, std::nullopt);
    assert(Length(offScreen.origin + offScreen.direction * 0.35 - hit) < 1e-8);
    assert(Dot(offScreen.origin - moved.origin, moved.direction) > 0.5);
    const auto close = GazeScreenRay(moved, GazeDepth{0.015, GazeSurface::Panel});
    assert(Length(close.origin + close.direction * 0.0075 - (moved.origin + moved.direction * 0.015)) < 1e-8);

    const auto chrome = GazePlaneDepth(first, {0.1, 1.6, -1.15}, {0, 0, 1}, 0.5);
    assert(chrome && std::abs(*chrome - 1.15) < 1e-8);
    assert(!GazePlaneDepth(first, {0.6, 1.6, -1.15}, {0, 0, 1}, 0.5));
    assert(!GazePlaneDepth(first, {0, 1.6, -1.15}, {0, 0, -1}, 0.5));
    const auto overChrome = GazeScreenRay(first, GazeDepth{*chrome, GazeSurface::Chrome});
    assert(std::abs(Dot(overChrome.origin - first.origin, first.direction) - 1.01) < 1e-8);
    GazeDepthHold history;
    constexpr int64_t start = 1'000'000'000;
    history.Step(first, GazeDepth{1.15, GazeSurface::Panel}, start);
    const auto momentaryMiss = history.Step(first, std::nullopt, start + 100'000'000);
    assert(momentaryMiss && momentaryMiss->surface == GazeSurface::Recent && std::abs(momentaryMiss->metres - 1.15) < 1e-8);
    assert(!history.Step(moved, std::nullopt, start + 110'000'000));
    assert(!history.Step(first, std::nullopt, start + 300'000'000));
    GazeClick gaze;
    GazeHand hands[2]{};
    int64_t now = 1'000'000'000;

    // Hover follows the head before any hand is available.
    auto result = gaze.Step(first, first, hands, false, now);
    assert(!AimMoved(first, result.ray) && result.button == GazeButton::None);
    // A quick pinch can start and finish between polls. Queue the click on
    // the displayed target while SteamVR is still claiming the cursor.
    now += 11'000'000;
    hands[1] = {1, 12, now, true, false};
    result = gaze.Step(moved, moved, hands, false, now);
    assert(!AimMoved(first, result.ray) && result.button == GazeButton::None);
    now += 33'000'000;
    result = gaze.Step(moved, moved, hands, true, now);
    assert(!AimMoved(first, result.ray) && result.button == GazeButton::Down);
    result = gaze.Step(moved, moved, hands, true, now + 33'000'000);
    assert(gaze.Pressed() && result.button == GazeButton::None);
    now += 55'000'000;
    result = gaze.Step(moved, moved, hands, true, now);
    assert(!gaze.Pressed() && !AimMoved(first, result.ray) && result.button == GazeButton::Up);
    now += 60'000'000;
    result = gaze.Step(moved, moved, hands, true, now);
    assert(!AimMoved(moved, result.ray) && result.button == GazeButton::None);

    // An old or already-held pinch cannot click when gaze takes control.
    gaze.Reset();
    hands[0] = {9, 10, now, true, true};
    assert(gaze.Step(moved, moved, hands, true, now).button == GazeButton::None);
    hands[1] = {2, 12, now - 500'000'000, true, true};
    assert(gaze.Step(moved, moved, hands, true, now + 12'000'000).button == GazeButton::None);
    // Either hand can click. Losing the pressed hand releases the button.
    now += 24'000'000;
    hands[0] = {10, 10, now, true, true};
    assert(gaze.Step(moved, moved, hands, true, now).button == GazeButton::Down);
    hands[0].eligible = false;
    hands[0].pinching = false;
    assert(gaze.Step(first, first, hands, true, now + 60'000'000).button == GazeButton::Up);
}

static void CheckEyeAim() {
    const AimRay head{{0, 1.6, 0}, {0, 0, -1}};
    const AimRay turned = HeadGazeRay({0.10, 1.6, 0}, {0.3, 0, -1}).value();
    const V origin{0.02, 1.6, 0};
    const auto eye = EyeGazeRay(head, origin, {0.30, 1.7, -1.0});
    const auto jitter = EyeGazeRay(head, origin, {0.31, 1.7, -1.0});
    assert(eye && jitter);
    assert(!EyeGazeRay(head, {10, 0, 0}, {10, 0, -1}));
    assert(!EyeGazeRay(head, origin, origin));
    assert(!EyeGazeRay(head, origin, {0, 1.6, 1.0}));
    GazeAim aim;
    constexpr int64_t base = 1'000'000'000;
    const auto step = [&](int ms, const std::optional<AimRay> &sample, AimRay inHead) {
        return aim.Step(inHead, sample, base + ms * 1'000'000ll);
    };
    assert(!AimMoved(head, step(0, std::nullopt, head)));
    step(10, eye, head);
    step(40, eye, head);
    assert(!aim.UsingEyes());
    assert(!AimMoved(*eye, step(70, eye, head)) && aim.UsingEyes());
    const auto filtered = step(82, jitter, head);
    assert(Length(filtered.direction - eye->direction) < Length(jitter->direction - eye->direction));
    assert(!AimMoved(filtered, step(215, std::nullopt, turned)) && aim.UsingEyes());
    assert(!AimMoved(turned, step(263, std::nullopt, turned)) && !aim.UsingEyes());
    step(270, eye, head);
    step(300, std::nullopt, head);
    assert(!AimMoved(head, step(340, eye, head)) && !aim.UsingEyes());
    step(370, eye, head);
    assert(!AimMoved(*eye, step(400, eye, head)) && aim.UsingEyes());
    aim.Reset();
    assert(!AimMoved(head, step(410, std::nullopt, head)) && !aim.UsingEyes());
}

static void CheckGazeDrag(bool outsideDashboard) {
    const AimRay start{{0, 1.6, 0}, {0, 0, -1}};
    const AimRay turned = HeadGazeRay({0.10, 1.6, 0}, {0.3, 0, -1}).value();
    const AimRay afterRelease = HeadGazeRay({-0.10, 1.6, 0}, {-0.3, 0, -1}).value();
    const AimRay eye = EyeGazeRay(start, {0.02, 1.6, 0}, {0.30, 1.65, -1.0}).value();
    const AimRay glance = EyeGazeRay(start, {0.02, 1.6, 0}, {-0.35, 1.6, -1.0}).value();
    GazeClick gaze;
    GazeHand hands[2]{};
    constexpr int64_t base = 1'000'000'000;
    const auto step = [&](int ms, AimRay ray, bool lockReady = true, std::optional<AimRay> aim = std::nullopt) {
        const int64_t now = base + ms * 1'000'000ll;
        hands[0].captureNs = now;
        return gaze.Step(aim.value_or(ray), ray, hands, true, now, outsideDashboard, lockReady);
    };
    assert(step(0, start, true, eye).button == GazeButton::None);
    hands[0] = {1, 5, 0, true, true};
    if (outsideDashboard) {
        const auto waiting = step(10, start, false);
        assert(waiting.lockMouse && waiting.button == GazeButton::None);
    }
    const auto down = step(45, start);
    assert(down.button == GazeButton::Down && down.lockMouse == outsideDashboard);
    assert(!AimMoved(eye, down.deviceRay));
    assert(!AimMoved(eye, step(75, start, true, glance).deviceRay));
    assert(!AimMoved(eye, step(105, start, true, glance).deviceRay));
    assert(!AimMoved(eye, step(120, turned, true, glance).deviceRay));

    // Looking away from the hand during a grab must not release it.
    hands[0].eligible = false;
    const auto moving = step(145, turned, true, glance);
    const auto expected = FollowHead(eye, start, turned);
    assert(moving.button == GazeButton::None && AimMoved(eye, moving.deviceRay));
    assert(AimMoved(moving.deviceRay, expected));
    const auto placed = step(190, turned, true, glance);
    assert(!AimMoved(expected, placed.deviceRay) && AimMoved(turned, placed.deviceRay));
    hands[0].pinching = false;
    const auto up = step(205, afterRelease);
    assert(up.button == GazeButton::Up && up.lockMouse == outsideDashboard);
    assert(!AimMoved(placed.deviceRay, up.deviceRay));
    // The laser can resume aiming while SteamVR reads the last drag pose.
    const auto settled = step(345, afterRelease);
    assert(!settled.lockMouse && !AimMoved(afterRelease, settled.ray));
    assert(!AimMoved(placed.deviceRay, settled.deviceRay));

    // A new pinch during the final pose hold is queued. Its aim cannot
    // overwrite the raw pose SteamVR is still using to place the window.
    hands[0] = {2, 5, 0, true, true};
    const auto queued = step(365, afterRelease);
    assert(queued.button == GazeButton::None && !AimMoved(placed.deviceRay, queued.deviceRay));
    assert(step(455, afterRelease, false).button ==
           (outsideDashboard ? GazeButton::None : GazeButton::Down));
    if (outsideDashboard) assert(step(490, afterRelease).button == GazeButton::Down);
}

static void CheckTwoFistMenu() {
    TwoFistMenuGesture menu;
    constexpr int64_t base = 1'000'000'000;
    const auto step = [&](int ms, bool left, bool right, uint32_t rightId = 2) {
        const int64_t capture = base + ms * 1'000'000ll;
        return menu.Step(capture, capture, 1, rightId, left, right, true);
    };
    // Fists already closed at startup, a single fist, and a quick squeeze
    // cannot toggle the menu.
    assert(!step(0, true, true));
    assert(!step(80, false, false));
    assert(!step(160, true, false));
    assert(!step(220, true, true));
    assert(!step(290, false, false));
    assert(!step(350, true, true));
    assert(!menu.Step(base + 350'000'000, base + 750'000'000, 1, 2, true, true, true));
    for (int ms = 760; ms < 1760; ms += 100) assert(!step(ms, true, true));
    assert(step(1760, true, true));
    assert(!step(1860, true, true));
    assert(!step(1960, false, true));
    for (int ms = 2060; ms <= 3060; ms += 100) assert(!step(ms, true, true));

    // Releasing both hands enables the next toggle. Reassigning a hand
    // partway through the hold restarts the timer.
    assert(!step(3160, false, false));
    assert(!step(3260, true, true));
    assert(!step(3360, true, true));
    for (int ms = 3460; ms < 4460; ms += 100) assert(!step(ms, true, true, 3));
    assert(step(4460, true, true, 3));
}

static void CheckQuickMenu() {
    QuickMenuHover hover;
    const int64_t start = 1'000'000'000;
    assert(hover.Update(0, start) == -1);
    assert(hover.Update(0, start + 30'000'000) == 0);
    assert(hover.Update(-1, start + 34'000'000) == 0);
    assert(hover.Update(1, start + 44'000'000) == 0);
    assert(hover.Update(0, start + 54'000'000) == 0);
    assert(hover.Update(1, start + 64'000'000) == 0);
    assert(hover.Update(1, start + 94'000'000) == 1);
    const V viewer{}, palm{0.2, -0.28, -0.55};
    const V movedBy{0.07, 0.04, -0.09};
    const auto plane = QuickMenuPlane::AtHand(palm, viewer, 0.30, 0.22).value();
    const auto moved = QuickMenuPlane::AtHand(palm + movedBy, viewer + movedBy, 0.30, 0.22).value();
    assert(Length(moved.center - plane.center - movedBy) < 1e-8);
    assert(!QuickMenuPlane::AtHand(viewer, viewer, 0.30, 0.22));
    const V button = plane.center + plane.up * 0.05 - plane.right * 0.07;
    const V ray = button - viewer;
    const auto depth = plane.Intersect({viewer, ray * (1 / Length(ray))});
    assert(depth && std::abs(*depth - Length(ray)) < 1e-8);
    const auto tip = plane.Project(button + plane.normal * 0.02);
    assert(tip.x < 0.5 && tip.y < 0.5 && std::abs(tip.z - 0.02) < 1e-8);
    assert(!plane.Intersect({button - plane.normal, plane.normal}));

    QuickMenuClick click;
    assert(click.Step(1, true, 0) == -1);  // the pinch was already down
    assert(click.Step(1, false, 0) == -1);
    assert(click.Step(1, true, 1) == 0);   // activate the aim before the pinch
    assert(click.Step(1, true, 1) == -1);
    assert(click.Step(2, true, 1) == -1);  // newly acquired hand
    assert(click.Step(2, false, 1) == -1);
    assert(click.Step(2, true, 0, true) == 0);  // use the recorded pre-pinch ray
    using namespace framehands;
    assert(QuickMenuAnchorSide("left") == 0);
    assert(QuickMenuAnchorSide("right") == 1);
    assert(QuickMenuAnchorSide("") == 1);
    assert(SerializeQuickItems(ParseQuickItems(kDefaultQuickItems)) == kDefaultQuickItems);
    assert(SerializeQuickItems(ParseQuickItems("colour,obsolete,overlay")) == "overlay,colour");
    assert(SerializeQuickItems(ParseQuickItems("none")) == "none");
}

static void CheckDirectTouch() {
    const V hit{0, 0, -0.6}, normal{0, 0, 1};
    assert(NearTouchSurface({0.04, 0, -0.55}, hit, normal));
    assert(!NearTouchSurface({0.04, 0, -0.40}, hit, normal));  // keep the ordinary pinch laser at a distance
    assert(!NearTouchSurface({0.14, 0, -0.58}, hit, normal));  // cursor belongs to a different part of the panel
    assert(!NearTouchSurface({0, 0, -0.70}, hit, normal));
    FingertipContact touch;
    const int64_t base = 1'000'000'000;
    const auto sample = [&](int ms, double gap, double u = 0.0, uint64_t panel = 1, uint32_t hand = 1) {
        const auto now = base + ms * 1'000'000;
        return touch.Step(hand, now, now, TouchPoint{panel, u, 0, gap, 0.2, 0.2});
    };
    const auto missing = [&](int ms) { return touch.Step(0, 0, base + ms * 1'000'000, {}); };
    assert(!sample(0, 0.006).tap);  // acquiring a finger against the panel never presses
    assert(sample(30, 0.060).hover);
    const auto fast = sample(65, -0.055, 0.08);  // passes entirely through the tap zone between frames
    assert(fast.down && fast.tap && fast.tap->u > 0.032 && fast.tap->u < 0.035);
    assert(!sample(65, -0.055, 0.08).tap);
    assert(missing(90).down);  // brief loss holds the original press
    assert(sample(124, 0.001).down);
    assert(sample(124, 0.001).hover->panel == 1);
    assert(!sample(150, 0.045).down);
    assert(sample(177, 0.006).tap);  // lifting rearms immediately
    assert(!missing(310).down);
    assert(!sample(320, 0.006).tap);
    assert(!sample(350, 0.080, 0.12).tap);
    assert(!missing(360).tap);
    assert(!sample(380, 0.006, 0.12).tap);  // a recovered sample cannot complete an old crossing
    assert(!sample(410, 0.055).tap);
    assert(!sample(440, 0.006, 0, 2).tap);  // hopping to another panel does not click it
    assert(!sample(470, 0.060, 0.24, 2).tap);
    assert(!sample(500, 0.006, 0.24, 2).tap);  // outside the physical edge
    assert(!sample(530, 0.060, 0, 2).tap);
    assert(!sample(560, 0.006, 0, 2, 2).tap);  // a different hand cannot inherit the tap

    FingertipContact native;
    TouchPoint hover{7, 0, 0, 0.050, 1, 1, AimRay{{0.01, 0, -0.5}, {0, 0, 1}}};
    TouchPoint next{7, 0, 0, 0.006, 1, 1, AimRay{{0.02, 0, -0.5}, {0, 0, 1}}};
    assert(!native.Step(1, base, base, hover).tap);
    const auto nativeTap = native.Step(1, base + 33'000'000, base + 33'000'000, next).tap;
    assert(nativeTap && nativeTap->hit && std::abs(nativeTap->hit->origin.x - 0.0186) < 0.001);
    native = {};
    assert(!native.Step(1, base, base, hover).tap);
    next.hit->origin.z = -0.4;
    assert(!native.Step(1, base + 33'000'000, base + 33'000'000, next).tap);

    native = {};
    assert(!native.Step(1, base, base, hover).tap);
    const auto through = ContinueTouchPlane(hover, {0.013, 0, -0.67}, 0.04);
    assert(through && !ContinueTouchPlane(hover, {0.08, 0, -0.67}, 0.04));
    assert(!ContinueTouchPlane(hover, {0.013, 0, -0.80}, 0.04));
    const auto deepTap = native.Step(1, base + 33'000'000, base + 33'000'000, through);
    assert(deepTap.down && deepTap.tap && deepTap.hover);
    assert(!native.Step(1, base + 66'000'000, base + 66'000'000, through).tap);
    assert(!native.Step(1, base + 99'000'000, base + 99'000'000, hover).down);

    TouchSwipe poke;
    poke.Begin(*deepTap.tap, {0.013, 0, -0.67}, base);
    assert(poke.PressReady(true, 0));
    poke.Move(hover, {0.08, 0, -0.5}, base + 33'000'000);
    assert(!poke.Scrolling());

    TouchSwipe swipe;
    const TouchPoint start{1, 0, 0, 0, 0.3, 0.3};
    swipe.Begin(start, {}, base);
    auto moved = start;
    moved.v = 0.004;
    swipe.Move(moved, {}, base + 25'000'000);
    assert(!swipe.Scrolling());
    moved.v = 0.027;
    swipe.Move(moved, {}, base + 50'000'000);
    assert(swipe.Scrolling() && swipe.Output(base + 50'000'000)[1] < 0);
    assert(swipe.Output(base + 130'000'000) == TouchSwipe::Axes{});
    swipe.Begin(start, {}, base);
    moved = start;
    assert(!swipe.PressReady(true, 60'000'000) && swipe.PressReady(false, 60'000'000));
    moved.u = 0.040;
    swipe.Move(moved, {}, base + 33'000'000);
    assert(!swipe.Scrolling()); // A single sideways jump cannot start scrolling.
    swipe.Move(moved, {}, base + 33'000'000);
    assert(!swipe.Scrolling());
    moved.u = 0.057;
    swipe.Move(moved, {}, base + 66'000'000);
    assert(swipe.Scrolling() && swipe.Output(base + 66'000'000)[0] < 0);
    assert(swipe.Output(base + 66'000'000)[1] == 0);
    moved = start;
    moved.u = 0.018;
    moved.v = 0.045;
    swipe.Move(moved, {}, base + 99'000'000);
    assert(swipe.Output(base + 99'000'000)[0] > 0);  // reversal stays on the locked horizontal axis
    assert(swipe.Output(base + 99'000'000)[1] == 0);
    swipe.Begin(start, {}, base);
    moved = start;
    moved.v = -0.012;
    swipe.Move(moved, {}, base + 33'000'000);
    moved.v = -0.026;
    swipe.Move(moved, {}, base + 66'000'000);
    assert(swipe.Scrolling() && swipe.Output(base + 66'000'000)[1] > 0);
    moved = hover;
    moved.worldOnly = true;
    moved.gap = 0.006;
    swipe.Begin(moved, {0, 0, -0.5}, base);
    moved.u = 0.09;  // UI may jump even if the fingertip is stationary.
    swipe.Move(moved, {0, 0, -0.5}, base + 25'000'000);
    moved.u = 0.18;
    swipe.Move(moved, {0, 0, -0.5}, base + 50'000'000);
    assert(!swipe.Scrolling());
    swipe.Move(moved, {-0.012, 0.002, -0.5}, base + 75'000'000);
    swipe.Move(moved, {-0.029, 0.004, -0.5}, base + 100'000'000);
    assert(swipe.Scrolling() && swipe.Output(base + 100'000'000)[0] > 0);
    assert(swipe.Output(base + 100'000'000)[1] == 0);
    swipe.Begin(start, {}, base);
    moved = start;
    moved.u = 0.014;
    moved.gap = -0.014;
    swipe.Move(moved, {}, base + 33'000'000);
    moved.u = 0.030;
    moved.gap = -0.026;
    swipe.Move(moved, {}, base + 66'000'000);
    assert(!swipe.Scrolling() && swipe.PressReady(true, 66'000'000));
}

int main() {
    CheckAim();
    CheckPointWithHand();
    CheckPointWristJitter();
    CheckPointPinch();
    CheckGrabJitter(3);  // 30 Hz cameras
    CheckGrabJitter(6);  // 15 Hz cameras
    CheckGrab();
    CheckGrabReacquisition();
    CheckGaze();
    CheckEyeAim();
    CheckGazeDrag(false);
    CheckGazeDrag(true);
    CheckTwoFistMenu();
    CheckQuickMenu();
    CheckDirectTouch();
    std::cout << "Pointer aim, window grabs, gaze, and quick menu checks passed\n";
}
