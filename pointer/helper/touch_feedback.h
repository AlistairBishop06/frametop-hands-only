#pragma once

#include "pointer_rotation.h"
#include <openvr.h>
#include <array>
#include <sys/types.h>

namespace pointer_pose {

int PlayTouchSound();

struct ContactMarker {
    V point, normal;
};

class TouchFeedback {
public:
    explicit TouchFeedback(const char *key) : key_(key) {}
    void Hover(std::optional<ContactMarker> marker, double gap, bool down, double range);
    void Ripple(unsigned slot, std::optional<ContactMarker> marker, int64_t age, double range);
    void Play(bool enabled);
    void Hide();
    void Destroy();

private:
    void Place(unsigned slot, ContactMarker marker, float width, float alpha);
    void Hide(unsigned slot);
    const char *key_;
    std::array<vr::VROverlayHandle_t, 3> overlays_{};
    std::array<bool, 3> shown_{};
    pid_t audio_ = 0;
};

inline constexpr int64_t kTouchRippleNs = 230'000'000;

}  // namespace pointer_pose
