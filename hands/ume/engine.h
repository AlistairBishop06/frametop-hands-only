#pragma once

#include <cstddef>
#include <cstdint>

struct UmeCamera {
    const char *name;
    int width, height;
    double fx, fy, cx, cy, k[4];
    double camera_to_head[3][4];
};

struct UmeImage {
    const uint8_t *data;
    int width, height, stride;
};

struct UmeHand {
    bool tracked;
    float joints[21][3];
};

extern "C" {
void *fh_ume_open_v1(const UmeCamera *cameras, size_t count, const char *models, const char *detector,
                    const char *model, const char *preset, int threads, char *error, size_t error_size);
void fh_ume_close(void *engine);
void fh_ume_reset(void *engine);
bool fh_ume_step_v1(void *engine, const UmeImage *images, int64_t capture_ns,
                    const float (*head)[4], UmeHand *hands);
bool fh_ume_step_v2(void *engine, const UmeImage *images, int64_t capture_ns,
                    const float (*head)[4], const UmeHand *stereo_seeds, UmeHand *hands);
// view_counts optionally receives one count per hand. Zero means no camera-backed pose.
bool fh_ume_step_v3(void *engine, const UmeImage *images, int64_t capture_ns,
                    const float (*head)[4], const UmeHand *stereo_seeds, UmeHand *hands, int *view_counts);
}
