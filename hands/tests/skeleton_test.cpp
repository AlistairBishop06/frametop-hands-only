// Unit tests for the skeleton fit (track/skeleton.h) on made-up hands: poses within the
// joint limits are posed with the forward kinematics, noise is added, and the fit has to give
// them back. No models, no recordings. make check (in the dev container) builds and runs it.
#include "../track/guided_calibration.h"

#include <chrono>
#include <cstdio>
#include <random>
#include <sstream>

using namespace skel;

namespace {

int failures = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), ++failures;   \
    } while (0)

double lo_hi(std::mt19937 &rng, double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); }

// A random but plausible pose: angles well inside the limits, the palm somewhere in front.
void random_pose(std::mt19937 &rng, Rot &R, V3 &t, double q[kParams]) {
    R = exp_rot({lo_hi(rng, -1.5, 1.5), lo_hi(rng, -1.5, 1.5), lo_hi(rng, -1.5, 1.5)});
    t = {lo_hi(rng, -0.25, 0.25), lo_hi(rng, -0.4, 0.0), lo_hi(rng, -0.6, -0.25)};
    const double D = M_PI / 180;
    q[0] = lo_hi(rng, -30, 30) * D, q[1] = lo_hi(rng, -30, 30) * D, q[2] = lo_hi(rng, -15, 15) * D;
    q[3] = lo_hi(rng, -10, 10) * D, q[4] = lo_hi(rng, 0, 60) * D, q[5] = lo_hi(rng, 0, 70) * D;
    for (int f = 0; f < 4; ++f) {
        double *a = q + 6 + 5 * f;
        a[0] = lo_hi(rng, -15, 15) * D, a[1] = lo_hi(rng, -10, 80) * D, a[2] = lo_hi(rng, -8, 8) * D;
        a[3] = lo_hi(rng, 0, 90) * D, a[4] = lo_hi(rng, 0, 60) * D;
    }
}

V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

}  // namespace

