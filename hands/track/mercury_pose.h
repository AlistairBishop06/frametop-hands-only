#pragma once

#include "mercury_stability.h"

namespace mercury_tracking {

struct ObservedJoint {
    V3 point{};
    bool valid = false;
};

struct PalmAxes {
    V3 along, across, normal;
};

inline PalmAxes palm_axes(V3 wrist, V3 index, V3 middle, V3 little) {
    const V3 along = unit(middle - wrist);
    const V3 width = little - index;
    const V3 across = unit(width - along * dot(width, along));
    return {along, across, cross(along, across)};
}

inline bool similar_length(V3 fitted, V3 measured, double low, double high) {
    const double length = norm(fitted), sample = norm(measured);
    return length > 0.005 && sample >= low * length && sample <= high * length;
}

// Strong stereo palm measurements can disambiguate a rolled wrist. Check palm
// proportions and verify that the rotated pose agrees better with the observations.
inline void align_palm(V3 (&hand)[21], const ObservedJoint (&seen)[21]) {
    constexpr int palm[] = {0, 5, 9, 17};
    for (int j : palm)
        if (!seen[j].valid) return;
    for (int j : {5, 9, 17})
        if (!similar_length(hand[j] - hand[0], seen[j].point - seen[0].point, 0.72, 1.30)) return;
    if (!similar_length(hand[17] - hand[5], seen[17].point - seen[5].point, 0.72, 1.30)) return;
    const auto fitted = palm_axes(hand[0], hand[5], hand[9], hand[17]);
    const auto measured = palm_axes(seen[0].point, seen[5].point, seen[9].point, seen[17].point);
    if (norm(fitted.normal) < 0.9 || norm(measured.normal) < 0.9 ||
        std::min(dot(fitted.along, measured.along), dot(fitted.normal, measured.normal)) >= 0.91) return;
    V3 rotated[21];
    double before = 0, after = 0;
    for (int j = 0; j < 21; ++j) {
        const V3 d = hand[j] - hand[0];
        rotated[j] = hand[0] + measured.along * dot(fitted.along, d) +
                     measured.across * dot(fitted.across, d) + measured.normal * dot(fitted.normal, d);
        if (!seen[j].valid) continue;
        const double weight = j == 5 || j == 9 || j == 13 || j == 17 ? 2 : 1;
        before += weight * std::min(0.065, norm(hand[j] - seen[j].point));
        after += weight * std::min(0.065, norm(rotated[j] - seen[j].point));
    }
    if (after < 0.78 * before) std::copy_n(rotated, 21, hand);
}

// Treat each finger separately. A spot on a neighbouring finger can be a
// plausible fingertip in one image, so require agreeing adjacent landmarks.
inline void align_fingers(V3 (&hand)[21], const ObservedJoint (&seen)[21]) {
    for (int base : {5, 9, 13, 17}) {
        const int tip = base + 3;
        const auto agrees = [&](int j) {
            return seen[j].valid && seen[j - 1].valid &&
                   similar_length(hand[j] - hand[j - 1], seen[j].point - seen[j - 1].point, 0.55, 1.45);
        };
        const bool first = agrees(base + 2), second = agrees(tip);
        if (!first && !second) continue;
        const bool use[] = {first, true, second};
        V3 candidate[4]{hand[base]}, previous = unit(hand[base] - hand[0]);
        double before = 0, after = 0;
        bool plausible = true;
        for (int i = 1; i <= 3; ++i) {
            const int j = base + i;
            const V3 original = hand[j] - hand[j - 1];
            const V3 toward = use[i - 1] ? seen[j].point - candidate[i - 1] : original;
            const V3 direction = unit(toward * 0.85 + original * 0.15);
            plausible = plausible && norm(direction) > 0.9 && dot(previous, direction) > -0.58;
            previous = direction;
            candidate[i] = candidate[i - 1] + direction * norm(original);
            if (use[i - 1]) {
                before += norm(hand[j] - seen[j].point);
                after += norm(candidate[i] - seen[j].point);
            }
        }
        if (plausible && before > 0.016 && after < 0.75 * before)
            std::copy_n(candidate + 1, 3, hand + base + 1);
    }
}

} // namespace mercury_tracking
