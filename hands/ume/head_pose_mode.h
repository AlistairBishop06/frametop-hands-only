#pragma once

#include <algorithm>
#include <cstdint>

// UmeFrame clears its tracks when switching between room and headset space.
// Filter short gaps before reporting a change of reference frame to it.
class UmeHeadPoseMode {
public:
    using Row = float[4];

    const Row *update(int64_t capture, const Row *pose) {
        if (last_ && (capture < last_ || capture - last_ > 150'000'000)) *this = {};
        if (pose) {
            if (!first_) first_ = capture;
            last_ = capture;
            for (int i = 0; i < 3; ++i) std::copy_n(pose[i], 4, latest_[i]);
            if (capture - first_ >= 50'000'000) room_ = true;
        } else {
            first_ = 0;
        }
        return room_ ? latest_ : nullptr;
    }

private:
    int64_t first_ = 0, last_ = 0;
    bool room_ = false;
    Row latest_[3]{};
};
