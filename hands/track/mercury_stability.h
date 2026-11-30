#pragma once

#include "geom.h"

#include <algorithm>
#include <cstdint>

namespace mercury_tracking {

inline constexpr int64_t kTrackGapNs = 300'000'000;

inline V3 palm_center(const V3 (&points)[21]) {
    return (points[0] + points[5] + points[9] + points[13] + points[17]) * 0.2;
}

class PoseContinuity {
public:
    // Limit depth changes when a single view or a camera handoff makes distance
    // ambiguous. Translating the whole hand preserves finger positions relative to its palm.
    bool accept(V3 (&points)[21], V3 eye, unsigned views, double residual, bool changed_pair, int64_t now) {
        V3 palm = palm_center(points);
        if (time_ && now <= time_) return false;
        const int64_t elapsed = now - time_;
        if (!time_ || elapsed > kTrackGapNs) {
            palm_ = palm;
            time_ = now;
            pending_time_ = 0;
            velocity_ = {};
            views_ = views;
            depth_limited_ = false;
            return true;
        }

        const double dt = elapsed / 1e9;
        bool limited = false;
        if (views != 3 || residual < 0 || residual > 0.012 || changed_pair || views_ != views || depth_limited_) {
            const V3 ray = unit(palm - eye);
            const double change = dot(palm - palm_, ray);
            const double max_speed = (views == 3 ? 1.0 : 0.55) + std::min(1.1, std::abs(dot(velocity_, ray)));
            const double max_depth = 0.008 + max_speed * dt;
            const V3 correction = ray * (std::clamp(change, -max_depth, max_depth) - change);
            limited = std::abs(change) > max_depth;
            for (auto &point : points) point = point + correction;
            palm = palm + correction;
        }

        // Let fast movements through. When a pose jumps beyond the motion envelope,
        // wait for a second nearby observation before moving the published hand there.
        const V3 delta = palm - palm_;
        const double envelope = 0.045 + std::max(2.5, norm(velocity_) + 1.0) * dt;
        if (norm(delta) > envelope &&
            (!pending_time_ || now - pending_time_ > 160'000'000 || norm(palm - pending_) > 0.06)) {
            pending_ = palm;
            pending_time_ = now;
            return false;
        }
        pending_time_ = 0;
        const V3 measured = delta * (1 / dt);
        const double speed = norm(measured);
        velocity_ = (velocity_ + measured * (speed > 5 ? 5 / speed : 1)) * 0.5;
        palm_ = palm;
        time_ = now;
        views_ = views;
        depth_limited_ = limited;
        return true;
    }

private:
    V3 palm_{}, velocity_{}, pending_{};
    int64_t time_ = 0, pending_time_ = 0;
    unsigned views_ = 0;
    bool depth_limited_ = false;
};

class Fallback {
public:
    bool prefer_legacy(int64_t now, bool mercury_pose) {
        if (mercury_pose) {
            last_pose_ = now;
            if (legacy_ && ++mercury_frames_ >= 2) legacy_ = false;
        } else {
            mercury_frames_ = 0;
            if (!last_pose_ || now - last_pose_ >= 120'000'000) legacy_ = true;
        }
        return legacy_;
    }

private:
    int64_t last_pose_ = 0;
    int mercury_frames_ = 0;
    bool legacy_ = false;
};

} // namespace mercury_tracking
