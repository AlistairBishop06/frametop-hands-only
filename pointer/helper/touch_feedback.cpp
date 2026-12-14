#include "touch_feedback.h"

#include <cerrno>
#include <filesystem>
#include <spawn.h>
#include <string>
#include <sys/wait.h>

extern char **environ;

namespace pointer_pose {

void TouchFeedback::Place(unsigned slot, ContactMarker marker, float width, float alpha) {
    auto *api = vr::VROverlay();
    auto &overlay = overlays_[slot];
    if (!overlay) {
        const auto key = std::string(key_) + "." + std::to_string(slot);
        if (api->CreateOverlay(key.c_str(), "FrameHands touch feedback", &overlay) != vr::VROverlayError_None) return;
        api->SetOverlayFlag(overlay, vr::VROverlayFlags_VisibleInDashboard, true);
        api->SetOverlayFlag(overlay, vr::VROverlayFlags_NoBackside, true);
        api->SetOverlaySortOrder(overlay, 160);
        constexpr int n = 64;
        std::array<uint8_t, n * n * 4> pixels{};
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            const double r = std::hypot(x - (n - 1) * 0.5, y - (n - 1) * 0.5);
            const auto i = 4 * (y * n + x);
            const bool inner = r < 20;
            pixels[i] = slot || inner ? 151 : 15;
            pixels[i + 1] = slot || inner ? 255 : 39;
            pixels[i + 2] = slot || inner ? 228 : 36;
            const double mask = slot ? std::clamp(2.4 - std::abs(r - 25), 0.0, 1.0)
                                     : std::clamp(26.5 - r, 0.0, 1.0);
            pixels[i + 3] = uint8_t(255 * mask);
        }
        if (api->SetOverlayRaw(overlay, pixels.data(), n, n, 4) != vr::VROverlayError_None) {
            api->DestroyOverlay(overlay);
            overlay = 0;
            return;
        }
    }
    const auto rotation = AimRotation(marker.normal * -1);
    const auto x = Rotate(rotation, {1, 0, 0}), y = Rotate(rotation, {0, 1, 0});
    const auto n = marker.normal;
    const auto p = marker.point + n * (slot ? 0.004 : 0.006);
    const vr::HmdMatrix34_t pose{{{float(x.x),float(y.x),float(n.x),float(p.x)},
                                  {float(x.y),float(y.y),float(n.y),float(p.y)},
                                  {float(x.z),float(y.z),float(n.z),float(p.z)}}};
    api->SetOverlayWidthInMeters(overlay, width);
    api->SetOverlayAlpha(overlay, alpha);
    if (api->SetOverlayTransformAbsolute(overlay, vr::TrackingUniverseRawAndUncalibrated, &pose) != vr::VROverlayError_None) {
        Hide(slot);
        return;
    }
    if (!shown_[slot]) shown_[slot] = api->ShowOverlay(overlay) == vr::VROverlayError_None;
}

void TouchFeedback::Hide(unsigned slot) {
    if (shown_[slot]) vr::VROverlay()->HideOverlay(overlays_[slot]);
    shown_[slot] = false;
}

void TouchFeedback::Hover(std::optional<ContactMarker> marker, double gap, bool down, double range) {
    if (!marker) return Hide(0);
    const double near = 1 - std::clamp(gap / 0.095, 0.0, 1.0);
    const double size = std::clamp(range * 0.018, 0.006, 0.024);
    Place(0, *marker, float(size * (down ? 0.65 : 1.15 - 0.3 * near)), float(0.4 + 0.6 * near));
}

void TouchFeedback::Ripple(unsigned slot, std::optional<ContactMarker> marker, int64_t age, double range) {
    if (!marker || age >= kTouchRippleNs) return Hide(slot + 1);
    const double t = std::clamp(double(age) / kTouchRippleNs, 0.0, 1.0);
    const double size = std::clamp(range * 0.095, 0.030, 0.10);
    Place(slot + 1, *marker, float(size * (1 - 0.8 * (1 - t) * (1 - t))), float((1 - t) * (1 - t)));
}

void TouchFeedback::Play(bool enabled) {
    if (audio_ > 0) {
        const auto result = waitpid(audio_, nullptr, WNOHANG);
        if (result > 0 || (result < 0 && errno == ECHILD)) audio_ = 0;
    }
    if (!enabled || audio_ > 0) return;
    std::error_code error;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) return;
    const auto wav = (exe.parent_path() / "touch.wav").string();
    const char *args[] = {"pw-play", wav.c_str(), nullptr};
    if (posix_spawnp(&audio_, args[0], nullptr, nullptr, const_cast<char **>(args), environ) != 0)
        audio_ = 0;
}

void TouchFeedback::Hide() {
    for (unsigned i = 0; i < overlays_.size(); ++i) Hide(i);
    Play(false);
}

void TouchFeedback::Destroy() {
    Hide();
    for (auto &handle : overlays_) {
        if (handle) vr::VROverlay()->DestroyOverlay(handle);
        handle = 0;
    }
}

}  // namespace pointer_pose
