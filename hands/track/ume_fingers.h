#pragma once

#include "mercury_pose.h"

// Corrections from two simultaneous camera views. Keep them relative to the
// model's palm so a short interval between checks can still follow the wrist
// and the model's measured finger movement.
class UmeFingers {
    using Joint = mercury_tracking::ObservedJoint;

public:
    void observe(const V3 (&model)[21], const Joint (&seen)[21], int64_t capture) {
        if (!seen[0].valid) return;
        constexpr int anchors[] = {0, 5, 9, 13, 17};
        V3 offset{};
        int count = 0;
        for (int j : anchors) {
            if (!seen[j].valid) continue;
            offset = offset + (seen[j].point - model[j]);
            ++count;
        }
        if (count < 4) return;
        offset = offset * (1.0 / count);
        if (norm(offset) > 0.023) return;
        for (int j : anchors)
            if (seen[j].valid && norm(seen[j].point - model[j] - offset) > 0.013) return;
        const auto palm = mercury_tracking::palm_axes(model);
        if (norm(palm.normal) < 0.9) return;

        Joint points[21]{};
        for (int j = 5; j < 21; ++j)
            points[j] = {seen[j].point - offset, seen[j].valid};
        for (int base = 5; base < 21; base += 4) {
            // The knuckle and first joint need to be the same finger. A
            // correctly sized tip on its neighbour is otherwise ambiguous.
            const auto matches = [&](int j) {
                return points[j - 1].valid && points[j].valid &&
                    mercury_tracking::similar_length(model[j] - model[j - 1],
                                                      points[j].point - points[j - 1].point, 0.63, 1.37);
            };
            if (!matches(base + 1) || !matches(base + 2))
                points[base + 1].valid = points[base + 2].valid = points[base + 3].valid = false;
        }
        V3 corrected[21];
        std::copy_n(model, 21, corrected);
        mercury_tracking::align_fingers(corrected, points);
        for (int i = 0; i < 4; ++i) {
            const int base = 5 + 4 * i;
            if (!points[base + 1].valid || !points[base + 2].valid) continue;
            auto &finger = fingers_[i];
            finger.capture = capture;
            for (int j = 0; j < 3; ++j) {
                const int k = base + j;
                const V3 native = unit(model[k + 1] - model[k]);
                const V3 measured = unit(corrected[k + 1] - corrected[k]);
                finger.reference[j] = mercury_tracking::in_palm(palm, native);
                finger.delta[j] = mercury_tracking::in_palm(palm, measured - native);
            }
        }
    }

    void apply(V3 (&model)[21], int64_t capture) const {
        const auto palm = mercury_tracking::palm_axes(model);
        if (norm(palm.normal) < 0.9) return;
        for (int i = 0; i < 4; ++i) {
            const auto &finger = fingers_[i];
            const int64_t age = capture - finger.capture;
            if (!finger.capture || age < 0 || age >= 150'000'000) continue;
            const double freshness = std::min(1.0, (150'000'000 - age) / 65'000'000.0);
            const int base = 5 + 4 * i;
            V3 parent = model[base];
            for (int j = 0; j < 3; ++j) {
                const V3 child = model[base + j + 1];
                const V3 bone = child - parent;
                parent = child;
                const double length = norm(bone);
                if (length < 1e-6) continue;
                const V3 native = mercury_tracking::in_palm(palm, bone * (1.0 / length));
                const double stable = std::clamp(1 - norm(native - finger.reference[j]) / 0.40, 0.0, 1.0);
                const V3 direction = unit(native + finger.delta[j] * (freshness * stable));
                model[base + j + 1] = model[base + j] + mercury_tracking::from_palm(palm, direction) * length;
            }
        }
    }

private:
    struct Finger {
        int64_t capture = 0;
        V3 reference[3]{}, delta[3]{};
    };
    Finger fingers_[4]{};
};
