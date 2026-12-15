// Receive XRService's camera buffers through the user-level FrameHands camera hook.
#include "fhring.h"
#include "../../config/ft_conf.h"
#include "daemon/camtap_source.h"

#include <algorithm>
#include <array>
#include <csignal>
#include <fstream>
#include <map>
#include <stdexcept>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <linux/videodev2.h>

namespace {
constexpr uint64_t kSecond = 1'000'000'000;
volatile sig_atomic_t stopped = 0;
void stop(int) { stopped = 1; }

uint64_t now_ns(clockid_t clock = CLOCK_MONOTONIC) {
    timespec t{};
    clock_gettime(clock, &t);
    return uint64_t(t.tv_sec) * kSecond + t.tv_nsec;
}

std::runtime_error system_error(const std::string &path) { return std::runtime_error(path + ": " + strerror(errno)); }

struct View {
    unsigned width, height, pitch, scale;
    bool color;
    bool operator==(const View &other) const {
        return width == other.width && height == other.height && pitch == other.pitch &&
               scale == other.scale && color == other.color;
    }
};

struct Camera {
    View view;
    uint64_t last_color = 0, seen = 0;
    std::array<double, 8> light{};
    unsigned exposure = 0;
};

// IMX616 colour frames on Frame report NV12 but use MIPI-packed 10-bit rows.
// The mono sensors also report NV12 in ISP mode, at smaller resolutions.
View frame_layout(const fht::TapFrame &frame, unsigned color_scale) {
    if (frame.pixelformat == V4L2_PIX_FMT_NV12 && frame.width == 2464 && frame.height == 2464) {
        const unsigned width = std::min(frame.width, 1972);
        const unsigned pitch = (unsigned(frame.width) * 5 / 4 + 255) & ~255u;
        return {width / color_scale, unsigned(frame.height) / color_scale, pitch, color_scale, true};
    }
    return {unsigned(frame.width), unsigned(frame.height), unsigned(frame.stride), 1, false};
}

uint8_t pixel(const uint8_t *row, unsigned x, bool packed) { return row[packed ? x / 4 * 5 + x % 4 : x]; }

uint64_t sample(const uint8_t *p, const View &v, double &mean) {
    uint64_t hash = 0;
    unsigned sum = 0, count = 0;
    for (unsigned y = 0; y < v.height; y += 16) {
        const auto *row = p + size_t(y) * v.scale * v.pitch;
        for (unsigned x = 0; x < v.width; x += 16) {
            const auto value = pixel(row, x * v.scale, v.color);
            sum += value;
            hash = hash * 131 + value;
            ++count;
        }
    }
    mean = double(sum) / count;
    return hash;
}

bool color_seam(const uint8_t *p, const View &v) {
    const auto *row = p + size_t(v.height * v.scale / 2 - 1) * v.pitch;
    unsigned across = 0, below = 0;
    for (unsigned x = 8; x < v.width * v.scale / 2 - 8; x += 2) {
        const int next = pixel(row + v.pitch, x, true);
        across += std::abs(pixel(row, x, true) - next);
        below += std::abs(next - pixel(row + 2 * v.pitch, x, true));
    }
    return across > 2 * (below + 1);
}

bool fresh_file(const std::string &path) {
    struct stat s{};
    return stat(path.c_str(), &s) == 0 && time(nullptr) - s.st_mtim.tv_sec <= 3;
}

class Ring {
public:
    explicit Ring(const std::string &path) : path_(path) {}
    ~Ring() { clear(); }
    void clear() {
        if (!header_) return;
        munmap(header_, length_);
        header_ = nullptr;
        unlink(path_.c_str());
    }

