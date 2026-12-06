#pragma once

#include "fh_shm.hpp"
#include <cmath>

namespace fh {

inline constexpr char kHeadPoseMagic[] = "FHHEAD01";

struct HeadPose {
    uint64_t time;
    float matrix[3][4];
};

struct HeadPoses {
    char magic[8];
    uint64_t seq;
    HeadPose samples[16];
};

class HeadPoseWriter {
public:
    ~HeadPoseWriter() { if (file_) munmap(file_, sizeof *file_); }
    HeadPoseWriter() = default;
    HeadPoseWriter(const HeadPoseWriter &) = delete;
    HeadPoseWriter &operator=(const HeadPoseWriter &) = delete;

    void Open(const std::string &dir = RuntimeDir()) {
        if (file_) return;
        const auto path = dir + "/head-poses";
        const int fd = open(path.c_str(), O_RDWR | O_NOFOLLOW | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) return;
        struct stat st{};
        if (fstat(fd, &st) == 0 && st.st_uid == getuid() && S_ISREG(st.st_mode) &&
            ftruncate(fd, sizeof(HeadPoses)) == 0) {
            void *map = mmap(nullptr, sizeof(HeadPoses), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (map != MAP_FAILED) {
                file_ = static_cast<HeadPoses *>(map);
                seq_ = __atomic_load_n(&file_->seq, __ATOMIC_RELAXED) & ~uint64_t{1};
                Begin();
                std::memcpy(file_->magic, kHeadPoseMagic, 8);
                std::memset(file_->samples, 0, sizeof file_->samples);
                End();
            }
        }
        close(fd);
    }

    void Write(uint64_t time, const float (&matrix)[3][4]) {
        if (!file_) return;
        Begin();
        auto &sample = file_->samples[next_++ % 16];
        sample.time = time;
        std::memcpy(sample.matrix, matrix, sizeof matrix);
        End();
    }

private:
    void Begin() {
        __atomic_store_n(&file_->seq, seq_ + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
    }
    void End() {
        seq_ += 2;
        __atomic_store_n(&file_->seq, seq_, __ATOMIC_RELEASE);
    }

    HeadPoses *file_ = nullptr;
    uint64_t seq_ = 0;
    size_t next_ = 0;
};

class HeadPoseReader {
public:
    explicit HeadPoseReader(const std::string &dir = RuntimeDir())
        : file_("head-poses", kHeadPoseMagic, sizeof(HeadPoses), dir) {}

    bool At(uint64_t time, uint64_t now, float (&matrix)[3][4]) {
        HeadPoses data;
        if (!file_.Read(&data, sizeof data, offsetof(HeadPoses, seq))) return false;
        uint64_t latest = 0;
        const HeadPose *before = nullptr, *after = nullptr;
        for (const auto &sample : data.samples) {
            if (!sample.time || sample.time > now) continue;
            latest = std::max(latest, sample.time);
            if (sample.time <= time && (!before || sample.time > before->time)) before = &sample;
            if (sample.time >= time && (!after || sample.time < after->time)) after = &sample;
        }
        if (!latest || now - latest > 60'000'000 || time > now) return false;
        if (before && time - before->time > 35'000'000) before = nullptr;
        if (after && after->time - time > 35'000'000) after = nullptr;
        if (!before && !after) return false;
        if (!before) before = after;
        if (!after) after = before;
        const float fraction = after->time > before->time ?
            float(time - before->time) / float(after->time - before->time) : 0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 4; ++j) {
                matrix[i][j] = before->matrix[i][j] + fraction * (after->matrix[i][j] - before->matrix[i][j]);
                if (!std::isfinite(matrix[i][j])) return false;
            }
        return true;
    }

private:
    ShmFile file_;
};

} // namespace fh