int main() {
    std::mt19937 rng(7);
    std::normal_distribution<double> noise(0, 1);
    const Shape s = Skeleton::canonical(1.2);

    // rotations
    for (int i = 0; i < 100; ++i) {
        const V3 w{lo_hi(rng, -2, 2), lo_hi(rng, -2, 2), lo_hi(rng, -2, 2)};
        if (norm(w) > 3.1) continue;
        const V3 back = log_rot(exp_rot(w));
        CHECK(norm(back - w) < 1e-9);
        double q[4];
        to_quat(exp_rot(w), q);
        const double a = 2 * std::atan2(std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]), std::fabs(q[3]));
        CHECK(std::fabs(a - norm(w)) < 1e-9);
    }

    // the frames: right-handed, -Z along the bone, +Y the back of the hand
    {
        Rot R;
        V3 t{0, 0, -0.4}, pts[21];
        Rot fr[21];
        double q[kParams] = {};
        for (int side : {1, -1}) {
            Skeleton::pose(s, side, R, t, q, pts, fr);
            for (int i = 0; i < 21; ++i) {
                CHECK(norm(cross(fr[i].col(1), fr[i].col(2)) - fr[i].col(0)) < 1e-9);
                if (i % 4 != 0 && i < 20 && i != 0) {
                    const int child = i + 1;
                    CHECK(dot(unit(pts[child] - pts[i]), fr[i].col(2) * -1) > 0.999);
                }
            }
            // palm down, fingers forward (-z): the back of the hand is +y; the index knuckle is
            // on the thumb's side: -x on a right hand, +x on a left one
            CHECK(fr[0].col(1)[1] > 0.99);
            CHECK(side * pts[5][0] < 0);
            // flexing a finger moves its tip toward the palm (-y)
            double qb[kParams] = {};
            qb[6 + 3] = 1.0;   // the index PIP
            V3 bent[21];
            Skeleton::pose(s, side, R, t, qb, bent, fr);
            CHECK(bent[8][1] < pts[8][1] - 0.01);
            // abduction moves the index toward the thumb
            double qa[kParams] = {};
            qa[6] = 0.3;
            Skeleton::pose(s, side, R, t, qa, bent, fr);
            CHECK(side * (bent[8][0] - pts[8][0]) < -0.005);
        }
    }

    // fits: noise-free poses come back exactly; noisy ones close to the truth
    double sl[21], sd[21];
    for (int i = 0; i < 21; ++i) sl[i] = 0.002, sd[i] = 0.007;
    for (const double sigma : {0.0, 0.002}) {
        double worst_rms = 0, sum_err = 0, sum_raw = 0, us = 0;
        int n = 0;
        for (int trial = 0; trial < 300; ++trial) {
            const int side = trial % 2 ? 1 : -1;
            Rot R0, R;
            V3 t0, t;
            double q0[kParams] = {}, q[kParams];
            random_pose(rng, R0, t0, q0);
            V3 truth[21], meas[21], fit[21];
            Rot fr[21];
            Skeleton::pose(s, side, R0, t0, q0, truth, fr);
            // noise as stereo has it: 3.5 times as much along the line of sight
            for (int i = 0; i < 21; ++i) {
                const V3 d = unit(truth[i]), e = V3{noise(rng), noise(rng), noise(rng)} * sigma;
                meas[i] = truth[i] + e + d * (2.5 * dot(e, d));
            }
            double rms = 0;
            const auto a = std::chrono::steady_clock::now();
            const double cost = Skeleton::solve(s, side, meas, sl, sd, {0, 0, 0}, nullptr, 4, R, t, q, &rms);
            us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count();
            CHECK(cost >= 0);
            Skeleton::pose(s, side, R, t, q, fit, fr);
            double err = 0, raw = 0;
            for (int i = 0; i < 21; ++i) err += norm(fit[i] - truth[i]) / 21, raw += norm(meas[i] - truth[i]) / 21;
            worst_rms = std::max(worst_rms, rms);
            sum_err += err, sum_raw += raw, ++n;
        }
        std::printf("noise %.1f mm (x3.5 in depth): fit rms worst %.2f mm; mean error to the truth: fitted %.2f mm, measured %.2f mm; "
                    "%.1f us a fit\n", sigma * 1000, worst_rms * 1000, sum_err / n * 1000, sum_raw / n * 1000, us / n);
        if (sigma == 0) CHECK(worst_rms < 0.002);
        else CHECK(sum_err < sum_raw);   // the bone lengths take noise out
    }

    // calibration: from noisy samples of one hand, the lengths settle on it
    {
        Skeleton sk;
        const Shape truth = Skeleton::canonical(1.3);
        Fit f;
        int64_t ns = 1'000'000'000;
        for (int k = 0; k < 120; ++k, ns += 66'000'000) {
            Rot R0;
            V3 t0, pts[21];
            Rot fr[21];
            double q0[kParams] = {};
            random_pose(rng, R0, t0, q0);
            for (int a = 6; a < kAngles; ++a) q0[a] *= 0.3;   // fairly open, so calibration takes it
            Skeleton::pose(truth, 1, R0, t0, q0, pts, fr);
            for (V3 &p : pts) p = p + V3{noise(rng), noise(rng), noise(rng)} * 0.0015;
            sk.update(f, pts, true, 0.95, 2, 0.0015, nullptr, {0, 0, 0}, 1.0, ns);
            CHECK(f.valid);
        }
        const Shape got = sk.shape(1, 1.0);
        double worst = 0;
        for (int b = 0; b < 20; ++b) worst = std::max(worst, std::fabs(got.len[b] - truth.len[b]));
        std::printf("calibration: settled %.2f, worst bone off %.2f mm\n", sk.calibration(1).settled(), worst * 1000);
        CHECK(sk.calibration(1).settled() >= 1);
        CHECK(worst < 0.002);
        // the left hand borrows the right's lengths until it has its own
        const Shape left = sk.shape(-1, 1.0);
        CHECK(std::fabs(left.len[5] - got.len[5]) < 1e-9);
    }

    // Guided calibration uses open, stereo observations of the selected hand.
    {
        Skeleton sk;
        GuidedCapture guided;
        auto &sample = guided.samples;
        sk.capture_calibration(1, &guided);
        const Shape truth = Skeleton::canonical(1.18);
        const Rot rotation = exp_rot({0.3, 0.2, 0.1});
        const V3 wrist{0.12, -0.2, -0.38};
        double q[kParams]{};
        V3 pts[21];
        Rot frames[21];
        Fit right, left;
        int64_t ns = 1'000'000'000;

        Skeleton::pose(truth, -1, rotation, wrist, q, pts, frames);
        sk.update(left, pts, false, 0.05, 2, 0.001, nullptr, {}, 1, ns += 33'000'000);
        CHECK(sample.progress() == 0);
        Skeleton::pose(truth, 1, rotation, wrist, q, pts, frames);
        // A fitted Mercury pose still drives the renderer but does not supply
        // evidence for hand shape measurements, even with a small residual.
        sk.observe(right, pts, 1, 0.001, ns += 33'000'000);
        CHECK(right.valid && right.native && sample.progress() == 0 && sk.calibration(1).progress() == 0);
        for (int j = 0; j < 21; ++j) CHECK(norm(right.pts[j] - pts[j]) == 0);
        CHECK(dot(right.frames[0].col(2), unit(pts[0] - pts[9])) > 0.999);
        sk.update(right, pts, true, 0.95, 1, -1, nullptr, {}, 1, ns += 33'000'000);
        CHECK(sample.progress() == 0);

        q[9] = 75 * M_PI / 180;
        Skeleton::pose(truth, 1, rotation, wrist, q, pts, frames);
        for (int i = 0; i < Calibration::kSettle; ++i)
            sk.update(right, pts, true, 0.95, 2, 0.001, nullptr, {}, 1, ns += 33'000'000);
        CHECK(guided.turning() && sample.progress() >= 0.32 && sample.progress() < 0.36);
        const Rot angled = rotation * exp_rot({0, 0.6, 0});
        Skeleton::pose(truth, 1, angled, wrist, q, pts, frames);
        for (int i = 0; i < Calibration::kSettle; ++i)
            sk.update(right, pts, true, 0.95, 2, 0.001, nullptr, {}, 1, ns += 33'000'000);
        CHECK(sample.samples(0) >= Calibration::kSettle);
        CHECK(sample.samples(18) == 0 && sample.settled() == 0);
        CHECK(sample.progress() > 0.5 && sample.progress() < 1);

        q[9] = 0;
        // After the tilted view is established, a finger visible best in the
        // original view can finish its measurements there.
        Skeleton::pose(truth, 1, rotation, wrist, q, pts, frames);
        for (int i = 0; i < Calibration::kSettle; ++i)
            sk.update(right, pts, true, 0.95, 2, 0.001, nullptr, {}, 1, ns += 33'000'000);
        CHECK(sample.settled() == 1 && sample.progress() == 1);
        sk.capture_calibration(0, nullptr);
        std::stringstream profile;
        sample.save(profile);
        Calibration loaded;
        CHECK(loaded.load(profile));
        Skeleton fresh;
        fresh.use_calibration({}, loaded);
        CHECK(fresh.calibration(1).settled() == 1);
        const Shape saved = fresh.shape(1, 1.0);
        for (int b = 0; b < 20; ++b) CHECK(std::abs(saved.len[b] - truth.len[b]) < 0.00001);
        Skeleton::pose(Skeleton::canonical(1.12), 1, rotation, wrist, q, pts, frames);
        fresh.update(right, pts, true, 0.95, 2, 0.001, nullptr, {}, 1, ns += 33'000'000);
        CHECK(fresh.shape(1, 1.0).len[8] == saved.len[8]); // a stored fit stays fixed
        std::istringstream invalid("0 0 0\n");
        CHECK(!loaded.load(invalid) && loaded.settled() == 1);
        fresh.use_calibration({}, {});
        CHECK(fresh.calibration(1).settled() == 0);
    }

    // Exercise the dashboard request and status protocol through both hands.
    {
        char directory[] = "/tmp/framehands-calibration.XXXXXX";
        if (!mkdtemp(directory)) return 1;
        const std::filesystem::path runtime(directory);
        const auto request = runtime / "hand-calibration-request";
        const auto status = runtime / "hand-calibration-status";
        const auto profile = runtime / "profile";
        const uint64_t token = 1'000'000'000;
        uint64_t now = token;
        const auto check_status = [&](const char *state, int first, int last) {
            std::ifstream in(status);
            uint64_t received = 0;
            int percent = -1;
            std::string phase;
            in >> received >> phase >> percent;
            CHECK(received == token && phase == state && percent >= first && percent <= last);
        };
        Skeleton sk;
        hand_calibration::Session session(sk, runtime, profile);
        CHECK(!hand_calibration::InputPaused(request, status, now));
        CHECK(hand_calibration::Write(request, std::to_string(token) + " capture 1\n"));
        CHECK(!hand_calibration::InputPaused(request, status, now));
        CHECK(hand_calibration::Write(request, std::to_string(token) + " capture " + std::to_string(getpid()) + "\n"));
        CHECK(hand_calibration::Write(status, std::to_string(token - 1) + " saved 0\n"));
        CHECK(hand_calibration::InputPaused(request, status, now));
        CHECK(std::filesystem::remove(request));
        CHECK(!hand_calibration::InputPaused(request, status, now));
        CHECK(hand_calibration::Write(request, std::to_string(token) + " capture " + std::to_string(getpid()) + "\n"));
        session.Poll(now);
        check_status("left_prepare", 3, 3);
        CHECK(!sk.capturing_calibration());
        session.Poll(now += hand_calibration::kPrepareNs);
        check_status("left_open", 0, 0);
        for (int side : {-1, 1}) {
            const bool right = side > 0;
            const Shape truth = Skeleton::canonical(right ? 1.15 : 0.95);
            double q[kParams]{};
            V3 points[21];
            Rot frames[21];
            Fit fit;
            for (double angle : {0.0, 0.55}) {
                Skeleton::pose(truth, side, exp_rot({0, angle, 0}), {0, -0.2, -0.4}, q, points, frames);
                for (int i = 0; i < Calibration::kSettle; ++i) {
                    now += 33'000'000;
                    sk.update(fit, points, right, right ? 0.95 : 0.05, 2, 0.001, nullptr, {}, 1, int64_t(now));
                    session.Poll(now);
                }
                if (angle == 0) check_status(right ? "right_turn" : "left_turn", 30, 35);
            }
            if (!right) {
                check_status("switch", 100, 100);
                CHECK(hand_calibration::InputPaused(request, status, now));
                CHECK(!sk.capturing_calibration() && !std::filesystem::exists(profile));
                session.Poll(now += 10'000'000'000);
                check_status("switch", 100, 100);
                CHECK(hand_calibration::Write(request, std::to_string(token) + " right\n"));
                session.Poll(now);
                check_status("right_prepare", 3, 3);
                session.Poll(now += hand_calibration::kPrepareNs - 1);
                check_status("right_prepare", 1, 1);
                CHECK(!sk.capturing_calibration());
                session.Poll(++now);
                check_status("right_open", 0, 0);
            }
        }
        check_status("saved", 0, 0);
        CHECK(!hand_calibration::InputPaused(request, status, now));
        CHECK(!hand_calibration::InputPaused(request, status, token + hand_calibration::kTimeoutNs));
        Skeleton restored;
        hand_calibration::Session restart(restored, runtime, profile);
        CHECK(restored.calibration(-1).settled() == 1 && restored.calibration(1).settled() == 1);
        CHECK(restored.shape(-1, 1).len[5] < restored.shape(1, 1).len[5]);
        for (const auto &path : {request, status, profile, runtime}) std::filesystem::remove(path);
    }

    // a left hand stuck fitted as a right one (the mirror won while its fingers were straight)
    // goes back to the model's side once its fingers curl a little: the mirror follows them only
    // by bending its own backward, and at 20 degrees it fits well enough to stay (2026-10-19,
    // before the guard: right in every frame, knuckles at -28 degrees)
    {
        Skeleton sk;
        const double D = M_PI / 180;
        const Shape truth = Skeleton::canonical(1.0);
        Rot R0 = exp_rot({0.3, 0.2, 0.1}), fr[21];
        const V3 t0{-0.12, -0.2, -0.38};
        double q0[kParams] = {};
        for (int c = 0; c < 4; ++c) q0[6 + 5 * c + 1] = 20 * D, q0[6 + 5 * c + 3] = 20 * D, q0[6 + 5 * c + 4] = 10 * D;
        V3 pts[21];
        Skeleton::pose(truth, -1, R0, t0, q0, pts, fr);
        Fit f;
        f.valid = true, f.side = 1, f.flipped = true, f.ns = 1'000'000'000;
        int64_t ns = f.ns;
        int asRight = 0;
        for (int i = 0; i < 10; ++i) {
            ns += 33'000'000;
            sk.update(f, pts, false, 0.1, 2, 0.0015, nullptr, {0, 0, 0}, 1.0, ns);
            asRight += f.side == 1;
        }
        double mcp = 0;
        for (int c = 0; c < 4; ++c) mcp += f.qf[6 + 5 * c + 1] / 4;
        std::printf("flipped left hand, curled: %d of 10 frames as right, mean knuckle bend %.0f deg\n", asRight, mcp / D);
        CHECK(asRight == 0 && f.valid && !f.flipped);
        CHECK(mcp > 15 * D);
    }

    // the elbow: behind and below a hand held in front, 2.8 palms away
    {
        const V3 wrist{0.15, -0.25, -0.35}, knuckle{0.15, -0.22, -0.43};
        const V3 e = Skeleton::elbow(wrist, knuckle, 1, 0.23, {0, 1, 0});
        std::printf("elbow for a right hand in front: %+.3f %+.3f %+.3f\n", e[0], e[1], e[2]);
        CHECK(std::fabs(norm(e - wrist) - 0.23) < 1e-6);
        CHECK(e[1] < wrist[1] && e[2] > wrist[2]);
    }

    std::printf(failures ? "%d FAILED\n" : "skeleton tests passed\n", failures);
    return failures ? 1 : 0;
}
