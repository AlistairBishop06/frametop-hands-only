#pragma once

#include "ft_conf.h"

namespace framehands {

enum class InteractionMode { Aim, Touch, Gaze };
enum class GazeSource { Eyes, Head };
enum class AimStyle { MoveHand, PointWithHand };

inline constexpr char kAimStyleKey[] = "HANDS_AIM_STYLE";

inline AimStyle ReadAimStyle() {
    return ft_conf::Setting(kAimStyleKey, "move") == "point" ? AimStyle::PointWithHand : AimStyle::MoveHand;
}

inline GazeSource ReadGazeSource() {
    return ft_conf::Setting("HANDS_GAZE_SOURCE", "eyes") == "head" ? GazeSource::Head : GazeSource::Eyes;
}

inline bool TwoFistMenuEnabled() {
    return ft_conf::Setting("HANDS_TWO_FIST_MENU", "0") == "1";
}

inline bool InteractionEnabled() {
    const auto mode = ft_conf::Setting("HANDS_INTERACTION_MODE", "");
    return mode == "aim" || mode == "touch" || mode == "gaze" ||
           ft_conf::Setting("GESTURE_INPUT", "0") == "1" || ft_conf::Setting("HANDS_TOUCH", "0") == "1";
}

inline InteractionMode ReadInteractionMode() {
    const auto mode = ft_conf::Setting("HANDS_INTERACTION_MODE", "");
    if (mode == "aim") return InteractionMode::Aim;
    if (mode == "touch") return InteractionMode::Touch;
    if (mode == "gaze") return InteractionMode::Gaze;
    return ft_conf::Setting("HANDS_TOUCH", "0") == "1" ? InteractionMode::Touch : InteractionMode::Aim;
}

}  // namespace framehands
