#pragma once

#include "pointer_aim.h"

namespace pointer_pose {

// u/v are panel-local coordinates in metres from its centre, v pointing up.
struct TouchPoint {
    uint64_t panel = 0;
    double u = 0, v = 0, gap = 0, halfWidth = 0, halfHeight = 0;
    std::optional<AimRay> hit{};  // Exact world-space hit for a panel without a usable local transform.
    bool worldOnly = false;
    bool Inside(double margin = 0) const {
        return std::abs(u) <= halfWidth + margin && std::abs(v) <= halfHeight + margin;
    }
};

struct TouchContact {
    std::optional<TouchPoint> hover, tap;
    bool down = false;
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
        if (down_ && (point->gap >= lift || !point->Inside(0.018))) down_ = false;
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
            if (travel < 0.16 && sameSurface && contact.Inside()) {
                tap = contact;
                down_ = true;
                pressed_ = sample;
                hover_ = contact;
            }
            armed_ = false;
        }
        if (!point->Inside(down_ ? 0.018 : 0.0) || point->gap > 0.095 || point->gap < (down_ ? -0.09 : -0.006))
            hover_.reset();
        else if (!tap && (!down_ || sample - pressed_ > 45'000'000 || !hover_))
            hover_ = down_ && hover_ && std::hypot(point->u - hover_->u, point->v - hover_->v) < 0.004
                ? hover_ : point;
        return {hover_, tap, down_};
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
