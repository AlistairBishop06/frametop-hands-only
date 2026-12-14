#pragma once

#include "handcut.h"
#include "third_party/umeframe/powered_one_euro.h"

#include <deque>

namespace handhold {

// VR filter from UmeFrame (20489d97723d3d6640b818a7b818bf8f2045a11b;
// see third_party/umeframe/LICENSE) on the wrist and wrist-relative rotations.
// Rebuild the fingers from their lengths at display time so a turn between
// camera frames can't make a finger shorten or bow.
class UmePlayback {
    using Vec = fht::Vec3;
    using Quat = fht::Quat;
    using RotationFilter = fht::PoweredOneEuroQuat;

    struct Sample {
        handcut::Hand hand;
        Vec wrist, elbow;
        Quat rotation;
        std::array<Vec, 5> knuckles;
        std::array<Quat, 15> segments;
        std::array<float, 15> lengths;
    };

public:
    void Reset() {
        samples_.clear();
        wrist_.reset();
        rotation_.reset();
        for (auto &joint : joints_) joint.reset();
        raw_.fill({});
        jointMotion_.fill({});
        movingUntil_.fill(0);
        gaps_.fill(33'333'333);
        nextGap_ = 0;
        gap_ = 33'333'333;
        age_ = delay_ = 0;
        displayed_ = 0;
    }

    void Push(const handcut::Hand &hand, int64_t arrival, double level, bool snap) {
        if (!samples_.empty() && (snap || hand.id != samples_.back().hand.id ||
            hand.captureNs < samples_.back().hand.captureNs ||
            hand.captureNs - samples_.back().hand.captureNs > 140'000'000))
            Reset();
        if (!samples_.empty() && hand.captureNs == samples_.back().hand.captureNs) return;

        auto preset = fht::meta_hand_filter_preset("vr");
        const float strength = float(std::exp2(1 - 2 * std::clamp(level, 0.0, 1.0)));
        preset.root_pos.min_cutoff_hz *= strength;
        preset.root_rot.min_cutoff_hz *= strength;
        preset.joint_rot.min_cutoff_hz *= strength;
        wrist_.set_params(preset.root_pos);
        rotation_.set_params(preset.root_rot);

        const auto t = hand.captureNs;
        const Vec wrist = Point(hand.p[0]);
        const Vec forward = Point(hand.p[9]) - wrist;
        const Vec across = Point(hand.p[17]) - Point(hand.p[5]);
        const Vec dorsal = fht::cross(across, forward) * (hand.right ? 1.0f : -1.0f);
        const Quat rotation = fht::look_rotation(forward, dorsal);
        const Quat inv = fht::conjugate(rotation);
        Sample sample{};
        sample.hand = hand;
        sample.wrist = wrist_.filter(wrist, t);
        sample.rotation = rotation_.filter(rotation, t);
        sample.elbow = fht::rotate(inv, Point(hand.elbow) - wrist);
        for (int finger = 0; finger < 5; ++finger) {
            const int base = 4 * finger + 1;
            sample.knuckles[finger] = fht::rotate(inv, Point(hand.p[base]) - wrist);
            for (int k = 0; k < 3; ++k) {
                const int j = base + k, segment = 3 * finger + k;
                const Vec offset = fht::rotate(inv, Point(hand.p[j + 1]) - Point(hand.p[j]));
                const float length = fht::length(offset);
                auto params = preset.joint_rot;
                if (length > 1e-6f) {
                    const Quat next = Along(raw_[segment], offset * (1.0f / length));
                    if (!samples_.empty()) {
                        const Vec change = RotationFilter::rotvec(raw_[segment], next);
                        const Vec previous = jointMotion_[segment];
                        const float size = fht::length(change), last = fht::length(previous);
                        const float agreement = fht::dot(previous, change);
                        // A sustained bend moves along the same axis in
                        // successive frames. Alternating noise gets the
                        // original stationary cutoff.
                        if (size >= 0.018f && last >= 0.018f && agreement > 0.7f * size * last)
                            movingUntil_[segment] = t + 72'000'000;
                        else if (size >= 0.018f && last >= 0.018f && agreement < 0)
                            movingUntil_[segment] = 0;
                        jointMotion_[segment] = change;
                    }
                    raw_[segment] = next;
                }
                if (t < movingUntil_[segment])
                    params.min_cutoff_hz = std::max(params.min_cutoff_hz, 5.0f * strength);
                joints_[segment].set_params(params);
                sample.segments[segment] = joints_[segment].filter(raw_[segment], t);
                sample.lengths[segment] = length;
            }
        }

        const double age = double(std::clamp<int64_t>(arrival - t, 0, 95'000'000));
        if (samples_.empty()) {
            age_ = age;
            delay_ = gap_ + age_ + 2'000'000;
        } else {
            const int64_t gap = t - samples_.back().hand.captureNs;
            // Ignore isolated skipped frames while still following a sustained
            // cadence change when the tracking rate setting is lowered.
            gaps_[nextGap_++ % gaps_.size()] = std::clamp<int64_t>(gap, 10'000'000, 85'000'000);
            auto sorted = gaps_;
            std::sort(sorted.begin(), sorted.end());
            gap_ += 0.25 * (sorted[sorted.size() / 2] - gap_);
            age_ += 0.12 * std::clamp(age - age_, -20'000'000.0, 20'000'000.0);
            delay_ += 0.2 * (gap_ + age_ + 2'000'000 - delay_);
        }
        samples_.push_back(sample);
        if (samples_.size() > 5) samples_.pop_front();
    }

