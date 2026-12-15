#pragma once

#include <openvr.h>
#include <array>
#include <cstddef>
#include <cstdint>

struct gbm_device;
struct gbm_bo;

// CPU-painted menus can present an already completed texture instead of asking SteamVR
// to load a new raw image on every click. Keep the two most recent buffers untouched.
class PanelTexture {
public:
    bool Present(vr::VROverlayHandle_t overlay, void *rgba, uint32_t width, uint32_t height);
    void Reset();  // After destroying the overlay and before VR_Shutdown.

private:
    struct Buffer {
        gbm_bo *bo = nullptr;
        vr::SharedTextureHandle_t handle = 0;
        uint32_t width = 0, height = 0;
    };
    static void Free(Buffer &buffer);
    static bool Allocate(Buffer &buffer, gbm_device *device, uint32_t width, uint32_t height);
    std::array<Buffer, 3> buffers_{};
    gbm_device *device_ = nullptr;
    size_t next_ = 0;
    bool raw_ = false, presented_ = false;
};
