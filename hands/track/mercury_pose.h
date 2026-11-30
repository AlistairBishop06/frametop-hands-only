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

inline PalmAxes palm_axes(const V3 (&hand)[21]) {
    return palm_axes(hand[0], hand[5], hand[9], hand[17]);
}

inline V3 in_palm(const PalmAxes &axes, V3 v) {
    return {dot(v, axes.along), dot(v, axes.across), dot(v, axes.normal)};
}

inline V3 from_palm(const PalmAxes &axes, V3 v) {
    return axes.along * v[0] + axes.across * v[1] + axes.normal * v[2];
}

inline double palm_agreement(const PalmAxes &a, const PalmAxes &b) {
    return std::min(dot(a.along, b.along), dot(a.normal, b.normal));
}

inline bool similar_length(V3 fitted, V3 measured, double low, double high) {
    const double length = norm(fitted), sample = norm(measured);
    return length > 0.005 && sample >= low * length && sample <= high * length;
}

// Strong stereo palm measurements can disambiguate a rolled wrist. Check palm
// proportions and verify that the rotated pose agrees better with the observations.
inline bool align_palm(V3 (&hand)[21], const ObservedJoint (&seen)[21]) {
    constexpr int palm[] = {0, 5, 9, 17};
    for (int j : palm)
        if (!seen[j].valid) return false;
    for (int j : {5, 9, 17})
        if (!similar_length(hand[j] - hand[0], seen[j].point - seen[0].point, 0.72, 1.30)) return false;
    if (!similar_length(hand[17] - hand[5], seen[17].point - seen[5].point, 0.72, 1.30)) return false;
    const auto fitted = palm_axes(hand);
    const auto measured = palm_axes(seen[0].point, seen[5].point, seen[9].point, seen[17].point);
    if (norm(fitted.normal) < 0.9 || norm(measured.normal) < 0.9 ||
        palm_agreement(fitted, measured) >= 0.91) return false;
    V3 rotated[21];
    double before = 0, after = 0;
    for (int j = 0; j < 21; ++j) {
        const V3 d = hand[j] - hand[0];
        rotated[j] = hand[0] + from_palm(measured, in_palm(fitted, d));
        if (!seen[j].valid) continue;
        const double weight = j == 5 || j == 9 || j == 13 || j == 17 ? 2 : 1;
        before += weight * std::min(0.065, norm(hand[j] - seen[j].point));
        after += weight * std::min(0.065, norm(rotated[j] - seen[j].point));
    }
    if (after >= 0.78 * before) return false;
    std::copy_n(rotated, 21, hand);
    return true;
}

// Treat each finger separately. A spot on a neighbouring finger can be a
// plausible fingertip in one image, so require agreeing adjacent landmarks.
inline unsigned align_fingers(V3 (&hand)[21], const ObservedJoint (&seen)[21]) {
    unsigned reliable = 0;
    for (int finger = 0; finger < 4; ++finger) {
        const int base = 5 + 4 * finger;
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
        if (!plausible) continue;
        reliable |= 1u << finger;
        if (before > 0.016 && after < 0.75 * before)
            std::copy_n(candidate + 1, 3, hand + base + 1);
    }
    return reliable;
}

// Filter the stereo adjustment in palm coordinates. The native wrist,
// knuckles and deliberate motion can still follow the current camera frame.
class PoseRefinement {
public:
    void apply(V3 (&hand)[21], const ObservedJoint (&seen)[21], int64_t now) {
        if (time_ && (now <= time_ || now - time_ > 140'000'000)) *this = {};
        const double elapsed = time_ ? (now - time_) / 1e9 : 1.0 / 30;
        time_ = now;
        refine_palm(hand, seen, now);
        const auto axes = palm_axes(hand);
        if (norm(axes.normal) < 0.9) return;
        V3 candidate[21];
        std::copy_n(hand, 21, candidate);
        const unsigned evidence = align_fingers(candidate, seen);
        const double blend = 1 - std::exp(-elapsed / 0.027);
        const double fade = std::exp(-elapsed / 0.040);
        for (int i = 0; i < 4; ++i) {
            auto &finger = fingers_[i];
            const int base = 5 + 4 * i;
            const bool reliable = evidence & (1u << i);
            if (reliable) finger.seen = now;
            V3 raw_parent = hand[base];
            for (int j = base + 1; j <= base + 3; ++j) {
                const V3 raw = hand[j] - raw_parent;
                raw_parent = hand[j];
                const V3 direction = in_palm(axes, unit(raw));
                const int segment = j - base - 1;
                auto &adjustment = finger.adjustment[segment];
                if (reliable) {
                    const V3 target = in_palm(axes, unit(candidate[j] - candidate[j - 1])) - direction;
                    adjustment = adjustment + (target - adjustment) * blend;
                } else if (norm(direction - finger.last_direction[segment]) > 0.40) {
                    adjustment = {}; // the native finger has moved since the last measurement
                } else if (now - finger.seen > 65'000'000) {
                    adjustment = adjustment * fade;
                }
                finger.last_direction[segment] = direction;
                const V3 adjusted = direction + adjustment;
                const V3 bone = norm(adjusted) > 0.25 ? from_palm(axes, unit(adjusted)) * norm(raw) : raw;
                hand[j] = hand[j - 1] + bone;
            }
        }
    }

private:
    void refine_palm(V3 (&hand)[21], const ObservedJoint (&seen)[21], int64_t now) {
        const auto native = palm_axes(hand);
        V3 candidate[21];
        std::copy_n(hand, 21, candidate);
        if (align_palm(candidate, seen)) {
            const auto target = palm_axes(candidate);
            votes_ = votes_ && now - last_vote_ <= 85'000'000 && palm_agreement(target, proposed_) > 0.82 ?
                         votes_ + 1 : 1;
            proposed_ = target;
            last_vote_ = now;
            if (votes_ >= 2) {
                reference_ = native;
                corrected_ = {in_palm(native, target.along), in_palm(native, target.across), in_palm(native, target.normal)};
                last_palm_ = now;
                std::copy_n(candidate, 21, hand);
                return;
            }
        } else {
            votes_ = 0;
        }
        // A brief occlusion should not turn a corrected palm back over. Drop
        // the adjustment if the incoming wrist has changed substantially.
        if (last_palm_ && now - last_palm_ <= 95'000'000 && palm_agreement(native, reference_) > 0.83) {
            const PalmAxes target{from_palm(native, corrected_.along), from_palm(native, corrected_.across),
                                  from_palm(native, corrected_.normal)};
            for (int j = 1; j < 21; ++j)
                hand[j] = hand[0] + from_palm(target, in_palm(native, hand[j] - hand[0]));
        }
    }

    struct Finger {
        V3 adjustment[3]{}, last_direction[3]{};
        int64_t seen = 0;
    };
    Finger fingers_[4];
    PalmAxes reference_{}, corrected_{}, proposed_{};
    int64_t time_ = 0, last_vote_ = 0, last_palm_ = 0;
    int votes_ = 0;
};

} // namespace mercury_tracking
