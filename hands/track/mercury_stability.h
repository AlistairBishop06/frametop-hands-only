#pragma once

#include "../../config/tracking_rate.h"
#include "geom.h"

#include <algorithm>
#include <cstdint>

namespace mercury_tracking {

inline constexpr int64_t kTrackGapNs = 300'000'000;
inline constexpr double kActiveInterval = 1.0 / framehands::kMaxTrackingHz;

class FrameCadence {
public:
    uint64_t next(uint64_t capture, uint64_t previous_deadline, uint64_t interval) {
        // Keep the phase on a faster camera. Scheduling from each accepted frame
        // would divide 60 Hz by two when aiming for any rate between 30 and 60.
        const bool same_phase = interval == interval_ && previous_deadline &&
                                capture >= previous_deadline && capture - previous_deadline < interval;
        interval_ = interval;
        return same_phase ? previous_deadline + interval : capture + interval - 4'000'000;
    }
private:
    uint64_t interval_ = 0;
};

inline V3 palm_center(const V3 (&points)[21]) {
    return (points[0] + points[5] + points[9] + points[13] + points[17]) * 0.2;
}

inline V3 cross(V3 a, V3 b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

inline constexpr std::array<int, 3> kTips{4, 8, 12};

inline double seed_bounds(const V2 (&points)[21], int width, int height, V2 &center) {
    constexpr int palm[] = {0, 5, 9, 13, 17};
    V2 middle{};
    double span = 0;
    for (int joint : palm) {
        middle = middle + points[joint] * 0.2;
        span = std::max(span, norm(points[joint] - points[0]));
    }
    if (!(span >= 4 && middle[0] >= 0 && middle[0] < width && middle[1] >= 0 && middle[1] < height)) return 0;
    // A stray finger prediction must not shift or grow the entire crop.
    V2 lo = middle, hi = middle;
    for (V2 point : points) {
        if (!(norm(point - middle) <= 2.3 * span)) continue;
        for (int axis = 0; axis < 2; ++axis) {
            lo[axis] = std::min(lo[axis], point[axis]);
            hi[axis] = std::max(hi[axis], point[axis]);
        }
    }
    center = (lo + hi) * 0.5;
    center[0] = std::clamp(center[0], 0.0, double(width - 1));
    center[1] = std::clamp(center[1], 0.0, double(height - 1));
    const double size = std::max(hi[0] - lo[0], hi[1] - lo[1]);
    return size <= std::max(width, height) ? size : 0;
}

inline bool similar_length(V3 fitted, V3 measured, double low, double high) {
    const double length = norm(fitted), sample = norm(measured);
    return length > 0.005 && sample >= low * length && sample <= high * length;
}

// Midpoint of the closest points on two observed rays. Ignore a poorly
// conditioned depth estimate, inconsistent rays, or an occluded tip far from the fit.
inline bool stereo_landmark(V3 left, V3 right, V3 u, V3 v, V3 fitted, double max_offset, V3 &point) {
    const double c = dot(u, v), det = 1 - c * c;
    if (!(det > 0.015)) return false;
    const V3 baseline = right - left;
    const double a = dot(baseline, u), b = dot(baseline, v);
    const double x = (a - c * b) / det, y = (c * a - b) / det;
    if (!(x > 0.10 && y > 0.10 && x < 1.25 && y < 1.25)) return false;
    const V3 p = left + u * x, q = right + v * y;
    point = (p + q) * 0.5;
    return norm(p - q) <= 0.008 && norm(point - fitted) <= max_offset;
}

class PoseContinuity {
public:
    // Limit depth changes when a single view or a camera handoff makes distance
    // ambiguous. Translating the whole hand preserves finger positions relative to its palm.
    bool accept(V3 (&points)[21], V3 eye, unsigned views, double residual, bool changed_pair, int64_t now) {
        V3 palm = palm_center(points);
        const V3 axis = points[9] - points[0], across = points[17] - points[5];
        const V3 plane = cross(axis, across);
        const double reach = norm(palm);
        if (!(reach >= 0.11 && reach <= 1.15 && norm(plane) > 0.0004)) return false;
        const V3 normal = unit(plane);
        const V3 forward = unit(axis);
        if (time_ && now <= time_) return false;
        const int64_t elapsed = now - time_;
        restarted_ = false;
        if (!time_ || elapsed > kTrackGapNs) {
            palm_ = palm;
            normal_ = normal;
            forward_ = forward;
            time_ = now;
            votes_ = 0;
            velocity_ = {};
            views_ = views;
            depth_limited_ = false;
            return true;
        }

        const double dt = std::min(elapsed / 1e9, 0.050);
        const bool clean = views == 3 && residual >= 0 && residual <= 0.012 && !changed_pair;
        bool limited = false;
        if (!clean || views_ != views || depth_limited_) {
            const V3 ray = unit(palm - eye);
            const double change = dot(palm - palm_, ray);
            const double max_speed = (views == 3 ? 1.0 : 0.55) + std::min(1.1, std::abs(dot(velocity_, ray)));
            const double max_depth = 0.008 + max_speed * dt;
            const V3 correction = ray * (std::clamp(change, -max_depth, max_depth) - change);
            limited = std::abs(change) > max_depth;
            for (auto &point : points) point = point + correction;
            palm = palm + correction;
        }

        // Check the palm orientation as well as its position. A rejected pose
        // must agree with the next observation before it can become the new track.
        const V3 delta = palm - palm_;
        const double envelope = 0.025 + std::max(2.5, norm(velocity_) + 0.85) * dt;
        const double flip_limit = clean ? -0.45 : -0.05;
        const bool turned_over = std::min(dot(normal, normal_), dot(forward, forward_)) < flip_limit;
        if (norm(delta) > envelope || turned_over) {
            const bool agrees = votes_ && now - pending_time_ <= 100'000'000 && norm(palm - pending_) < 0.07 &&
                                 std::min(dot(normal, pending_normal_), dot(forward, pending_forward_)) > 0.7;
            votes_ = agrees ? votes_ + 1 : 1;
            pending_ = palm;
            pending_normal_ = normal;
            pending_forward_ = forward;
            pending_time_ = now;
            if (votes_ < (clean ? 2 : 3)) return false;
            restarted_ = norm(delta) > envelope;
        }
        votes_ = 0;
        const V3 measured = delta * (1e9 / elapsed);
        const double speed = norm(measured);
        velocity_ = restarted_ ? V3{} : (velocity_ + measured * (speed > 5 ? 5 / speed : 1)) * 0.5;
        palm_ = palm;
        normal_ = normal;
        forward_ = forward;
        time_ = now;
        views_ = views;
        depth_limited_ = limited;
        return true;
    }
    bool restarted() const { return restarted_; }

private:
    V3 palm_{}, normal_{}, forward_{}, velocity_{}, pending_{}, pending_normal_{}, pending_forward_{};
    int64_t time_ = 0, pending_time_ = 0;
    unsigned views_ = 0;
    int votes_ = 0;
    bool depth_limited_ = false, restarted_ = false;
};

} // namespace mercury_tracking
