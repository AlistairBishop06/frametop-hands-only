#pragma once

#include "quick_menu_input.h"

#include <openvr.h>
#include <memory>

namespace pointer_pose {

inline constexpr char kQuickOverlayKey[] = "framehands.quick-menu";

struct QuickMenuPointer {
    uint32_t hand = 0;
    bool pinching = false;
    std::optional<AimRay> ray;
    std::optional<AimRay> pinchRay;
    std::optional<V> fingertip;
    int64_t captureNs = 0;
    bool touchSound = false;
};

struct QuickMenuFrame {
    std::optional<double> cursorDepth;
    bool toggleSteamVR = false;
};

class QuickMenu {
public:
    QuickMenu();
    ~QuickMenu();
    bool IsOpen() const;
    int AnchorSide() const;
    bool Open(int64_t now);
    void Close();
    void Destroy();
    void RefreshSettings();
    void PollCommand();
    QuickMenuFrame Step(std::optional<V> palm, V viewer, const QuickMenuPointer &pointer, int64_t now);

private:
    struct Panel;
    std::unique_ptr<Panel> panel_;
};

}  // namespace pointer_pose
