#pragma once

#include "pointer_aim.h"

namespace pointer_pose {

inline std::optional<AimRay> HeadGazeRay(V head, V forward) {
    const double length = Length(forward);
    if (!std::isfinite(Length(head)) || !std::isfinite(length) || length < 0.5) return std::nullopt;
    return AimRay{head, forward * (1.0 / length)};
}

inline std::optional<AimRay> EyeGazeRay(AimRay head, V origin, V target) {
    const V offset = origin - head.origin;
    const double fromHead = Length(offset);
    const V sightline = target - origin;
    const double distance = Length(sightline);
    if (!std::isfinite(fromHead) || fromHead > 0.25 || !std::isfinite(distance) || distance < 0.001)
        return std::nullopt;
    const V direction = sightline * (1.0 / distance);
    if (Dot(direction, head.direction) < 0.25) return std::nullopt;
    return AimRay{origin, direction};
}

inline std::optional<double> GazeCursorDepth(AimRay ray, V cursor, double tipDepth = 0) {
    const V delta = cursor - ray.origin;
    const double depth = Dot(delta, ray.direction);
    // The compositor's cursor can be from a preceding frame. Use it only
    // when it is still on this sightline and in front of the headset.
    if (!std::isfinite(depth) || depth <= tipDepth + 0.012 || Length(delta - ray.direction * depth) > 0.012)
        return std::nullopt;
    return depth;
}

inline std::optional<double> GazePlaneDepth(AimRay ray, V centre, V normal, double radius) {
    const double facing = Dot(ray.direction, normal);
    if (facing >= -0.0001) return std::nullopt;
    const double depth = Dot(centre - ray.origin, normal) / facing;
    if (!std::isfinite(depth) || depth <= 0 ||
        Length(ray.origin + ray.direction * depth - centre) > radius) return std::nullopt;
    return depth;
}

enum class GazeSurface { Panel, Chrome, Compositor, Recent };

struct GazeDepth {
    double metres;
    GazeSurface surface;
};

inline constexpr double kGazeFreeDepth = 1.45;

class GazeDepthHold {
public:
    void Reset() { last_.reset(); }

    std::optional<GazeDepth> Step(AimRay ray, std::optional<GazeDepth> hit, int64_t now) {
        if (hit) {
            last_ = ray;
            depth_ = hit->metres;
            at_ = now;
            return hit;
        }
        if (!last_ || now - at_ > 220'000'000 || Dot(ray.direction, last_->direction) < 0.985 ||
            Length(ray.origin - last_->origin) > 0.12) return std::nullopt;
        const double depth = Dot(last_->origin + last_->direction * depth_ - ray.origin, ray.direction);
        return depth > 0 ? std::optional<GazeDepth>{{depth, GazeSurface::Recent}} : std::nullopt;
    }

private:
    std::optional<AimRay> last_;
    double depth_ = 0;
    int64_t at_ = 0;
};

inline AimRay GazeScreenRay(AimRay ray, std::optional<GazeDepth> depth) {
    // Keep the probe out in front even when an internal surface has no
    // public hit test. Leave room for chrome just in front of a panel.
    double advance = 0.55;
    if (depth && std::isfinite(depth->metres) && depth->metres > 0) {
        const double clearance = depth->surface == GazeSurface::Compositor ? 0.023 :
                                 depth->surface == GazeSurface::Panel ? 0.065 : 0.14;
        advance = std::max(std::min(0.35, depth->metres * 0.5), depth->metres - clearance);
    }
    ray.origin = ray.origin + ray.direction * advance;
    return ray;
}

inline AimRay BlendGazeRay(AimRay from, AimRay to, double fraction) {
    const V direction = from.direction + (to.direction - from.direction) * fraction;
    const double length = Length(direction);
    return {from.origin + (to.origin - from.origin) * fraction,
            length > 1e-6 ? direction * (1.0 / length) : to.direction};
}

class GazeAim {
public:
    bool UsingEyes() const { return eye_.has_value(); }
    void Reset() { *this = {}; }