    handcut::Hand At(int64_t now) {
        const auto &newest = samples_.back();
        const int64_t first = samples_.front().hand.captureNs;
        const int64_t last = newest.hand.captureNs;
        displayed_ = std::clamp(std::max(displayed_, now - int64_t(delay_)), first, last + 12'000'000);
        const Sample *a = &samples_.front(), *b = a;
        for (const auto &next : samples_) {
            b = &next;
            if (next.hand.captureNs >= displayed_) break;
            if (&next != &newest) a = &next;
        }
        const int64_t gap = b->hand.captureNs - a->hand.captureNs;
        const float t = gap > 0 ? std::clamp(float(displayed_ - a->hand.captureNs) / gap, 0.0f,
                                              gap < 70'000'000 ? 1.35f : 1.0f) : 0;
        handcut::Hand hand = b->hand;
        hand.captureNs = std::min(last, displayed_);
        const Quat rotation = RotationFilter::slerp(a->rotation, b->rotation, t);
        const Vec origin = Mix(a->wrist, b->wrist, t);
        Store(hand.p[0], origin);
        Store(hand.wristForward, fht::rotate(rotation, {0, 0, -1}));
        Store(hand.wristRight, fht::rotate(rotation, {1, 0, 0}));
        Store(hand.elbow, origin + fht::rotate(rotation, Mix(a->elbow, b->elbow, t)));
        for (int finger = 0; finger < 5; ++finger) {
            const int base = 4 * finger + 1;
            Vec joint = Mix(a->knuckles[finger], b->knuckles[finger], t);
            hand.bone[base - 1] = fht::length(joint);
            Store(hand.p[base], origin + fht::rotate(rotation, joint));
            for (int k = 0; k < 3; ++k) {
                const int segment = 3 * finger + k;
                const Quat bone = RotationFilter::slerp(a->segments[segment], b->segments[segment], t);
                const float length = std::max(0.0f, a->lengths[segment] +
                    (b->lengths[segment] - a->lengths[segment]) * std::min(t, 1.0f));
                joint = joint + fht::rotate(bone, {0, 0, -length});
                Store(hand.p[base + k + 1], origin + fht::rotate(rotation, joint));
                hand.bone[base + k] = length;
            }
        }
        Store(hand.contact, Mix(Point(hand.p[4]), Point(hand.p[8]), 0.5f));
        Store(hand.pinchPoint, Mix(Point(hand.p[5]), Point(hand.p[9]), 0.5f));
        hand.pinchD[0] = fht::length(Point(hand.p[4]) - Point(hand.p[8]));
        hand.pinchD[1] = fht::length(Point(hand.p[4]) - Point(hand.p[12]));
        return hand;
    }

private:
    static Vec Point(const float p[3]) { return {p[0], p[1], p[2]}; }
    static void Store(float p[3], Vec v) { p[0] = v.x; p[1] = v.y; p[2] = v.z; }
    static Vec Mix(Vec a, Vec b, float t) { return a + (b - a) * t; }

    static Quat Along(Quat previous, Vec direction) {
        // Transport the previous frame along the bone direction. Building a
        // fresh frame from a fixed up axis flips near a fully curled finger.
        const Vec from = fht::rotate(previous, {0, 0, -1});
        const Vec xyz = fht::cross(from, direction);
        const float w = 1 + fht::dot(from, direction);
        const float n = std::sqrt(w * w + fht::dot(xyz, xyz));
        return n > 1e-4f ? Quat{w / n, xyz.x / n, xyz.y / n, xyz.z / n} * previous :
                            fht::look_rotation(direction, {0, 1, 0});
    }

    std::deque<Sample> samples_;
    fht::PoweredOneEuroVec3 wrist_;
    RotationFilter rotation_;
    std::array<RotationFilter, 15> joints_;
    std::array<Quat, 15> raw_{};
    std::array<Vec, 15> jointMotion_{};
    std::array<int64_t, 15> movingUntil_{};
    std::array<int64_t, 5> gaps_{33'333'333, 33'333'333, 33'333'333, 33'333'333, 33'333'333};
    size_t nextGap_ = 0;
    double gap_ = 33'333'333, age_ = 0, delay_ = 0;
    int64_t displayed_ = 0;
};

} // namespace handhold
