#pragma once

#include "handcut.h"
#include "../pointer/helper/pointer_rotation.h"

namespace handhold {

class HandStabilizer {
public:
    void Reset() { capture_ = 0; }

    handcut::Hand Apply(const handcut::Hand &hand, double level) {
        const auto orientation = pointer_pose::WristRotation(Point(hand.p[9]) - Point(hand.p[0]),
                                                             Point(hand.p[17]) - Point(hand.p[5]));
        if (!orientation || hand.captureNs <= 0) {
            Reset();
            return hand;
        }
        const auto current = *orientation;
        const double dt = (hand.captureNs - capture_) / 1e9;
        const bool fresh = !capture_ || hand.id != id_ || dt > 0.15 || dt <= 0;
        const bool change_view = stereo_ != hand.stereo;
        const double rest = (3.5 - 2.6 * level) * (hand.stereo ? 1.0 : 0.75);
        double palm[3];
        hand.Palm(palm);
        const V center{palm[0], palm[1], palm[2]};
        handcut::Hand out = hand;
        origin_.Update(center, dt, rest, 0.09, 18.0, fresh, change_view);
        if (fresh) {
            rotation_ = current;
            omega_ = {};
        } else {
            const auto delta = current * last_rotation_.Conjugate();
            const V step = V{delta.x, delta.y, delta.z} * (delta.w < 0 ? -2 : 2);
            omega_ = change_view ? V{} : LowPass(omega_, step * (1 / dt), dt / (dt + 0.085));
            rotation_ = pointer_pose::BlendRotation(rotation_, current,
                Gain(rest, Length(omega_), 0.75, 2.8, dt));
        }
        last_rotation_ = current;
        const auto local = current.Conjugate();
        for (int j = 0; j < 21; ++j) {
            const bool palm_joint = j == 0 || j % 4 == 1;
            const V anchor = palm_joint ? center : Point(hand.p[j - 1]);
            const V offset = Rotate(local, Point(hand.p[j]) - anchor);
            V filtered;
            if (palm_joint) {
                V &joint = palm_[j / 4 + (j != 0)];
                joint = fresh ? offset : LowPass(joint, offset, dt / (dt + 0.12));
                filtered = joint;
            } else {
                const int chain = (j - 1) / 4;
                auto &bone = bones_[j - 2 - chain];
                bone.Update(offset, dt, rest * 1.15, 0.065, 52.0, fresh, change_view);
                const int b = j - 1;
                const double length = Length(offset);
                lengths_[b] = fresh ? length : lengths_[b] + (length - lengths_[b]) * dt / (dt + 0.12);
                const double magnitude = Length(bone.value);
                filtered = magnitude > 1e-6 ? bone.value * (lengths_[b] / magnitude) : offset;
                out.bone[b] = float(lengths_[b]);
            }
            const V base = palm_joint ? origin_.value : Point(out.p[j - 1]);
            Store(out.p[j], base + Rotate(rotation_, filtered));
            if (j && palm_joint) out.bone[j - 1] = float(Length(Point(out.p[j]) - Point(out.p[0])));
        }
        Store(out.elbow, Point(out.p[0]) + Rotate(rotation_, Rotate(local, Point(hand.elbow) - Point(hand.p[0]))));
        Store(out.contact, (Point(out.p[4]) + Point(out.p[8])) * 0.5);
        Store(out.pinchPoint, (Point(out.p[5]) + Point(out.p[9])) * 0.5);
        out.pinchD[0] = float(Length(Point(out.p[4]) - Point(out.p[8])));
        out.pinchD[1] = float(Length(Point(out.p[4]) - Point(out.p[12])));
        capture_ = hand.captureNs;
        id_ = hand.id;
        stereo_ = hand.stereo;
        return out;
    }

private:
    using V = pointer_pose::V;
    using Quaternion = pointer_pose::Quaternion;

    static V Point(const float p[3]) { return {p[0], p[1], p[2]}; }
    static void Store(float out[3], V v) { out[0] = float(v.x), out[1] = float(v.y), out[2] = float(v.z); }
    static V LowPass(V from, V to, double amount) { return from + (to - from) * amount; }
    static double Gain(double rest, double speed, double noise, double boost, double dt) {
        // The signed velocity estimate cancels alternating camera noise, so
        // it raises the cutoff for motion over several samples, not for buzz.
        const double hz = std::min(20.0, rest + boost * std::max(0.0, speed - noise));
        const double k = 2 * M_PI * hz * dt;
        return k / (1 + k);
    }

    struct VectorFilter {
        V value{}, last{}, velocity{};

        void Update(V sample, double dt, double rest, double noise, double boost, bool fresh, bool change_view) {
            if (fresh) {
                value = sample;
                velocity = {};
            } else {
                velocity = change_view ? V{} : LowPass(velocity, (sample - last) * (1 / dt), dt / (dt + 0.085));
                value = LowPass(value, sample, Gain(rest, Length(velocity), noise, boost, dt));
            }
            last = sample;
        }
    };

    int64_t capture_ = 0;
    uint32_t id_ = 0;
    bool stereo_ = false;
    Quaternion rotation_{}, last_rotation_{};
    V omega_{}, palm_[6]{};
    VectorFilter origin_, bones_[15];
    double lengths_[20]{};
};

}  // namespace handhold
