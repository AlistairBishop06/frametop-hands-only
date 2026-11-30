#pragma once

#include "../mercury/engine.h"
#include "mercury_pose.h"
#include "tracker.h"

#include <array>
#include <filesystem>

class Mercury {
public:
    using Pair = std::array<std::string, 2>;

    Mercury() = default;
    Mercury(const Mercury &) = delete;
    Mercury &operator=(const Mercury &) = delete;
    ~Mercury();

    bool open(const std::filesystem::path &library, const std::filesystem::path &models, std::string &error);
    bool add_pair(const Pair &pair, const std::map<std::string, Camera> &cameras);
    void remove_pair(const Pair &pair);
    void reset() { hands_ = {}; continuity_ = {}; refinement_ = {}; last_pose_pairs_ = {}; hand_count_ = 0; last_pose_ns_ = 0; }
    void reset_stream();
    std::vector<const Hand *> step(const Pair &pair, const std::map<std::string, Image> &images,
                                  int64_t time, skel::Skeleton &skeleton, bool fit,
                                  const std::map<std::string, Camera> &cameras, std::vector<Seen> *flag_views,
                                  const std::vector<const Hand *> &acquired, const std::vector<Seen> &observations);
    double interval() const { return interval_; }
    size_t views() const { return views_; }
    size_t hand_count() const { return hand_count_; }
    Stats stats;

private:
    void *library_ = nullptr;
    decltype(&fh_mercury_create) create_ = nullptr;
    decltype(&fh_mercury_destroy) destroy_ = nullptr;
    decltype(&fh_mercury_track_v4) process_ = nullptr;
    std::filesystem::path models_;
    std::map<Pair, void *> engines_;
    std::array<Hand, 2> hands_{};
    std::array<mercury_tracking::PoseContinuity, 2> continuity_{};
    std::array<mercury_tracking::PoseRefinement, 2> refinement_{};
    std::array<const Pair *, 2> last_pose_pairs_{};
    int next_id_ = 1 << 30;
    size_t views_ = 0;
    size_t hand_count_ = 0;
    int64_t last_pose_ns_ = 0;
    double interval_ = 0.10;
};
