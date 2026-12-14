#pragma once

#include "touch_contact.h"
#include "touch_feedback.h"
#include <memory>
#include <string>
#include <vector>

namespace pointer_pose {

struct TouchFinger {
    uint32_t hand = 0;
    int64_t sample = 0;
    V tip{};
    bool pointing = false;
};

class DirectTouch {
public:
    DirectTouch();
    ~DirectTouch();
    bool HasPress() const;
    bool TakePointer(int side, int64_t claimAt, int64_t claimedAt, int64_t now);
    void RememberPinchAim(int side, AimRay ray, int64_t now);
    bool Update(const std::array<TouchFinger, 2> &fingers, const vr::HmdMatrix34_t &head,
                const std::vector<std::string> &keys, const std::vector<std::string> &discovered,
                const std::vector<vr::VROverlayHandle_t> &observed,
                int64_t now, bool debug);
    void Dispatch(int fd, int64_t now, bool sound);
    void Reset(int fd);
    void Destroy(int fd);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace pointer_pose
