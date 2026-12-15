#pragma once

#include "pointer_aim.h"
#include <array>

namespace pointer_pose {

inline constexpr double kTouchPenetration = 0.20;

inline bool NearTouchSurface(V fingertip, V contact, V normal) {
    const V delta = fingertip - contact;
    const double gap = Dot(delta, normal);
    return gap >= -0.045 && gap <= 0.10 && Length(delta - normal * gap) <= 0.085;
}

// u/v are panel-local coordinates in metres from its centre, v pointing up.
struct TouchPoint {
    uint64_t panel = 0;
    double u = 0, v = 0, gap = 0, halfWidth = 0, halfHeight = 0;
    std::optional<AimRay> hit{};  // Exact world-space hit for a panel without a usable local transform.
    bool worldOnly = false;
    V right{};
    bool Inside(double margin = 0) const {
        return std::abs(u) <= halfWidth + margin && std::abs(v) <= halfHeight + margin;
    }
};

// The runtime may stop reporting the intersection as the fingertip crosses it.
// Reuse the last confirmed hit only within a small patch on that same surface.
inline std::optional<TouchPoint> ContinueTouchPlane(TouchPoint point, V tip, double reach) {
    if (!point.hit || !point.Inside()) return std::nullopt;
    const V delta = tip - point.hit->origin;
    const double depth = Dot(delta, point.hit->direction);
    if (depth < -kTouchPenetration || depth > 0.10 || Length(delta - point.hit->direction * depth) > reach)
        return std::nullopt;
    point.gap = depth;
    return point;
}

struct TouchContact {
    std::optional<TouchPoint> hover, tap;
    bool down = false;
    std::optional<TouchPoint> motion{};
};

class TouchSwipe {
public:
    using Axes = std::array<double, 2>;
    static constexpr int64_t kSwipeWindowNs = 145'000'000;

    void Begin(const TouchPoint &point, V fingertip, int64_t now) {
        start_ = point;
        tip_ = fingertip;
        last_ = {};
        began_ = updated_ = now;
        axis_ = 0;
        poke_ = point.gap <= -0.022;
        direction_.reset();
        lastDelta_ = {};
    }

    void Move(const TouchPoint &point, V fingertip, int64_t now) {
        if (!start_ || point.panel != start_->panel || now <= updated_ || poke_) return;
        if (!direction_ && (point.gap <= -0.022 || now - began_ >= kSwipeWindowNs)) {
            poke_ = true;
            return;
        }
        // Project the measured finger onto the original plane. Changing cursor
        // coordinates and moving UI must not produce swipe motion on their own.
        double vertical, horizontal;
        if (start_->hit) {
            const auto normal = start_->hit->direction;
            const auto across = Length(start_->right) > 0.5 ? start_->right - normal * Dot(start_->right, normal) :
                Cross({0, 1, 0}, normal);
            const double length = Length(across);
            if (length < 0.1) return;
            const auto right = across * (1.0 / length);
            const auto up = Cross(normal, right);
            const auto travel = fingertip - tip_;
            vertical = Dot(travel, up);
            horizontal = Dot(travel, right);
        } else {
            vertical = point.v - start_->v;
            horizontal = point.u - start_->u;
        }
        const Axes motion{horizontal, vertical};
        const Axes delta{motion[0] - last_[0], motion[1] - last_[1]};
        const auto elapsed = now - updated_;
        if (!direction_) {
            // A swipe needs two consecutive movements in the same direction.
            // A reach that is mostly into the screen is a press.
            const size_t dominant = std::abs(vertical) >= 0.85 * std::abs(horizontal) ? 1 : 0;
            const double along = motion[dominant], step = delta[dominant], previous = lastDelta_[dominant];
            if (std::abs(along) >= 0.024 && std::abs(step) >= 0.003 && std::abs(previous) >= 0.003 &&
                step * previous > 0 && step * along > 0 && elapsed <= 95'000'000 &&
                std::abs(along) >= 1.6 * std::abs(point.gap - start_->gap)) direction_ = dominant;
        }
        if (direction_) {
            // Drag the content with the finger, so the scroll axis opposes its motion.
            const double step = delta[*direction_];
            const double speed = elapsed <= 95'000'000 && std::abs(step) < 0.10 ?
                -step / std::max(elapsed / 1e9, 0.015) : 0.0;
            axis_ = std::abs(speed) > 0.025 ?
                std::copysign(std::clamp(0.27 + std::abs(speed) * 1.35, 0.0, 1.0), speed) : 0.0;
        }
        lastDelta_ = elapsed <= 95'000'000 ? delta : Axes{};
        last_ = motion;
        updated_ = now;
    }

