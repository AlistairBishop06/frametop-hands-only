#include "../track/frame_pair.h"

#include <cassert>

int main() {
    using fh_frames::Stamp;
    using Slots = std::array<Stamp, 4>;
    constexpr uint64_t ms = 1'000'000;
    const Slots a{{{9, 99 * ms}, {8, 66 * ms}, {7, 33 * ms}}};
    const Slots b{{{8, 68 * ms}, {7, 33 * ms}}};

    // The camera that is one frame behind still has a recent valid match.
    // The exact timestamp match one tick earlier must not win.
    const auto latest = fh_frames::latest_pair(a, b);
    assert(latest[0].frame == 8 && latest[1].frame == 8);

    const Slots none{{{8, 70 * ms}}};
    assert(!fh_frames::latest_pair(a, none)[0].frame);
    const Slots boundary{{{8, 69 * ms}}};
    assert(fh_frames::latest_pair(a, boundary)[0].frame == 8);
    assert(!fh_frames::latest_pair(a, Slots{})[0].frame);
    assert(fh_frames::capture_time(310 * ms, 300 * ms, 30 * ms) == 280 * ms);
    assert(fh_frames::capture_time(40 * ms, 300 * ms, 30 * ms) == 300 * ms);
    assert(fh_frames::capture_time(360 * ms, 300 * ms, 30 * ms) == 300 * ms);

    const std::array<Slots, 4> rig{a, b, Slots{{{9, 103 * ms}}}, Slots{}};
    const auto group = fh_frames::latest_ume_set(rig, 90 * ms);
    assert(group[0].frame == 9 && group[2].frame == 9);
    assert(!group[1].frame && !group[3].frame);
    const auto single = fh_frames::latest_ume_set(rig, 100 * ms);
    assert(single[2].frame == 9 && !single[0].frame);
    const auto expired = fh_frames::latest_ume_set(rig, 104 * ms);
    for (const auto &stamp : expired) assert(!stamp.frame);

    fh_frames::PairRecovery recovery;
    assert(!recovery.use_upper(100, 100, false));
    assert(!recovery.use_upper(0, 200, false));
    assert(!recovery.use_upper(0, 300, false));
    assert(recovery.use_upper(0, 400, false));
    // A single good side pair cannot switch the driver back.
    assert(recovery.use_upper(500, 500, true));
    assert(recovery.use_upper(0, 600, true));
    for (uint64_t t : {700, 800, 900, 1000}) assert(recovery.use_upper(t, t, true));
    assert(!recovery.use_upper(1100, 1100, true));

    fh_frames::PairPreference preference;
    assert(!preference.choose_other(1000 * ms, true, true, true, true));
    // Pose frames between detector probes don't vote against the other pair.
    assert(!preference.choose_other(1033 * ms, true, false, false, false));
    assert(!preference.choose_other(1066 * ms, true, true, false, false));
    assert(preference.choose_other(1250 * ms, true, true, true, true));
    assert(!preference.choose_other(1500 * ms, true, true, true, false));
    assert(!preference.choose_other(1750 * ms, true, true, true, true));
    assert(!preference.choose_other(2500 * ms, true, true, true, true));
}
