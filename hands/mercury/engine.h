#pragma once

#include <stdint.h>

// Private ABI between fh-hands and the separately linked Monado library.
struct MercuryCamera {
    int width, height;
    double fx, fy, cx, cy, distortion[4];
    double rotation[3][3], origin[3]; // OpenCV camera coordinates to the Frame head frame
};

struct MercuryFrame {
    const uint8_t *data;
    int width, height, stride;
};

struct MercurySeed {
    float x, y, size; // A detected hand's centre and width, in input image pixels. Zero size means absent.
};

struct MercuryPose {
    int views; // bit 0: left camera contributed, bit 1: right camera contributed
    bool warming; // a detected hand awaiting the next frame of confirmation
    double joints[21][3]; // head-relative metres, in FrameHands joint order
    double error[21];   // stereo fit's distance to the observed rays in metres
    double observed[21][3]; // triangulated camera landmarks in the same space
    uint32_t observed_mask;
    double stereo_pinch[2]; // observed thumb-index and thumb-middle gaps, or -1
    double model_pinch[2]; // gaps from the unfiltered solver pose
    double model_curl[4]; // tip to wrist, relative to knuckle to wrist
    unsigned supported_pinch; // measured tips backed by adjacent stereo joints
};

extern "C" {
void *fh_mercury_create(const MercuryCamera *cameras, const char *models);
void fh_mercury_destroy(void *tracker);
// Seeds are optional and indexed by view, then hand side. Mercury still estimates all of the joints.
bool fh_mercury_track_v4(void *tracker, const MercuryFrame *frames, int64_t capture_ns,
                        const MercurySeed (*seeds)[2], const float *palm_sizes, MercuryPose *poses);
}
