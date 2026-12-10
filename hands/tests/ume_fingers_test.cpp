#include "../track/ume_fingers.h"

#include <cassert>

using mercury_tracking::ObservedJoint;

int main() {
    constexpr int64_t capture = 1'000'000'000;
    const V3 offset{0.004, 0.005, -0.007};
    V3 model[21]{{0, 0, -0.35}};
    for (int f = 0; f < 5; ++f)
        for (int j = 0; j < 4; ++j)
            model[1 + 4 * f + j] = {0.015 * (f - 2), 0.075 + 0.024 * j, -0.35};
    for (int base : {9, 13}) { // one middle or ring finger at a time
        ObservedJoint seen[21];
        for (int j = 0; j < 21; ++j) seen[j] = {model[j] + offset, true};
        constexpr double bend[] = {0.85, 1.67, 2.35};
        for (int j = 0; j < 3; ++j)
            seen[base + j + 1].point = seen[base + j].point +
                V3{0, std::cos(bend[j]) * 0.024, std::sin(bend[j]) * 0.024};

        UmeFingers fingers;
        fingers.observe(model, seen, capture);
        V3 rendered[21];
        std::copy_n(model, 21, rendered);
        fingers.apply(rendered, capture);
        const V3 tip = seen[base + 3].point - offset;
        assert(norm(rendered[base + 3] - tip) < 0.45 * norm(model[base + 3] - tip));
        for (int j = 0; j < 21; ++j)
            if (j <= base || j > base + 3) assert(norm(rendered[j] - model[j]) < 1e-6);
        for (int j = base + 1; j <= base + 3; ++j)
            assert(std::abs(norm(rendered[j] - rendered[j - 1]) - 0.024) < 1e-7);

        // The correction expires when no matching exposure is available.
        std::copy_n(model, 21, rendered);
        fingers.apply(rendered, capture + 160'000'000);
        assert(norm(rendered[base + 3] - model[base + 3]) < 1e-6);

        // A missing joint or an unrelated palm cannot bend the finger.
        seen[base + 1].valid = false;
        fingers = {};
        fingers.observe(model, seen, capture);
        fingers.apply(rendered, capture);
        assert(norm(rendered[base + 3] - model[base + 3]) < 1e-6);
        seen[base + 1].valid = true;
        seen[13].point[0] += 0.028;
        fingers.observe(model, seen, capture);
        fingers.apply(rendered, capture);
        assert(norm(rendered[base + 3] - model[base + 3]) < 1e-6);
    }
}
