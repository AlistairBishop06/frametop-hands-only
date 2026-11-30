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
inline void align_fingers(V3 (&hand)[21], const ObservedJoint (&seen)[21]) {
    for (int base = 1; base < 21; base += 4) {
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
        // Fade in the correction as the improvement grows. A tiny change in
        // reprojection error must not flip between two different finger shapes.
        const double weight = std::clamp((0.85 * before - after) / 0.018, 0.0, 1.0);
        if (weight == 0) continue;
        V3 original_parent = hand[base];
        for (int i = 1; i <= 3; ++i) {
            const V3 original = hand[base + i] - original_parent;
            const V3 corrected = candidate[i] - candidate[i - 1];
            original_parent = hand[base + i];
            hand[base + i] = hand[base + i - 1] + unit(original + (corrected - original) * weight) * norm(original);
        }
    }
}

// Track bone directions in palm coordinates so an optical ambiguity can be
// held for one frame without holding back movement of the wrist or knuckles.
class PoseRefinement {
public:
    void stabilize_palm(V3 (&hand)[21], const ObservedJoint (&seen)[21], int64_t now) {
        if (time_ && (now <= time_ || now - time_ > kTrackGapNs)) *this = {};
        time_ = now;
        refine_palm(hand, seen, now);
    }

    void stabilize_fingers(V3 (&hand)[21], const ObservedJoint (&seen)[21], int64_t now, bool restarted = false) {
        if (restarted) std::fill(std::begin(fingers_), std::end(fingers_), Finger{});
        const auto axes = palm_axes(hand);
        if (norm(axes.normal) < 0.9) return;
        V3 candidate[21];
        std::copy_n(hand, 21, candidate);
        align_fingers(candidate, seen);
        for (int i = 0; i < 5; ++i) {
            const int base = 1 + 4 * i;
            std::array<V3, 3> directions;
            double lengths[3];
            for (int j = 0; j < 3; ++j) {
                lengths[j] = norm(hand[base + j + 1] - hand[base + j]);
                directions[j] = in_palm(axes, unit(candidate[base + j + 1] - candidate[base + j]));
            }
            const auto &accepted = fingers_[i].update(directions, now);
            for (int j = 0; j < 3; ++j)
                hand[base + j + 1] = hand[base + j] + from_palm(axes, accepted[j]) * lengths[j];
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
        using Directions = std::array<V3, 3>;
        Directions accepted{}, proposed{};
        bool initialized = false;
        int64_t pending_ns = 0;

        static double change(const Directions &a, const Directions &b) {
            return std::max({norm(a[0] - b[0]), norm(a[1] - b[1]), norm(a[2] - b[2])});
        }

        bool continues(const Directions &next) const {
            bool progressing = false;
            for (int j = 0; j < 3; ++j) {
                const V3 earlier = proposed[j] - accepted[j], later = next[j] - accepted[j];
                if (norm(earlier) < 0.40 || norm(later) < 0.40) continue;
                if (dot(unit(earlier), unit(later)) < 0.75) return false;
                progressing = true;
            }
            return progressing;
        }

        const Directions &update(const Directions &next, int64_t now) {
            if (std::any_of(next.begin(), next.end(), [](V3 v) { return norm(v) < 0.9; })) return next;
            const double move = change(accepted, next);
            if (!initialized) {
                initialized = true;
                accepted = next;
            } else if (move > 0.45) {
                // Two different fits to the same image can alternate between
                // a straight and a bent finger. Wait for a consistent change.
                if (!pending_ns || now - pending_ns > 110'000'000 ||
                    (change(proposed, next) > 0.55 && !continues(next))) {
                    proposed = next;
                    pending_ns = now;
                    return accepted;
                }
                accepted = next;
            } else {
                // Stronger damping for small changes in a still finger.
                const double blend = 0.25 + 1.15 * move;
                for (int j = 0; j < 3; ++j)
                    accepted[j] = unit(accepted[j] + (next[j] - accepted[j]) * blend);
            }
            pending_ns = 0;
            return accepted;
        }
    };
    Finger fingers_[5];
    PalmAxes reference_{}, corrected_{}, proposed_{};
    int64_t time_ = 0, last_vote_ = 0, last_palm_ = 0;
    int votes_ = 0;
};

} // namespace mercury_tracking
