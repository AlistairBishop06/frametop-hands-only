#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace fh_frames {
constexpr uint64_t kMaxSkewNs = 3'000'000;

struct Stamp {
    uint64_t frame = 0, capture = 0, dequeue = 0;
};

inline constexpr uint64_t kUmeSkewNs = 4'000'000;

class CaptureGap {
public:
    // A headset can stop sending camera frames without suspending Linux.
    // Reset once when they return, then rearm after normal flow resumes.
    bool Observe(uint64_t dequeue) {
        if (!dequeue || dequeue <= last_) return false;
        const auto previous = last_;
        last_ = dequeue;
        if (!previous) return false;
        const auto gap = dequeue - previous;
        if (gap <= 150'000'000) {
            normal_ = std::min(normal_ + 1, 3u);
            if (normal_ == 3) armed_ = true;
            return false;
        }
        normal_ = 0;
        if (!armed_ || gap < 550'000'000) return false;
        armed_ = false;
        return true;
    }

private:
    uint64_t last_ = 0;
    unsigned normal_ = 0;
    bool armed_ = true;
};

template<size_t Views, size_t Slots>
std::array<Stamp, Views> latest_ume_set(const std::array<std::array<Stamp, Slots>, Views> &cameras,
                                        uint64_t earliest, bool require_sides = false) {
    static_assert(Views >= 2);
    std::array<Stamp, Views> best{};
    uint64_t newest = 0;
    size_t coverage = 0;
    for (const auto &camera : cameras) {
        for (const auto &seed : camera) {
            if (!seed.frame || seed.capture < earliest) continue;
            if (seed.capture + kUmeSkewNs < newest) continue;
            std::array<Stamp, Views> set{};
            size_t count = 0;
            for (size_t i = 0; i < Views; ++i) {
                for (const auto &stamp : cameras[i]) {
                    if (!stamp.frame || stamp.capture < seed.capture ||
                        stamp.capture - seed.capture > kUmeSkewNs) continue;
                    set[i] = stamp;
                    ++count;
                    break;
                }
            }
            if (require_sides && (!set[0].frame || !set[1].frame)) continue;
            if (!coverage || seed.capture > newest + kUmeSkewNs || count > coverage ||
                (count == coverage && seed.capture > newest)) {
                best = set;
                newest = seed.capture;
                coverage = count;
            }
        }
    }
    return best;
}

class UmeViewSchedule {
public:
    // Slots zero and one are the side cameras. A newer, out-of-step upper set
    // can otherwise take every tracking interval before the sides are read.
    template<size_t Views, size_t Slots>
    std::array<Stamp, Views> select(const std::array<std::array<Stamp, Slots>, Views> &cameras,
                                    uint64_t earliest, uint64_t after_last, uint64_t now, bool have_sides) {
        if (have_sides) {
            if (!last_sides_) last_sides_ = now;
            const bool expect_sides = now - last_sides_ < 80'000'000;
            // When returning from the uppers, allow one shorter interval so
            // their phase offset cannot keep the side pair below the cutoff.
            const auto sides = latest_ume_set(cameras, expect_sides ? earliest : after_last, true);
            if (sides[0].frame) {
                last_sides_ = std::max(sides[0].dequeue, sides[1].dequeue);
                return sides;
            }
            if (expect_sides) return {};
        }
        return latest_ume_set(cameras, earliest);
    }

private:
    uint64_t last_sides_ = 0;
};

inline uint64_t capture_time(uint64_t raw_capture, uint64_t dequeued, int64_t raw_offset) {
    const int64_t mapped = int64_t(raw_capture) - raw_offset;
    const int64_t age = int64_t(dequeued) - mapped;
    // A fresh dequeue can carry a camera timestamp from a reset clock. Avoid
    // passing that stamp to readers as a pose that is stale or in the future.
    if (dequeued && (mapped <= 0 || age > 220'000'000 || age < -5'000'000)) return dequeued;
    return uint64_t(std::max(int64_t{0}, mapped));
}

class PairRecovery {
public:
    // Called periodically with a newly matched pair's dequeue time, or zero.
    // A broker heartbeat by itself does not tell us whether two cameras agree.
    bool use_upper(uint64_t side, uint64_t upper, bool using_upper) {
        const uint64_t report[]{side, upper};
        for (int i = 0; i < 2; ++i) {
            if (report[i] && report[i] > recent_[i]) {
                recent_[i] = report[i];
                good_[i] = std::min(5, good_[i] + 1);
                missed_[i] = 0;
            } else {
                good_[i] = 0;
                missed_[i] = std::min(3, missed_[i] + 1);
            }
        }
        if (using_upper) return good_[0] < 5 && (missed_[1] < 3 || good_[0] < 2);
        return missed_[0] >= 3 && good_[1] >= 2;
    }

private:
    uint64_t recent_[2]{};
    int good_[2]{}, missed_[2]{};
};

class PairPreference {
public:
    // Visibility probes are scheduled less often than pose updates. Only those
    // probes can confirm or contradict a visibility vote.
    bool choose_other(uint64_t capture, bool current_present, bool other_present,
                      bool probed, bool better) {
        if (capture < last_ || capture - last_ > 600'000'000) votes_ = 0;
        if (!other_present || (current_present && !probed)) return false;
        last_ = capture;
        votes_ = !current_present || better ? std::min(2, votes_ + 1) : 0;
        return votes_ == 2;
    }

private:
    uint64_t last_ = 0;
    int votes_ = 0;
};

// Choose the most recent complete pair within the stereo tolerance. Choosing
// the smallest skew first can pick a frame several camera ticks behind.
template<std::size_t N>
std::array<Stamp, 2> latest_pair(const std::array<Stamp, N> &a, const std::array<Stamp, N> &b) {
    std::array<Stamp, 2> best{};
    uint64_t newest = 0, skew = kMaxSkewNs + 1;
    for (const Stamp &l : a) {
        if (!l.frame) continue;
        for (const Stamp &r : b) {
            if (!r.frame) continue;
            const uint64_t first = std::min(l.capture, r.capture);
            const uint64_t gap = std::max(l.capture, r.capture) - first;
            if (gap <= kMaxSkewNs && (first > newest || (first == newest && gap < skew))) {
                best = {l, r};
                newest = first;
                skew = gap;
            }
        }
    }
    return best;
}
}  // namespace fh_frames