    void create(const std::map<int, Camera> &cameras, bool dark) {
        fh_ring_hdr_t layout{};
        size_t size = sizeof(layout);
        auto add = [&](int node, const View &v, bool dim) {
            if (layout.ncams == FH_RING_MAX_CAMS) return;
            auto &camera = layout.cams[layout.ncams++];
            snprintf(camera.name, sizeof(camera.name), "%svideo%d%s", v.color ? "color_" : "", node, dim ? "_dk" : "");
            camera.node = node;
            camera.width = camera.stride = v.width;
            camera.height = v.height;
            camera.nslots = FH_RING_SLOTS;
            camera.slot_offset = size;
            camera.slot_bytes = (sizeof(fh_ring_slot_t) + size_t(v.width) * v.height + 63) & ~size_t(63);
            size += camera.nslots * camera.slot_bytes;
            camera.flags = v.color ? FH_CAM_COLOR : dim ? FH_CAM_DARK : 0;
        };
        for (const auto &[node, camera] : cameras) add(node, camera.view, false);
        if (dark) for (const auto &[node, camera] : cameras) if (!camera.view.color) add(node, camera.view, true);
        memcpy(layout.magic, FH_RING_MAGIC, sizeof(layout.magic));
        layout.version = FH_RING_VERSION;
        layout.header_bytes = sizeof(layout);
        layout.file_bytes = size;
        layout.writer_pid = getpid();
        layout.heartbeat_ns = now_ns();

        auto stage = path_ + ".XXXXXX";
        const int fd = mkstemp(stage.data());
        if (fd < 0) throw system_error(path_);
        void *mapped = ftruncate(fd, size) == 0 ? mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
        const int map_error = errno;
        close(fd);
        if (mapped == MAP_FAILED) {
            unlink(stage.c_str());
            errno = map_error;
            throw system_error(path_);
        }
        memcpy(mapped, &layout, sizeof(layout));
        if (rename(stage.c_str(), path_.c_str()) != 0) {
            const auto error = system_error(path_);
            munmap(mapped, size);
            unlink(stage.c_str());
            throw error;
        }
        if (header_) munmap(header_, length_);
        header_ = static_cast<fh_ring_hdr_t *>(mapped);
        length_ = size;
        printf("FrameHands camera hook: %u streams ready\n", layout.ncams);
    }

    void heartbeat(uint64_t now) {
        if (header_) __atomic_store_n(&header_->heartbeat_ns, now, __ATOMIC_RELEASE);
    }

    fh_ring_cam_t *camera(int node, bool dark) {
        if (header_) for (unsigned i = 0; i < header_->ncams; ++i) {
            auto &camera = header_->cams[i];
            if (camera.node == node && bool(camera.flags & FH_CAM_DARK) == dark) return &camera;
        }
        return nullptr;
    }

    void publish(fh_ring_cam_t &camera, const View &view, const fht::TapFrame &frame,
                 uint64_t fingerprint, double mean, uint64_t received) {
        const uint64_t n = camera.latest + 1;
        auto *memory = reinterpret_cast<uint8_t *>(header_);
        auto *slot = reinterpret_cast<fh_ring_slot_t *>(memory + camera.slot_offset + n % camera.nslots * camera.slot_bytes);
        __atomic_store_n(&slot->seq, 2 * n + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        auto *dst = reinterpret_cast<uint8_t *>(slot + 1);
        for (unsigned y = 0; y < view.height; ++y) {
            const auto *row = frame.luma + size_t(y) * view.scale * view.pitch;
            if (view.color) for (unsigned x = 0; x < view.width; ++x)
                dst[x] = pixel(row, x * view.scale, true);
            else memcpy(dst, row, view.width);
            dst += camera.stride;
        }
        double unused;
        if (sample(frame.luma, view, unused) != fingerprint) {
            __atomic_store_n(&slot->seq, 0, __ATOMIC_RELEASE);
            ++camera.dropped;
            return;
        }
        slot->frame = n;
        // Keep the legacy camera-ring clock contract used for stereo pairing and time-aligned head poses.
        const int64_t raw_offset = int64_t(now_ns(CLOCK_MONOTONIC_RAW)) - int64_t(now_ns());
        slot->capture_ns = std::max<int64_t>(1, std::clamp<int64_t>(frame.timestamp_ns, 1, frame.dequeued_ns) + raw_offset);
        slot->dqbuf_ns = frame.dequeued_ns > 0 ? frame.dequeued_ns : received;
        slot->publish_ns = now_ns();
        slot->v4l2_seq = frame.sequence;
        slot->mean = float(mean);
        __atomic_store_n(&slot->seq, 2 * n + 2, __ATOMIC_RELEASE);
        __atomic_store_n(&camera.latest, n, __ATOMIC_RELEASE);
        ++camera.published;
    }

private:
    std::string path_;
    fh_ring_hdr_t *header_ = nullptr;
    size_t length_ = 0;
};

struct Options {
    bool dark = false, color = false;
    unsigned color_scale = 2, status = 60;
    double color_fps = 60, color_idle = 2, dark_ratio = 0.4;
};

class Receiver {
public:
    Receiver(const std::string &directory, Options options)
        : dir_(directory), options_(options), ring_(dir_ + "/cam-ring") {}

