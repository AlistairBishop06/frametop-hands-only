#include "engine.h"
#include "../track/mercury_stability.h"

#include "hg_sync.hpp"
#include "math/m_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

namespace {

struct Engine {
    MercuryCamera cameras[2];
    t_hand_tracking_sync *sync = nullptr;
    ~Engine() { t_ht_sync_destroy(&sync); }
};

void head_ray(const MercuryCamera &camera, xrt_vec3 ray, double out[3]) {
    for (int row = 0; row < 3; ++row)
        out[row] = camera.rotation[row][0] * ray.x -
                   camera.rotation[row][1] * ray.y - camera.rotation[row][2] * ray.z;
}

// Mercury uses the standard OpenXR joints. FrameHands omits the palm and
// the four long fingers' metacarpals.
constexpr int joints[] = {
    XRT_HAND_JOINT_WRIST,
    XRT_HAND_JOINT_THUMB_METACARPAL, XRT_HAND_JOINT_THUMB_PROXIMAL, XRT_HAND_JOINT_THUMB_DISTAL, XRT_HAND_JOINT_THUMB_TIP,
    XRT_HAND_JOINT_INDEX_PROXIMAL, XRT_HAND_JOINT_INDEX_INTERMEDIATE, XRT_HAND_JOINT_INDEX_DISTAL, XRT_HAND_JOINT_INDEX_TIP,
    XRT_HAND_JOINT_MIDDLE_PROXIMAL, XRT_HAND_JOINT_MIDDLE_INTERMEDIATE, XRT_HAND_JOINT_MIDDLE_DISTAL, XRT_HAND_JOINT_MIDDLE_TIP,
    XRT_HAND_JOINT_RING_PROXIMAL, XRT_HAND_JOINT_RING_INTERMEDIATE, XRT_HAND_JOINT_RING_DISTAL, XRT_HAND_JOINT_RING_TIP,
    XRT_HAND_JOINT_LITTLE_PROXIMAL, XRT_HAND_JOINT_LITTLE_INTERMEDIATE, XRT_HAND_JOINT_LITTLE_DISTAL, XRT_HAND_JOINT_LITTLE_TIP,
};
static_assert(std::size(joints) == 21);

V3 observed_ray(const MercuryCamera &camera, const xrt::tracking::hand::mercury::one_frame_one_view &view,
                int joint) {
    const auto xy = view.keypoints_in_scaled_stereographic[joint].pos_2d;
    const float x = xy.x * view.stereographic_radius, y = xy.y * view.stereographic_radius;
    const float r2 = x * x + y * y;
    xrt_vec3 ray{2 * x / (1 + r2), 2 * y / (1 + r2), (r2 - 1) / (1 + r2)};
    math_quat_rotate_vec3(&view.look_dir, &ray, &ray);
    V3 head;
    head_ray(camera, ray, head.data());
    return unit(head);
}

} // namespace

extern "C" void *fh_mercury_create(const MercuryCamera *cameras, const char *models) {
    if (std::strlen(models) >= 1024) return nullptr; // Monado's model folder buffer
    auto engine = std::make_unique<Engine>();
    std::copy_n(cameras, 2, engine->cameras);
    t_hand_tracking_create_info info{};
    t_stereo_camera_calibration *calibration = nullptr;
    t_stereo_camera_calibration_alloc(&calibration, T_DISTORTION_FISHEYE_KB4);
    for (int i = 0; i < 2; ++i) {
        const MercuryCamera &c = cameras[i];
        auto &view = calibration->view[i];
        view.image_size_pixels = {c.width, c.height};
        view.intrinsics[0][0] = c.fx;
        view.intrinsics[1][1] = c.fy;
        view.intrinsics[0][2] = c.cx;
        view.intrinsics[1][2] = c.cy;
        view.intrinsics[2][2] = 1;
        std::copy_n(c.distortion, 4, view.distortion_parameters_as_array);
        // Rotate the detector input in quarter turns to align it with head-up.
        // The original images and OpenCV calibration stay in sensor coordinates.
        const double angle = std::atan2(c.rotation[1][0], -c.rotation[1][1]);
        const int quarter = int(std::lround(angle / (M_PI / 2)));
        info.cams_info.views[i].camera_orientation = t_camera_orientation(((quarter + 4) % 4) * 90);
    }
    const auto &left = cameras[0];
    const auto &right = cameras[1];
    // OpenCV convention: p_right = R_right^T R_left p_left + R_right^T (o_left - o_right).
    for (int row = 0; row < 3; ++row) {
        for (int k = 0; k < 3; ++k) {
            calibration->camera_translation[row] += right.rotation[k][row] * (left.origin[k] - right.origin[k]);
            for (int col = 0; col < 3; ++col)
                calibration->camera_rotation[row][col] += right.rotation[k][row] * left.rotation[k][col];
        }
    }
    cv::setNumThreads(1); // Mercury already parallelizes inference across hands and cameras.
    engine->sync = t_hand_tracking_sync_mercury_create(calibration, info, models);
    t_stereo_camera_calibration_reference(&calibration, nullptr);
    if (engine->sync) {
        auto &settings = xrt::tracking::hand::mercury::HandTracking::fromC(engine->sync).tuneable_values;
        settings.num_frames_before_display = 2;
    }
    return engine->sync ? engine.release() : nullptr;
}