    bool Scrolling() const { return direction_.has_value(); }
    bool PressReady(bool held, int64_t age) const { return !Scrolling() && (!held || poke_ || age >= kSwipeWindowNs); }
    Axes Output(int64_t now) const {
        Axes value{};
        if (direction_ && now - updated_ <= 75'000'000) value[*direction_] = axis_;
        return value;
    }

private:
    std::optional<TouchPoint> start_;
    V tip_{};
    Axes last_{}, lastDelta_{};
    double axis_ = 0;
    int64_t began_ = 0, updated_ = 0;
    bool poke_ = false;
    std::optional<size_t> direction_;
};

class FingertipContact {
public:
    TouchContact Step(uint32_t hand, int64_t sample, int64_t now, std::optional<TouchPoint> point) {
        if (hand && hand != hand_) {
            *this = {};
            hand_ = hand;
        }
        if (!point || !hand || sample <= 0 || now - sample >= kHoldNs) {
            armed_ = false;
            previous_.reset();
            if (now - last_ >= kHoldNs) *this = {};
            return {hover_, {}, down_};
        }
        if (sample <= last_) return {hover_, {}, down_};
        if (sample - last_ >= kHoldNs || (previous_ && point->panel != previous_->panel)) {
            armed_ = down_ = false;
            previous_.reset();
            hover_.reset();
        }
        const auto previous = previous_;
        previous_ = point;
        panel_ = point->panel;
        last_ = sample;
        std::optional<TouchPoint> tap;
        constexpr double press = 0.012, lift = 0.033;
        if (down_ && (point->gap >= lift || point->gap < -kTouchPenetration || !point->Inside(0.018))) down_ = false;
        if (!down_ && point->gap >= lift) armed_ = true;
        if (!down_ && armed_ && previous && previous->gap > press && point->gap <= press) {
            const double travel = previous->gap - point->gap;
            const double t = (previous->gap - press) / travel;
            auto contact = *point;
            if (previous->worldOnly == point->worldOnly) {
                contact.u = previous->u + (point->u - previous->u) * t;
                contact.v = previous->v + (point->v - previous->v) * t;
            }
            if (previous->hit && contact.hit)
                contact.hit->origin = previous->hit->origin + (contact.hit->origin - previous->hit->origin) * t;
            const bool sameSurface = !previous->hit || !point->hit ||
                std::abs(Dot(point->hit->origin - previous->hit->origin, point->hit->direction)) < 0.045;
            if (travel <= 0.24 && point->gap >= -kTouchPenetration && sameSurface && contact.Inside()) {
                tap = contact;
                down_ = true;
                pressed_ = sample;
                hover_ = contact;
            }
            armed_ = false;
        }
        if (!point->Inside(down_ ? 0.018 : 0.0) || point->gap > 0.095 || point->gap < (down_ ? -kTouchPenetration : -0.006))
            hover_.reset();
        else if (!tap && (!down_ || sample - pressed_ > 45'000'000 || !hover_))
            hover_ = down_ && hover_ && std::hypot(point->u - hover_->u, point->v - hover_->v) < 0.004
                ? hover_ : point;
        return {hover_, tap, down_, down_ ? point : std::nullopt};
    }

    uint64_t Panel() const { return panel_; }
    bool Down() const { return down_; }

private:
    static constexpr int64_t kHoldNs = 120'000'000;
    uint32_t hand_ = 0;
    uint64_t panel_ = 0;
    int64_t last_ = 0, pressed_ = 0;
    bool armed_ = false, down_ = false;
    std::optional<TouchPoint> previous_, hover_;
};

}  // namespace pointer_pose
