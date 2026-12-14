#pragma once

#include "../include/fh_head_pose.hpp"
#include "../ume/engine.h"
#include "tracker.h"
#include "ume_fingers.h"

#include <array>
#include <filesystem>

inline constexpr std::array<const char *, 4> kUmeCameras{"slam_left", "slam_right", "upper_left", "upper_right"};

class UmeTracker {
public:
    UmeTracker(const Nets &nets, Pool &pool) : nets_(nets), pool_(pool) {}
    UmeTracker(const UmeTracker &) = delete;
    UmeTracker &operator=(const UmeTracker &) = delete;
    ~UmeTracker();

    bool open(const std::filesystem::path &runtime, const std::filesystem::path &home, const std::string &choice,
              const std::string &preset, int threads, const std::map<std::string, Camera> &cameras,
              std::string &error);
    void reset();
    bool needs_stereo_acquisition(int64_t capture) const;
    bool step(const std::map<std::string, Image> &images, uint64_t capture, uint64_t now,
              skel::Skeleton &skeleton, bool fit, const std::vector<const Hand *> &acquired,
              std::vector<const Hand *> &active, std::vector<Seen> *flag_views);
    size_t views() const { return views_; }
    const char *name() const { return name_; }
    Stats stats;

private:
    bool needs_seed(int side, int64_t capture) const;
    bool observe_fingers(const V3 (&model)[21], UmeFingers &fingers, int64_t capture);

    const Nets &nets_;
    Pool &pool_;
    void *library_ = nullptr, *engine_ = nullptr;
    decltype(&fh_ume_close) close_ = nullptr;
    decltype(&fh_ume_reset) reset_ = nullptr;
    decltype(&fh_ume_step_v2) step_ = nullptr;
    std::vector<Camera> cameras_;
    std::vector<UmeImage> images_;
    std::array<Hand, 2> hands_{};
    std::array<UmeFingers, 2> fingers_{};
    std::array<int64_t, 2> last_probe_{};
    double probe_ms_ = 6;
    bool refine_fingers_ = false;
    bool stereo_acquisition_ = false;
    fh::HeadPoseReader head_;
    size_t views_ = 0;
    int next_id_ = 1 << 29;
    const char *name_ = "";
};