extern "C" void fh_mercury_destroy(void *tracker) {
    delete static_cast<Engine *>(tracker);
}

extern "C" bool fh_mercury_track_v2(void *tracker, const MercuryFrame *frames, int64_t capture_ns,
                                    const MercurySeed (*seeds)[2], const float *palm_sizes, MercuryPose *poses) {
    auto &engine = *static_cast<Engine *>(tracker);
    xrt_frame input[2]{};
    if (frames[0].width != frames[1].width || frames[0].height != frames[1].height) return false;
    for (int i = 0; i < 2; ++i) {
        const auto &frame = frames[i];
        const auto &camera = engine.cameras[i];
        if (!frame.data || frame.width <= 0 || frame.height <= 0 || frame.stride < frame.width ||
            int64_t(frame.width) * camera.height != int64_t(frame.height) * camera.width)
            return false;
        input[i].width = frame.width;
        input[i].height = frame.height;
        input[i].stride = frame.stride;
        input[i].format = XRT_FORMAT_L8;
        input[i].timestamp = capture_ns;
        // The upstream synchronous call borrows these grayscale buffers for the duration of process().
        input[i].data = const_cast<uint8_t *>(frame.data);
    }
    using namespace xrt::tracking::hand::mercury;
    auto &internal = HandTracking::fromC(engine.sync);
    for (int side = 0; side < 2; ++side) internal.external_hand_sizes[side] = palm_sizes ? palm_sizes[side] : 0;
    for (int view = 0; view < 2; ++view) {
        for (int side = 0; side < 2; ++side) {
            const MercurySeed seed = seeds ? seeds[view][side] : MercurySeed{};
            auto &region = internal.external_regions[view][side];
            region = {ROIProvenance::HAND_DETECTION, {seed.x, seed.y}, seed.size, seed.size > 0, false};
        }
    }
    xrt_hand_joint_set result[2]{};
    int64_t timestamp = 0;
    t_ht_sync_process(engine.sync, &input[0], &input[1], &result[0], &result[1], &timestamp);
    if (timestamp != capture_ns) return false;

    for (int hand = 0; hand < 2; ++hand) {
        auto &pose = poses[hand];
        pose = {};
        pose.stereo_pinch[0] = pose.stereo_pinch[1] = -1;
        pose.warming = internal.last_frame_hand_detected[hand] && !result[hand].is_active;
        if (!result[hand].is_active) continue;
        const auto &observations = internal.keypoint_outputs[hand].views;
        pose.views = int(observations[0].active) | (int(observations[1].active) << 1);
        if (pose.views && pose.views != 3 && internal.hand_tracked_for_num_frames[hand] < 3) {
            pose.views = 0;
            pose.warming = true;
            continue;
        }
        for (int j = 0; j < 21; ++j) {
            const auto &joint = result[hand].values.hand_joint_set_default[joints[j]].relation.pose.position;
            auto &point = pose.joints[j];
            head_ray(engine.cameras[0], joint, point);
            for (int k = 0; k < 3; ++k) point[k] += engine.cameras[0].origin[k];
            if (!std::all_of(std::begin(point), std::end(point), [](double x) { return std::isfinite(x); })) {
                pose.views = 0;
                break;
            }
            pose.error[j] = -1;
            if (pose.views == 3) {
                double error2 = 0;
                for (int view = 0; view < 2; ++view) {
                    const auto &camera = engine.cameras[view];
                    const V3 offset{point[0] - camera.origin[0], point[1] - camera.origin[1], point[2] - camera.origin[2]};
                    const V3 miss = mercury_tracking::cross(offset, observed_ray(camera, observations[view], j));
                    error2 += dot(miss, miss);
                }
                pose.error[j] = std::sqrt(error2 * 0.5);
            }
            if (!std::isfinite(pose.error[j])) {
                pose.views = 0;
                break;
            }
        }
        if (pose.views != 3) continue;
        V3 origins[2], tips[3];
        bool valid[3]{};
        for (int view = 0; view < 2; ++view) std::copy_n(engine.cameras[view].origin, 3, origins[view].begin());
        for (int i = 0; i < 3; ++i) {
            const int joint = mercury_tracking::kTips[i];
            if (observations[0].keypoints_in_scaled_stereographic[joint].confidence_xy < 0.25f ||
                observations[1].keypoints_in_scaled_stereographic[joint].confidence_xy < 0.25f)
                continue;
            V3 fitted;
            std::copy_n(pose.joints[joint], 3, fitted.begin());
            valid[i] = mercury_tracking::stereo_tip(origins[0], origins[1],
                observed_ray(engine.cameras[0], observations[0], joint),
                observed_ray(engine.cameras[1], observations[1], joint), fitted, tips[i]);
        }
        for (int i = 0; i < 2; ++i)
            if (valid[0] && valid[i + 1]) pose.stereo_pinch[i] = norm(tips[0] - tips[i + 1]);
    }
    return true;
}
