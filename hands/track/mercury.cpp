#include "mercury.h"

#include <algorithm>
#include <chrono>
#include <dlfcn.h>

Mercury::~Mercury() {
    for (const auto &[pair, engine] : engines_) destroy_(engine);
    if (library_) dlclose(library_);
}

bool Mercury::open(const std::filesystem::path &library, const std::filesystem::path &models, std::string &error) {
    models_ = models;
    for (const auto &[file, bytes] : {
            std::pair{"grayscale_detection_160x160.onnx", uintmax_t{7299956}},
            std::pair{"grayscale_keypoint_jan18.onnx", uintmax_t{3966382}}}) {
        std::error_code ec;
        if (std::filesystem::file_size(models / file, ec) != bytes || ec) {
            error = "Mercury weights missing or incomplete. Rerun the FrameHands installer to fetch them.";
            return false;
        }
    }
    library_ = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library_) {
        error = dlerror();
        return false;
    }
    create_ = reinterpret_cast<decltype(create_)>(dlsym(library_, "fh_mercury_create"));
    destroy_ = reinterpret_cast<decltype(destroy_)>(dlsym(library_, "fh_mercury_destroy"));
    process_ = reinterpret_cast<decltype(process_)>(dlsym(library_, "fh_mercury_track_v4"));
    if (create_ && destroy_ && process_) return true;
    error = "Mercury library is missing a required entry point";
    return false;
}

bool Mercury::add_pair(const Pair &pair, const std::map<std::string, Camera> &cameras) {
    if (engines_.count(pair)) return true;
    MercuryCamera stereo[2]{};
    for (int i = 0; i < 2; ++i) {
        const auto it = cameras.find(pair[i]);
        if (it == cameras.end()) return false;
        const auto &c = it->second;
        if (c.width <= 0 || c.height <= 0 || !(c.fx > 0 && c.fy > 0)) return false;
        auto &out = stereo[i];
        out = {c.width, c.height, c.fx, c.fy, c.cx, c.cy, {}, {}, {}};
        std::copy_n(c.k, 4, out.distortion);
        std::copy_n(c.origin.begin(), 3, out.origin);
        for (int row = 0; row < 3; ++row) std::copy_n(c.R[row], 3, out.rotation[row]);
    }
    const auto &left = stereo[0];
    const auto &right = stereo[1];
    if (left.width != right.width || left.height != right.height ||
        !(std::hypot(left.origin[0] - right.origin[0], left.origin[1] - right.origin[1],
                     left.origin[2] - right.origin[2]) > 0.001))
        return false;
    auto *engine = create_(stereo, models_.c_str());
    if (!engine) return false;
    engines_.emplace(pair, engine);
    return true;
}

void Mercury::remove_pair(const Pair &pair) {
    const auto it = engines_.find(pair);
    if (it == engines_.end()) return;
    if (std::find(last_pose_pairs_.begin(), last_pose_pairs_.end(), &it->first) != last_pose_pairs_.end()) reset();
    destroy_(it->second);
    engines_.erase(it);
}

void Mercury::reset_stream() {
    reset();
    for (const auto &[pair, engine] : engines_) destroy_(engine);
    engines_.clear();
    interval_ = 0.10;
}