    AimRay Step(AimRay head, const std::optional<AimRay> &sample, int64_t now) {
        constexpr int64_t kAcquireNs = 55'000'000;
        constexpr int64_t kBlinkHoldNs = 180'000'000;
        if (lastValid_ && now - lastValid_ >= kBlinkHoldNs) eye_.reset();
        if (!sample) {
            validSince_ = 0;
            return eye_.value_or(head);
        }
        if (!validSince_ || now - lastValid_ > 80'000'000) validSince_ = now;
        const double dt = std::clamp((now - lastValid_) / 1e9, 0.0, 0.04);
        lastValid_ = now;
        if (eye_) {
            // Smooth small fluctuations in room space while letting
            // deliberate shifts of attention move the cursor quickly.
            const double change = Length(sample->direction - eye_->direction);
            const double hz = 6.0 + std::clamp((change - 0.025) * 200.0, 0.0, 26.0);
            *eye_ = BlendGazeRay(*eye_, *sample, -std::expm1(-6.283185307179586 * hz * dt));
        } else if (now - validSince_ >= kAcquireNs) {
            eye_ = sample;
        }
        return eye_.value_or(head);
    }

private:
    std::optional<AimRay> eye_;
    int64_t validSince_ = 0, lastValid_ = 0;
};

inline AimRay FollowHead(AimRay grabbed, AimRay initialHead, AimRay head) {
    const Quaternion turn = AimRotation(head.direction) * AimRotation(initialHead.direction).Conjugate();
    // Preserve the offset at which the eyes selected the window. Turning
    // the head carries that ray without recentering it at the start of a drag.
    return {head.origin + Rotate(turn, grabbed.origin - initialHead.origin), Rotate(turn, grabbed.direction)};
}

struct GazeHand {
    uint32_t begins = 0;
    uint32_t id = 0;
    int64_t captureNs = 0;
    bool eligible = false;
    bool pinching = false;
};

enum class GazeButton { None, Down, Up };

struct GazeCursor {
    AimRay ray;
    AimRay deviceRay;
    GazeButton button;
    bool lockMouse;
};

class GazeClick {
public:
    bool Pressed() const { return pressedAt_ != 0; }
    void Reset() { *this = {}; }

    GazeCursor Step(AimRay live, AimRay head, const GazeHand (&hands)[2], bool pointerReady, int64_t now,
                    bool floating = false, bool lockReady = false) {
        constexpr int64_t kFreshNs = 300'000'000;
        constexpr int64_t kPendingNs = 600'000'000;
        constexpr int64_t kMinimumPressNs = 50'000'000;
        constexpr int64_t kMaximumPressNs = 4'000'000'000;
        constexpr int64_t kReleaseHoldNs = 45'000'000;
        constexpr int64_t kDragStartNs = 55'000'000;
        constexpr int64_t kDragBlendNs = 65'000'000;
        constexpr int64_t kDragReleaseNs = 250'000'000;
        const auto fresh = [&](const GazeHand &hand) {
            return hand.captureNs > 0 && now - hand.captureNs <= kFreshNs;
        };

        for (int side = 0; side < 2; ++side) {
            const auto &hand = hands[side];
            if (lastRay_ && owner_ < 0 &&
                hand.begins != begins_[side] && hand.eligible && fresh(hand)) {
                owner_ = side;
                handId_ = hand.id;
                pendingAt_ = now;
                heldRay_ = *lastRay_;
            }
            begins_[side] = hand.begins;
        }

        GazeButton button = GazeButton::None;
        bool lockMouse = locked_ && now < holdUntil_;
        if (owner_ >= 0) {
            const auto &hand = hands[owner_];
            const bool sameHand = fresh(hand) && hand.id == handId_;
            if (Pressed()) {
                const auto heldFor = now - pressedAt_;
                const bool released = !sameHand || !hand.pinching;
                if (heldFor >= kMinimumPressNs && (released || (!dragStartedAt_ && heldFor >= kMaximumPressNs))) {
                    button = GazeButton::Up;
                    pressedAt_ = 0;
                    owner_ = -1;
                    holdUntil_ = now + kReleaseHoldNs;
                    // SteamVR samples the controller again after mouse-up
                    // to commit a floated window's final world transform.
                    releasedRay_ = heldRay_;
                    deviceReleaseUntil_ = now + kDragReleaseNs;
                    lockMouse = locked_;
                    dragStartedAt_ = 0;
                } else {
                    lockMouse = locked_;
                    if (!released) {
                        if (!dragStartedAt_ && heldFor >= kDragStartNs && AimMoved(pressHead_, head))
                            dragStartedAt_ = now;
                        if (dragStartedAt_) {
                            const double fraction = std::min(double(now - dragStartedAt_) / kDragBlendNs, 1.0);
                            heldRay_ = BlendGazeRay(pressRay_, FollowHead(pressRay_, pressHead_, head), fraction);
                        }
                    }
                }
            } else {
                if (!sameHand || now - pendingAt_ >= kPendingNs) owner_ = -1;
                else if (pointerReady && now >= deviceReleaseUntil_) {
                    lockMouse = floating && hand.pinching;
                    if (!lockMouse || lockReady) {
                        button = GazeButton::Down;
                        pressedAt_ = now;
                        pressRay_ = heldRay_;
                        pressHead_ = head;
                        locked_ = lockMouse;
                    }
                }
            }
        }
        lastRay_ = owner_ >= 0 || now < holdUntil_ ? heldRay_ : live;
        return {*lastRay_, now < deviceReleaseUntil_ ? releasedRay_ : *lastRay_, button, lockMouse};
    }

private:
    std::optional<AimRay> lastRay_;
    AimRay heldRay_{}, pressRay_{}, pressHead_{}, releasedRay_{};
    uint32_t begins_[2]{}, handId_ = 0;
    int owner_ = -1;
    bool locked_ = false;
    int64_t pendingAt_ = 0, pressedAt_ = 0, holdUntil_ = 0, deviceReleaseUntil_ = 0, dragStartedAt_ = 0;
};

}  // namespace pointer_pose
