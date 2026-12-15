#include "panel_texture.h"
#include "rendernode.h"

#include <drm_fourcc.h>
#include <gbm.h>
#include <unistd.h>

#include <cstring>

void PanelTexture::Free(Buffer &buffer) {
    if (buffer.handle) vr::VRIPCResourceManager()->UnrefResource(buffer.handle);
    if (buffer.bo) gbm_bo_destroy(buffer.bo);
    buffer = {};
}

bool PanelTexture::Allocate(Buffer &buffer, gbm_device *device, uint32_t width, uint32_t height) {
    Free(buffer);
    buffer.bo = gbm_bo_create(device, width, height, GBM_FORMAT_ABGR8888, GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);
    if (!buffer.bo || gbm_bo_get_plane_count(buffer.bo) != 1) return false;
    const int fd = gbm_bo_get_fd_for_plane(buffer.bo, 0);
    if (fd < 0) return false;
    vr::DmabufAttributes_t attr{};
    attr.unWidth = width;
    attr.unHeight = height;
    attr.unDepth = attr.unMipLevels = attr.unArrayLayers = attr.unSampleCount = attr.unPlaneCount = 1;
    attr.unFormat = DRM_FORMAT_ABGR8888;
    attr.ulModifier = DRM_FORMAT_MOD_LINEAR;
    attr.plane[0].nFd = fd;
    attr.plane[0].unOffset = gbm_bo_get_offset(buffer.bo, 0);
    attr.plane[0].unStride = gbm_bo_get_stride_for_plane(buffer.bo, 0);
    const bool imported = vr::VRIPCResourceManager()->ImportDmabuf(vr::VRApplication_Overlay, &attr, &buffer.handle);
    close(fd);
    buffer.width = width;
    buffer.height = height;
    return imported && buffer.handle;
}

bool PanelTexture::Present(vr::VROverlayHandle_t overlay, void *rgba, uint32_t width, uint32_t height) {
    auto *api = vr::VROverlay();
    if (!raw_) {
        if (!device_ && vr::VRIPCResourceManager()) device_ = rendernode::Acquire("FrameHands panel");
        auto &buffer = buffers_[next_];
        if (device_ && ((buffer.handle && buffer.width == width && buffer.height == height) ||
                        Allocate(buffer, device_, width, height))) {
            uint32_t stride = 0;
            void *mapping = nullptr;
            if (auto *bytes = static_cast<uint8_t *>(gbm_bo_map(buffer.bo, 0, 0, width, height,
                                                               GBM_BO_TRANSFER_WRITE, &stride, &mapping))) {
                const size_t row = size_t(width) * 4;
                const auto *pixels = static_cast<const uint8_t *>(rgba);
                for (uint32_t y = 0; y < height; ++y)
                    std::memcpy(bytes + size_t(y) * stride, pixels + size_t(y) * row, row);
                gbm_bo_unmap(buffer.bo, mapping);
                const vr::Texture_t texture{&buffer.handle, vr::TextureType_SharedTextureHandle, vr::ColorSpace_Gamma};
                if (api->SetOverlayTexture(overlay, &texture) == vr::VROverlayError_None) {
                    next_ = (next_ + 1) % buffers_.size();
                    presented_ = true;
                    return true;
                }
            }
        }
        if (presented_) return false;
        Reset();
        raw_ = true;
    }
    return api->SetOverlayRaw(overlay, rgba, width, height, 4) == vr::VROverlayError_None;
}

void PanelTexture::Reset() {
    for (auto &buffer : buffers_) Free(buffer);
    if (device_) rendernode::Release();
    device_ = nullptr;
    next_ = 0;
    raw_ = presented_ = false;
}
