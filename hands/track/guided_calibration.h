#pragma once

#include "../../config/hand_calibration.h"
#include "skeleton.h"

#include <fstream>
#include <iomanip>
#include <sstream>

namespace hand_calibration {

class Session {
public:
    explicit Session(skel::Skeleton &skeleton, const std::filesystem::path &runtime = Runtime(),
                     const std::filesystem::path &profile = Profile())
        : skeleton_(skeleton), request_(runtime / "hand-calibration-request"),
          status_(runtime / "hand-calibration-status"), profile_(profile) {
        std::ifstream in(profile_);
        std::string version, extra;
        skel::Calibration left, right;
        if (in >> version && version == "FRAMEHANDS_SHAPE_1" &&
            left.load(in) && right.load(in) && !(in >> extra))
            skeleton_.use_calibration(left, right);
    }

    void Poll(uint64_t now) {
        std::ifstream in(request_);
        uint64_t token = 0;
        std::string command;
        if (!(in >> token >> command) || token > now || now - token >= kTimeoutNs) {
            Stop();
            return;
        }

        if (token != token_) {
            Stop();
            token_ = token;
            result_ = "error";
            if (command == "capture") {
                samples_[0] = {};
                samples_[1] = {};
                phase_ = Phase::PrepareLeft;
                deadline_ = now + kPrepareNs;
            } else if (command == "reset") {
                std::error_code error;
                std::filesystem::remove(profile_, error);
                if (!profile_.empty() && !error) {
                    skeleton_.use_calibration({}, {});
                    result_ = "reset";
                }
            }
        } else if (phase_ == Phase::Switch && command == "right" && now < deadline_) {
            phase_ = Phase::PrepareRight;
            deadline_ = now + kPrepareNs;
        }

        const bool preparing = phase_ == Phase::PrepareLeft || phase_ == Phase::PrepareRight;
        if (phase_ != Phase::Idle && now >= deadline_) {
            if (preparing) {
                const bool right = phase_ == Phase::PrepareRight;
                phase_ = right ? Phase::Right : Phase::Left;
                skeleton_.capture_calibration(right ? 1 : -1, &samples_[right]);
                deadline_ = now + kCaptureTimeoutNs;
            } else {
                Stop();
                result_ = "timeout";
            }
        }
        if (phase_ == Phase::Left && samples_[0].samples.settled() >= 1.0) {
            Stop();
            phase_ = Phase::Switch;
            deadline_ = now + kSwitchTimeoutNs;
        } else if (phase_ == Phase::Right && samples_[1].samples.settled() >= 1.0) {
            Stop();
            Save();
        }

        const auto message = std::to_string(token_) + " " + Status(now) + "\n";
        if (message != reported_ && Write(status_, message)) reported_ = message;
    }

private:
    enum class Phase { Idle, PrepareLeft, Left, Switch, PrepareRight, Right };

    std::string Status(uint64_t now) const {
        switch (phase_) {
        case Phase::Idle: return result_ + " 0";
        case Phase::Switch: return "switch 100";
        case Phase::PrepareLeft:
        case Phase::PrepareRight:
            return std::string(phase_ == Phase::PrepareLeft ? "left_prepare " : "right_prepare ") +
                   std::to_string((deadline_ - now + 999'999'999) / 1'000'000'000);
        case Phase::Left:
        case Phase::Right: {
            const auto &capture = samples_[phase_ == Phase::Right];
            return std::string(phase_ == Phase::Left ? "left_" : "right_") +
                   (capture.turning() ? "turn " : "open ") +
                   std::to_string(int(capture.samples.progress() * 20) * 5);
        }
        }
        return "error 0";
    }

    void Save() {
        std::ostringstream out;
        out << "FRAMEHANDS_SHAPE_1\n" << std::setprecision(9);
        for (const auto &capture : samples_) capture.samples.save(out);
        // Keep the previous profile if either capture was interrupted or the write failed.
        std::istringstream check(out.str());
        std::string version;
        skel::Calibration left, right;
        if (check >> version && left.load(check) && right.load(check) && Write(profile_, out.str())) {
            skeleton_.use_calibration(left, right);
            result_ = "saved";
        }
    }

    void Stop() {
        if (phase_ == Phase::Left || phase_ == Phase::Right) skeleton_.capture_calibration(0, nullptr);
        phase_ = Phase::Idle;
    }

    skel::Skeleton &skeleton_;
    const std::filesystem::path request_, status_, profile_;
    skel::GuidedCapture samples_[2];
    uint64_t token_ = 0, deadline_ = 0;
    Phase phase_ = Phase::Idle;
    std::string result_, reported_;
};

}  // namespace hand_calibration
