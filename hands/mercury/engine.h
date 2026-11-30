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

struct MercuryPose {
    int views; // bit 0: left camera contributed, bit 1: right camera contributed
    double joints[21][3]; // head-relative metres, in FrameHands joint order
    double error[21];   // stereo fit's distance to the observed rays in metres
};

extern "C" {
void *fh_mercury_create(const MercuryCamera *cameras, const char *models);
void fh_mercury_destroy(void *tracker);
bool fh_mercury_process(void *tracker, const MercuryFrame *frames, int64_t capture_ns, MercuryPose *poses);
}
