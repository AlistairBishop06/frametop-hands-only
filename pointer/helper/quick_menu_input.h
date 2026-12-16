#pragma once

#include "pointer_aim.h"

namespace pointer_pose {

struct QuickMenuPlane {
    V center, right, up, normal;
    double width, height;

    static std::optional<QuickMenuPlane> AtHand(V palm, V viewer, double width, double height) {
        const V facing = viewer - palm;
        const double range = Length(facing);
        if (!std::isfinite(range) || range < 0.20) return std::nullopt;
        const V normal = facing * (1.0 / range);
        const V horizontal = Cross({0, 1, 0}, normal);
        const double horizontalLength = Length(horizontal);
        if (horizontalLength < 0.1) return std::nullopt;
        const V right = horizontal * (1.0 / horizontalLength);
        const V up = Cross(normal, right);
        return QuickMenuPlane{palm + up * (height * 0.5 + 0.025) - normal * 0.04,
                              right, up, normal, width, height};
    }

    // Texture coordinates from top left. Z is signed distance from the front surface.
    V Project(V point) const {
        const V delta = point - center;
        return {0.5 + Dot(delta, right) / width, 0.5 - Dot(delta, up) / height, Dot(delta, normal)};
    }

    std::optional<double> Intersect(AimRay ray) const {
        const double approach = Dot(normal, ray.direction);
        if (approach > -0.05) return std::nullopt;
        const double distance = Dot(normal, center - ray.origin) / approach;
        if (!std::isfinite(distance) || distance <= 0.0) return std::nullopt;
        const auto uv = Project(ray.origin + ray.direction * distance);
        return Inside(uv) ? std::optional<double>(distance) : std::nullopt;
    }

    static bool Inside(V uv) { return uv.x >= 0 && uv.x < 1 && uv.y >= 0 && uv.y < 1; }
};

class QuickMenuClick {
public:
    int Step(uint32_t hand, bool down, int aimed, bool hasPinchAim = false) {
        if (!hand || hand != hand_) {
            *this = {};
            hand_ = hand;
        }
        if (!hand) return -1;
        int selected = -1;
        if (!down) {
            pinchReady_ = true;
            lastAim_ = aimed;
        } else {
            if (pinchReady_) selected = hasPinchAim ? aimed : lastAim_;
            pinchReady_ = false;
        }
        return selected;
    }

private:
    uint32_t hand_ = 0;
    int lastAim_ = -1;
    bool pinchReady_ = false;
};

class QuickMenuHover {
public:
    int Update(int hit, int64_t now) {
        if (hit != candidate_) {
            candidate_ = hit;
            since_ = now;
        }
        if (now - since_ >= 30'000'000) shown_ = candidate_;
        return shown_;
    }

private:
    int candidate_ = -1, shown_ = -1;
    int64_t since_ = 0;
};

}  // namespace pointer_pose
