#pragma once

#include "../include/fh_head_pose.hpp"
#include "../ume/engine.h"
#include "tracker.h"

#include <array>
#include <filesystem>

class UmeTracker {
public:
    UmeTracker() = default;
    UmeTracker(const UmeTracker &) = delete;
    UmeTracker &operator=(const UmeTracker &) = delete;
    ~UmeTracker();

    bool open(const std::filesystem::path &runtime, const std::filesystem::path &home, const std::string &choice,
              const std::string &preset, int threads, const std::map<std::string, Camera> &cameras,
              std::string &error);
    void reset();
    bool step(const std::map<std::string, Image> &images, uint64_t capture, uint64_t now,
              skel::Skeleton &skeleton, bool fit, std::vector<const Hand *> &active, std::vector<Seen> *flag_views);
    size_t views() const { return views_; }
    const char *name() const { return name_; }
    Stats stats;

private:
    void *library_ = nullptr, *engine_ = nullptr;
    decltype(&fh_ume_close) close_ = nullptr;
    decltype(&fh_ume_reset) reset_ = nullptr;
    decltype(&fh_ume_step_v1) step_ = nullptr;
    std::vector<Camera> cameras_;
    std::vector<UmeImage> images_;
    std::array<Hand, 2> hands_{};
    fh::HeadPoseReader head_;
    size_t views_ = 0;
    int next_id_ = 1 << 29;
    const char *name_ = "";
};
