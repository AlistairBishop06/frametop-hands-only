#pragma once

#include "../../config/ftsock.h"
#include "pointer_rotation.h"
#include <cstdio>
#include <cstring>

namespace pointer_pose {

inline bool Send(int fd, const char *message) {
    sockaddr_un addr;
    return sendto(fd, message, std::strlen(message), MSG_NOSIGNAL,
                  reinterpret_cast<sockaddr *>(&addr), ft_sock_addr(FT_SOCK_POINTER, &addr)) >= 0;
}

inline void SendPoses(int fd, const PointerPose &laser, const PointerPose &device) {
    const auto &l = laser.origin;
    const auto &q = laser.rotation;
    const auto &p = device.origin;
    const auto &r = device.rotation;
    char command[256];
    std::snprintf(command, sizeof command,
                  "posq %.5f %.5f %.5f %.8f %.8f %.8f %.8f %.5f %.5f %.5f %.8f %.8f %.8f %.8f",
                  l.x, l.y, l.z, q.w, q.x, q.y, q.z, p.x, p.y, p.z, r.w, r.x, r.y, r.z);
    Send(fd, command);
}

}  // namespace pointer_pose
