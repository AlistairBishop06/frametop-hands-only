#pragma once

#include "hand_calibration.h"
#include <cmath>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

namespace dashboard_touch {

enum class Phase : uint32_t { Down, Move, Up };
struct Event {
    Phase phase;
    float x, y;   // Fraction of the panel from its top-left corner.
};

inline bool Address(sockaddr_un &addr) {
    const auto path = (hand_calibration::Runtime() / "dashboard-touch.sock").string();
    if (path.size() >= sizeof addr.sun_path) return false;
    addr.sun_family = AF_UNIX;
    path.copy(addr.sun_path, path.size());
    return true;
}

inline bool Send(int socket, Event event) {
    sockaddr_un addr{};
    return Address(addr) && sendto(socket, &event, sizeof event, MSG_DONTWAIT | MSG_NOSIGNAL,
        reinterpret_cast<sockaddr *>(&addr), sizeof addr) == sizeof event;
}

class Receiver {
public:
    Receiver() {
        if (!Address(addr_)) return;
        const auto runtime = hand_calibration::Runtime();
        mkdir(runtime.c_str(), 0700);
        struct stat st{};
        if (lstat(runtime.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
            (st.st_mode & 0077)) return;
        fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (fd_ < 0) return;
        unlink(addr_.sun_path);
        if (bind(fd_, reinterpret_cast<sockaddr *>(&addr_), sizeof addr_) != 0) {
            close(fd_);
            fd_ = -1;
        }
    }
    ~Receiver() { if (fd_ >= 0) { close(fd_); unlink(addr_.sun_path); } }
    Receiver(const Receiver &) = delete;
    Receiver &operator=(const Receiver &) = delete;

    bool Read(Event &event) const {
        return fd_ >= 0 && recv(fd_, &event, sizeof event, MSG_TRUNC) == sizeof event &&
            event.phase <= Phase::Up && std::isfinite(event.x) && std::isfinite(event.y) &&
            event.x >= 0 && event.x <= 1 && event.y >= 0 && event.y <= 1;
    }

private:
    int fd_ = -1;
    sockaddr_un addr_{};
};

}  // namespace dashboard_touch