    void update(uint64_t now) {
        if (last_frame_ && now - last_frame_ > 3 * kSecond) {
            ring_.clear();
            cameras_.clear();
            last_frame_ = ready_ = 0;
            puts("FrameHands camera hook: waiting for XRService frames");
        }
        if (ready_ && now >= ready_) {
            for (auto i = cameras_.begin(); i != cameras_.end();) {
                if (now - i->second.seen > 2 * kSecond) i = cameras_.erase(i);
                else ++i;
            }
            if (!cameras_.empty()) ring_.create(cameras_, options_.dark);
            ready_ = 0;
        }
        ring_.heartbeat(now);
        if (now >= next_settings_) {
            next_settings_ = now + kSecond;
            const auto park = dir_ + "/hands-want";
            const auto rate = dir_ + "/color-fps";
            parked_ = fresh_file(park) && std::ifstream(park).get() == '0';
            double want = 0;
            if (fresh_file(rate)) std::ifstream(rate) >> want;
            color_interval_ = uint64_t(kSecond / std::clamp(want > 0 ? want : options_.color_idle, 1.0, options_.color_fps));
        }
        if (options_.status && now - report_ >= options_.status * kSecond) {
            report_ = now;
            printf("FrameHands camera hook: %zu cameras, %llu frames received\n", cameras_.size(),
                   static_cast<unsigned long long>(received_));
        }
    }

    void frame(const fht::TapFrame &frame) {
        const auto view = frame_layout(frame, options_.color_scale);
        if (view.color && !options_.color) return;
        if (!view.width || !view.height || size_t(view.pitch) * view.height * view.scale > frame.available) return;
        const auto now = now_ns();
        if (frame.dequeued_ns <= 0 || uint64_t(frame.dequeued_ns) > now || now - frame.dequeued_ns > 75'000'000) return;
        auto i = cameras_.find(frame.node);
        if (i == cameras_.end() || !(i->second.view == view)) {
            if (i == cameras_.end() && cameras_.size() == FH_RING_MAX_CAMS) return;
            i = cameras_.insert_or_assign(frame.node, Camera{view}).first;
            if (!ready_) ready_ = now + 450'000'000;
        }
        ++received_;
        i->second.seen = last_frame_ = now;
        auto *out = ring_.camera(frame.node, false);
        if (!out || out->width != view.width || out->height != view.height || (parked_ && !view.color)) return;
        auto &camera = i->second;
        if (view.color && now - camera.last_color < color_interval_) return;
        double mean;
        const auto fingerprint = sample(frame.luma, view, mean);
        if (view.color) {
            camera.last_color = now;
            if (color_seam(frame.luma, view)) { ++out->dropped; return; }
        } else {
            camera.light[camera.exposure++ % camera.light.size()] = mean;
            if (mean < options_.dark_ratio * *std::max_element(camera.light.begin(), camera.light.end())) {
                out->dark_mean = float(std::max(mean, 0.01));
                ++out->dropped;
                out = ring_.camera(frame.node, true);
                if (!out) return;
            }
        }
        ring_.publish(*out, view, frame, fingerprint, mean, now);
    }

private:
    std::string dir_;
    Options options_;
    Ring ring_;
    std::map<int, Camera> cameras_;
    bool parked_ = false;
    uint64_t last_frame_ = 0, ready_ = 0, report_ = now_ns(), received_ = 0;
    uint64_t next_settings_ = 0, color_interval_ = kSecond / 2;
};
}  // namespace

int main(int argc, char **argv) try {
    if (geteuid() == 0 && !FH_CAMERA_TEST_DIRECTORY[0]) throw std::runtime_error("run the camera receiver as the SteamOS user");
    Options options;
    const auto camera_setting = ft_conf::Setting("HANDS_CAMERAS", "auto");
    options.color = camera_setting == "color" || camera_setting == "all";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--with-dark") options.dark = true;
        else if (arg == "--with-color") options.color = camera_setting != "mono";
        else if (arg == "--status" && i + 1 < argc) options.status = std::stoul(argv[++i]);
        else throw std::runtime_error("usage: fh-camera-receiver [--with-dark] [--with-color] [--status seconds]");
    }
    char root[96];
    fht::camtap::runtime_path(root, sizeof root);
    const auto dir = std::string(root) + "/framehands";
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) throw system_error(dir);
    struct stat st{};
    if (lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077))
        throw std::runtime_error(dir + " must be a private directory owned by the SteamOS user");
    const int lock = open((dir + "/camera.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) throw system_error("FrameHands camera receiver lock");

    signal(SIGTERM, stop);
    signal(SIGINT, stop);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    fht::CamtapSource tap;
    std::string error;
    if (!tap.listen(error)) throw std::runtime_error(error);
    Receiver receiver(dir, options);
    puts("FrameHands camera hook: listening for XRService frames");
    while (!stopped && tap.poll(120, [&](const auto &frame) { receiver.frame(frame); })) receiver.update(now_ns());
    return stopped ? 0 : 1;
} catch (const std::exception &error) {
    fprintf(stderr, "fh-camera-receiver: %s\n", error.what());
    return 1;
}