std::vector<const Hand *> Mercury::step(const Pair &pair, const std::map<std::string, Image> &images,
                                        int64_t time, skel::Skeleton &skeleton, bool fit,
                                        const std::map<std::string, Camera> &cameras, std::vector<Seen> *flag_views,
                                        const std::vector<const Hand *> &acquired, const std::vector<Seen> &observations) {
    const auto start = std::chrono::steady_clock::now();
    ++stats.sets;
    views_ = hand_count_ = 0;
    // A stationary hand can start a tap between two 15 Hz samples. Keep
    // interaction at camera cadence while a hand is present or briefly lost.
    interval_ = last_pose_ns_ && time - last_pose_ns_ <= mercury_tracking::kTrackGapNs ?
                    mercury_tracking::kActiveInterval : 0.10;
    const auto engine = engines_.find(pair);
    if (engine == engines_.end()) return {};
    const auto left = images.find(pair[0]), right = images.find(pair[1]);
    if (left == images.end() || right == images.end()) return {};
    const auto &a = left->second, &b = right->second;
    const MercuryFrame frames[]{{a.data, a.width, a.height, a.stride}, {b.data, b.width, b.height, b.stride}};
    MercurySeed seeds[2][2]{};
    double confidence[2][2]{};
    for (const Seen &view : observations) {
        const int camera = view.cam == pair[0] ? 0 : view.cam == pair[1] ? 1 : -1;
        if (camera < 0) continue;
        const auto hand = std::find_if(acquired.begin(), acquired.end(), [&](const Hand *h) { return h->id == view.hand; });
        if (hand == acquired.end()) continue;
        const int side = (*hand)->right();
        if (view.lm.presence <= confidence[camera][side]) continue;
        double lo[2] = {view.lm.pts[0][0], view.lm.pts[0][1]};
        double hi[2] = {lo[0], lo[1]};
        for (const auto &point : view.lm.pts) {
            for (int axis = 0; axis < 2; ++axis) {
                lo[axis] = std::min(lo[axis], point[axis]);
                hi[axis] = std::max(hi[axis], point[axis]);
            }
        }
        const double x = (lo[0] + hi[0]) * 0.5, y = (lo[1] + hi[1]) * 0.5;
        const double size = std::max(hi[0] - lo[0], hi[1] - lo[1]);
        const auto &frame = frames[camera];
        if (x >= 0 && x < frame.width && y >= 0 && y < frame.height &&
            size > 0 && size <= std::max(frame.width, frame.height)) {
            seeds[camera][side] = {float(x), float(y), float(size)};
            confidence[camera][side] = view.lm.presence;
        }
    }
    float palm_sizes[2]{};
    for (int i = 0; i < 2; ++i) {
        const int side = i ? 1 : -1;
        const auto &calibrated = skeleton.calibration(side);
        if (calibrated.settled() >= 1)
            palm_sizes[i] = float(calibrated.shape(skel::Skeleton::canonical(1.0)).len[8]);
    }
    MercuryPose poses[2]{};
    if (!process_(engine->second, frames, time, seeds, palm_sizes, poses)) return {};
    std::vector<const Hand *> active;
    active.reserve(2);
    for (int i = 0; i < 2; ++i) {
        Hand &hand = hands_[i];
        const auto &pose = poses[i];
        const int64_t gap = time - hand.seen_ns;
        if (!pose.views) {
            if (pose.warming) interval_ = mercury_tracking::kActiveInterval;
            continue;
        }
        const bool new_hand = !hand.id || gap > mercury_tracking::kTrackGapNs;
        V3 points[21], eye{};
        const int nviews = pose.views == 3 ? 2 : 1;
        for (int cam = 0; cam < 2; ++cam)
            if (pose.views & (1 << cam)) eye = eye + cameras.at(pair[cam]).origin * (1.0 / nviews);
        for (int j = 0; j < 21; ++j) std::copy_n(pose.joints[j], 3, points[j].begin());
        const Hand &other = hands_[1 - i];
        const V3 candidate = mercury_tracking::palm_center(points);
        // A single occluded view can re-detect the other hand under the wrong
        // side. Give its established track time to recover before using that label.
        if (nviews == 1 && !poses[1 - i].views && other.id && time - other.seen_ns <= 100'000'000 &&
            norm(candidate - other.last_palm) < 0.045 &&
            (new_hand || norm(candidate - hand.last_palm) > 0.085)) {
            ++stats.lost;
            continue;
        }
        std::array<double, 21> sorted;
        std::copy_n(pose.error, 21, sorted.begin());
        std::nth_element(sorted.begin(), sorted.begin() + 10, sorted.end());
        const double residual = sorted[10];
        // The published history is in head space. Keep it across camera pairs,
        // and recognize a handoff even if one hand takes longer to reappear.
        const bool changed_pair = last_pose_pairs_[i] && last_pose_pairs_[i] != &engine->first;
        mercury_tracking::ObservedJoint seen[21];
        for (int j = 0; j < 21; ++j) {
            if (!(pose.observed_mask & (1u << j))) continue;
            std::copy_n(pose.observed[j], 3, seen[j].point.begin());
            seen[j].valid = true;
        }
        // Keep one pose history per hand across camera pairs. A rejected
        // palm can vote on its replacement but must never update the fingers.
        auto &refined = refinement_[i];
        refined.stabilize_palm(points, seen, time);
        const V3 wrist = points[0];
        if (!continuity_[i].accept(points, eye, unsigned(pose.views), residual, changed_pair, time)) {
            ++stats.lost;
            interval_ = mercury_tracking::kActiveInterval;
            continue;
        }
        // Depth limiting translates the whole hand. Keep its stereo evidence
        // in the same frame before refining relative finger positions.
        const V3 offset = points[0] - wrist;
        for (auto &joint : seen)
            if (joint.valid) joint.point = joint.point + offset;
        refined.stabilize_fingers(points, seen, time, new_hand || continuity_[i].restarted());
        last_pose_pairs_[i] = &engine->first;
        if (new_hand || continuity_[i].restarted()) {
            hand = {};
            hand.id = next_id_++;
        }
        hand.side = i;
        hand.right_score = i;
        hand.has_pts = true;
        hand.mercury = true;
        std::copy_n(pose.stereo_pinch, 2, hand.stereo_pinch);
        std::copy_n(pose.model_pinch, 2, hand.model_pinch);
        std::copy_n(pose.model_curl, 4, hand.model_curl);
        hand.supported_pinch = pose.supported_pinch;
        hand.nviews = nviews;
        views_ += hand.nviews;
        hand.eye = eye;
        const V3 palm = mercury_tracking::palm_center(points);
        const V3 delta = palm - hand.last_palm;
        if (hand.frames && gap > 0) {
            const double hz = 1e9 / gap;
            hand.speed = 0.5 * (hand.speed + std::min(norm(delta) * hz, 5.0));
        }
        for (int j = 0; j < 21; ++j) {
            hand.pts[j] = points[j];
            hand.smooth[j] = hand.pts[j]; // Continuity and finger refinement already ran.
        }
        for (int cam = 0; cam < 2; ++cam) {
            if (!(pose.views & (1 << cam))) continue;
            const Camera &camera = cameras.at(pair[cam]);
            if (!flag_views) continue;
            Seen view;
            view.cam = pair[cam];
            view.hand = hand.id;
            view.lm.right = i;
            view.lm.presence = 1; // A contributing view. The points are the final pose reprojected into the image.
            const auto &image = cam == 0 ? a : b;
            const V2 scale{double(image.width) / camera.width, double(image.height) / camera.height};
            for (int j = 0; j < 21; ++j) {
                const V2 uv = camera.project(hand.pts[j], nullptr);
                view.lm.pts[j] = {uv[0] * scale[0], uv[1] * scale[1]};
            }
            view.roi = roi_from_points(view.lm.pts);
            flag_views->push_back(std::move(view));
        }
        std::copy_n(pose.error, 21, hand.res_pt);
        hand.residual = residual;
        hand.last_palm = palm;
        hand.seen_ns = time;
        ++hand.frames;
        if (fit)
            skeleton.observe(hand.fit, hand.pts, i ? 1 : -1, hand.residual, time);
        active.push_back(&hand);
        last_pose_ns_ = time;
        interval_ = mercury_tracking::kActiveInterval;
    }
    hand_count_ = active.size();
    stats.step_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return active;
}
