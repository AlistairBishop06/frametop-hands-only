#pragma once

#include "pointer_rotation.h"
#include <array>

namespace pointer_pose {

struct AimRay {
    V origin;
    V direction;
};

inline std::optional<AimRay> HandRay(V knuckle, V shoulder) {
    const V offset = knuckle - shoulder;
    const double distance = Length(offset);
    if (!std::isfinite(distance) || distance < 0.15) return std::nullopt;
    const V direction = offset * (1 / distance);
    return AimRay{knuckle + direction * 0.03, direction};
}

inline bool AimMoved(AimRay from, AimRay to) {
    // A small change in direction matters more than the same motion at
    // the ray's origin when aiming at a panel across the room.
    return Length(to.origin - from.origin) > 0.012 ||
           Length(to.direction - from.direction) > 0.015;
}

class PinchAimHistory {
public:
    void Remember(AimRay ray, uint32_t hand, int64_t captureNs) {
        if (hand != hand_ || captureNs < samples_[latest_].captureNs) {
            *this = {};
            hand_ = hand;
        }
        if (samples_[latest_].captureNs != captureNs)
            latest_ = (latest_ + 1) % samples_.size();
        samples_[latest_] = {ray, captureNs};
    }

    std::optional<AimRay> BeforePinch(uint32_t hand, int64_t beginNs) const {
        if (hand != hand_) return std::nullopt;
        std::optional<AimRay> recent;
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const auto &sample = samples_[(latest_ + samples_.size() - i) % samples_.size()];
            const auto age = beginNs - sample.captureNs;
            if (!sample.captureNs || age <= 0 || age > 145'000'000) continue;
            if (age >= 55'000'000) return sample.ray;
            if (!recent) recent = sample.ray;
        }
        return recent;
    }

private:
    struct Sample { AimRay ray{}; int64_t captureNs = 0; };
    std::array<Sample, 12> samples_{};
    std::size_t latest_ = 0;
    uint32_t hand_ = 0;
};

class PointDragIntent {
public:
    void Begin(AimRay liveAim, std::optional<Quaternion> wrist) {
        start_ = liveAim;
        wrist_ = wrist;
        movedSince_ = 0;
    }

    bool Update(AimRay liveAim, std::optional<Quaternion> wrist, int64_t pressAt, int64_t now) {
        // Learn where the hand settles after closing the pinch. A pose change
        // while the fingers are closing cannot by itself start a drag.
        if (now - pressAt < 65'000'000) {
            start_ = liveAim;
            if (wrist) wrist_ = wrist;
            return false;
        }
        const bool moved = Length(liveAim.origin - start_.origin) > 0.022 ||
                           Length(liveAim.direction - start_.direction) > 0.050 ||
                           (wrist_ && wrist && RotationDistance(*wrist_, *wrist) > 0.12);
        if (!moved) movedSince_ = 0;
        else if (!movedSince_) movedSince_ = now;
        return movedSince_ && now - movedSince_ >= 35'000'000;
    }

private:
    AimRay start_{};
    std::optional<Quaternion> wrist_;
    int64_t movedSince_ = 0;
};

class HandAim {
public:
    void Reset() { *this = {}; }

    std::optional<AimRay> Step(V anchor, V head, V headRight, bool right,
                               uint32_t handId, bool stereo, int64_t captureNs, int64_t nowNs,
                               int smoothness, std::optional<Quaternion> wrist = std::nullopt) {
        if (lastCaptureNs_ && captureNs == lastCaptureNs_ && handId == handId_)
            return Follow(nowNs, smoothness);
        const int64_t gap = captureNs - lastCaptureNs_;
        // Preserve a nearby ray through short re-acquisitions, but never
        // carry one into a different part of the room or a restarted stream.
        const bool newAnchor = !lastCaptureNs_ || gap <= 0 || gap > 220'000'000 ||
                               (handId != handId_ && Length(anchor - lastAnchor_) > 0.16);
        const double dt = std::clamp(gap / 1e9, 0.001, 0.08);
        if (newAnchor) {
            headAnchor_ = head;
            V horizontalRight{headRight.x, 0, headRight.z};
            const double n = Length(horizontalRight);
            horizontalRight = n > 0.1 ? horizontalRight * (1 / n) : V{1, 0, 0};
            const V back{-horizontalRight.z, 0, horizontalRight.x};
            shoulderOffset_ = horizontalRight * (right ? 0.17 : -0.17) + V{0, -0.20, 0} + back * 0.08;
        } else {
            // Small head movements are independent of the pointing hand.
            // Follow larger translations so aiming still works while walking.
            const V headDelta = head - headAnchor_;
            const double distance = Length(headDelta);
            if (distance > 0.16)
                headAnchor_ = headAnchor_ + headDelta * ((1 - 0.16 / distance) * Alpha(3.0, dt));
        }
        auto raw = HandRay(anchor, headAnchor_ + shoulderOffset_);
        if (!raw) {
            Reset();
            return std::nullopt;
        }
        UpdateWrist(wrist, newAnchor || handId != handId_,
                    stereo != stereo_ || gap > 100'000'000, dt);
        if (newAnchor || !ray_) {
            ray_ = raw;
            originVelocity_ = directionVelocity_ = {};
            recoveringUntil_ = 0;
            lastAimNs_ = nowNs;
        } else {
            if (handId != handId_ || stereo != stereo_ || gap > 100'000'000) {
                originVelocity_ = directionVelocity_ = {};
                recoveringUntil_ = nowNs + 70'000'000;
                // A gap is not elapsed time spent approaching the new sample.
                lastAimNs_ = std::max(lastAimNs_, nowNs - 12'000'000);
            } else {
                const double alpha = Alpha(2.0, dt);
                originVelocity_ = originVelocity_ + ((raw->origin - target_.origin) * (1 / dt) -
                                                     originVelocity_) * alpha;
                directionVelocity_ = directionVelocity_ + ((raw->direction - target_.direction) * (1 / dt) -
                                                           directionVelocity_) * alpha;
            }
        }
        target_ = *raw;
        lastAnchor_ = anchor;
        lastCaptureNs_ = captureNs;
        handId_ = handId;
        stereo_ = stereo;
        return Follow(nowNs, smoothness);
    }

private:
    static double Alpha(double hz, double dt) {
        return -std::expm1(-6.283185307179586 * hz * dt);
    }

