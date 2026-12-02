#pragma once

#include "ft_conf.h"
#include <algorithm>
#include <cmath>

namespace framehands {
inline constexpr char kTrackingRateKey[] = "HANDS_TRACKING_HZ";
inline constexpr int kMinTrackingHz = 15;
inline constexpr int kDefaultTrackingHz = 30;
inline constexpr int kMaxTrackingHz = 60; // Mercury's fast stereo colour path.

inline int TrackingHz(const std::string &value) {
    double hz;
    if (!ft_conf_number(value.c_str(), &hz)) return kDefaultTrackingHz;
    return int(std::lround(std::clamp(hz, double(kMinTrackingHz), double(kMaxTrackingHz))));
}
} // namespace framehands
