#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <signal.h>
#include <string>
#include <time.h>
#include <unistd.h>

namespace hand_calibration {

inline constexpr uint64_t kPrepareNs = 3'000'000'000;
inline constexpr uint64_t kCaptureTimeoutNs = 65'000'000'000;
inline constexpr uint64_t kSwitchTimeoutNs = 90'000'000'000;
inline constexpr uint64_t kTimeoutNs = 240'000'000'000;

inline bool Measuring(const std::string &stage) {
    return stage == "left_open" || stage == "left_turn" || stage == "right_open" || stage == "right_turn";
}

inline bool ActiveStage(const std::string &stage) {
    return Measuring(stage) || stage == "left_prepare" || stage == "right_prepare" || stage == "switch";
}

inline uint64_t Now() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

inline std::filesystem::path Runtime() {
    return std::filesystem::path("/run/user") / std::to_string(getuid()) / "framehands";
}

inline std::filesystem::path Profile() {
    const char *home = std::getenv("HOME");
    return home && *home ? std::filesystem::path(home) / ".config/framehands/hand-calibration" :
                           std::filesystem::path{};
}

struct Request {
    uint64_t token = 0;
    std::string command;
};

inline Request ReadRequest(const std::filesystem::path &path, uint64_t now) {
    std::ifstream in(path);
    Request request;
    if (!(in >> request.token >> request.command) || !request.token || request.token > now ||
        now - request.token >= kTimeoutNs) return {};
    // New requests are owned by the dashboard. A crash must not leave input
    // paused for the rest of the calibration timeout.
    in >> std::ws;
    if (!in.eof()) {
        pid_t owner = 0;
        if (!(in >> owner) || owner <= 1 || (kill(owner, 0) != 0 && errno != EPERM)) return {};
        std::string extra;
        if (in >> extra) return {};
    }
    return request;
}

inline bool InputPaused(const std::filesystem::path &request_path, const std::filesystem::path &status_path,
                        uint64_t now) {
    const auto request = ReadRequest(request_path, now);
    if (request.command != "capture" && request.command != "right") return false;
    std::ifstream status(status_path);
    uint64_t token = 0;
    std::string stage;
    return !(status >> token >> stage) || token != request.token ||
           (stage != "saved" && stage != "timeout" && stage != "error");
}

inline bool Write(const std::filesystem::path &path, const std::string &data) {
    if (path.empty()) return false;
    std::string temp = path.string() + ".XXXXXX";
    const int fd = mkstemp(temp.data());
    if (fd < 0) return false;
    FILE *file = fdopen(fd, "w");
    if (!file) {
        close(fd);
        unlink(temp.c_str());
        return false;
    }
    const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
    if (std::fclose(file) == 0 && written && std::rename(temp.c_str(), path.c_str()) == 0) return true;
    unlink(temp.c_str());
    return false;
}

}  // namespace hand_calibration