    void UpdateWrist(std::optional<Quaternion> wrist, bool newHand, bool recovering, double dt) {
        const Quaternion identity{1, 0, 0, 0};
        if (newHand) {
            wristReference_.reset();
            wristTarget_ = wristOffset_ = identity;
            wristVelocity_ = {};
        }
        if (!wrist || recovering) wristVelocity_ = {};
        if (!wrist) return;
        if (!wristReference_) wristReference_ = *wrist;
        const auto target = *wrist * wristReference_->Conjugate();
        auto change = target * wristTarget_.Conjugate();
        if (change.w < 0) change = {-change.w, -change.x, -change.y, -change.z};
        const V axis{change.x, change.y, change.z};
        const double length = Length(axis);
        // Alternating wrist noise cancels in the signed rate. Only a steady
        // turn raises the filter cutoff. Keep the shoulder ray independent.
        if (!recovering) {
            const V speed = length > 1e-8 ? axis * (2 * std::atan2(length, change.w) / (length * dt)) : V{};
            wristVelocity_ = wristVelocity_ + (speed - wristVelocity_) * Alpha(1.8, dt);
        }
        wristTarget_ = target;
    }

    std::optional<AimRay> Follow(int64_t nowNs, int smoothness) {
        // Advance the visible ray between camera frames, but estimate motion
        // only from actual samples. Signed velocities cancel alternating noise.
        const double dt = std::clamp((nowNs - lastAimNs_) / 1e9, 0.0, 0.05);
        lastAimNs_ = nowNs;
        const double level = 1 - std::clamp(smoothness, 0, 100) / 100.0;
        const double baseHz = 1.4 + 5.6 * level * level;
        const auto alpha = [&](V velocity, double gain, double noiseSpeed) {
            const double motion = std::max(0.0, Length(velocity) - noiseSpeed);
            const double hz = nowNs < recoveringUntil_ ? std::min(baseHz, 1.5) :
                              std::min(baseHz + gain * motion, 32.0);
            return Alpha(hz, dt);
        };
        ray_->origin = ray_->origin + (target_.origin - ray_->origin) * alpha(originVelocity_, 32.0, 0.085);
        const V direction = ray_->direction +
            (target_.direction - ray_->direction) * alpha(directionVelocity_, 28.0, 0.16);
        const double n = Length(direction);
        ray_->direction = n > 1e-6 ? direction * (1 / n) : target_.direction;
        if (!wristReference_) return ray_;
        const double wristMotion = std::max(0.0, Length(wristVelocity_) - 0.8);
        const double wristHz = std::min(1.15 + 1.85 * level * level + 3.2 * wristMotion, 13.0);
        wristOffset_ = BlendRotation(wristOffset_, wristTarget_, Alpha(wristHz, dt));
        return AimRay{ray_->origin, Rotate(wristOffset_, ray_->direction)};
    }

    std::optional<AimRay> ray_;
    std::optional<Quaternion> wristReference_;
    Quaternion wristOffset_{1, 0, 0, 0}, wristTarget_{1, 0, 0, 0};
    AimRay target_{};
    V headAnchor_{}, shoulderOffset_{}, lastAnchor_{};
    V originVelocity_{}, directionVelocity_{}, wristVelocity_{};
    int64_t lastCaptureNs_ = 0, lastAimNs_ = 0, recoveringUntil_ = 0;
    uint32_t handId_ = 0;
    bool stereo_ = false;
};

}  // namespace pointer_pose
