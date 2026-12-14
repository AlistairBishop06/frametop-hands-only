#pragma once

#include "ft_conf.h"

#include <string_view>

namespace framehands {

enum class QuickControl {
    SteamVR, Overlay, Interaction, Tracking, Smoothness, Colour, Model, GazeSource, PauseGames, Dashboard
};

struct QuickOption {
    QuickControl control;
    std::string_view id;
    const char *label;
    const char *description;
};

inline constexpr QuickOption kQuickOptions[] = {
    {QuickControl::SteamVR, "steamvr", "SteamVR menu", "Open or close the SteamVR dashboard."},
    {QuickControl::Overlay, "overlay", "Hand overlay", "Show or hide the hand visuals."},
    {QuickControl::Interaction, "interaction", "Interaction mode", "Choose Aim & Pinch, Direct Touch or Gaze Assisted."},
    {QuickControl::Tracking, "tracking", "Turn off hand tracking", "Use the FrameHands dashboard to turn tracking back on."},
    {QuickControl::Smoothness, "smoothness", "Smoothness", "Adjust hand and pointer smoothing."},
    {QuickControl::Colour, "colour", "Hand colour", "Choose from the overlay colour presets."},
    {QuickControl::Model, "model", "Hand model", "Choose from the installed hand styles."},
    {QuickControl::GazeSource, "gaze-source", "Gaze source", "Switch between eye tracking and headset centre."},
    {QuickControl::PauseGames, "pause-games", "Pause during VR games", "Change automatic pausing during supported games."},
    {QuickControl::Dashboard, "dashboard", "FrameHands dashboard", "Open calibration, updates and advanced settings."},
};

inline constexpr char kQuickMenuKey[] = "HANDS_QUICK_MENU_ITEMS";
inline constexpr char kQuickMenuHandKey[] = "HANDS_QUICK_MENU_HAND";
inline constexpr std::string_view kDefaultQuickItems = "steamvr,overlay,interaction,tracking";

inline int QuickMenuAnchorSide(std::string_view hand) { return hand == "left" ? 0 : 1; }

inline int ReadQuickMenuAnchorSide() {
    return QuickMenuAnchorSide(ft_conf::Setting(kQuickMenuHandKey, "right"));
}

inline unsigned QuickBit(QuickControl control) { return 1u << static_cast<unsigned>(control); }

inline unsigned ParseQuickItems(std::string_view ids) {
    unsigned result = 0;
    while (!ids.empty()) {
        const auto comma = ids.find(',');
        for (const auto &item : kQuickOptions)
            if (item.id == ids.substr(0, comma)) result |= QuickBit(item.control);
        if (comma == ids.npos) break;
        ids.remove_prefix(comma + 1);
    }
    return result;
}

inline unsigned ReadQuickItems() {
    return ParseQuickItems(ft_conf::Setting(kQuickMenuKey, kDefaultQuickItems.data()));
}

inline std::string SerializeQuickItems(unsigned mask) {
    std::string result;
    for (const auto &option : kQuickOptions) {
        if (!(mask & QuickBit(option.control))) continue;
        if (!result.empty()) result += ',';
        result += option.id;
    }
    return result.empty() ? "none" : result;
}

}  // namespace framehands
