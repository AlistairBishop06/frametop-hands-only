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
    fh_frames::CaptureGap wake;
    assert(!wake.Observe(1 * ms));
    assert(!wake.Observe(34 * ms));
    assert(!wake.Observe(34 * ms));  // reading the same slot is not a wake
    assert(wake.Observe(900 * ms) == 866 * ms);  // the headset can pause without suspending Linux
    assert(!wake.Observe(1900 * ms));  // a trickle of frames cannot cause repeated resets
    for (uint64_t t : {1933, 1967, 2000}) assert(!wake.Observe(t * ms));
    assert(wake.Observe(3000 * ms));

    const std::array<Slots, 4> rig{a, b, Slots{{{9, 103 * ms}}}, Slots{}};
    const auto group = fh_frames::latest_ume_set(rig, 90 * ms);
    assert(group[0].frame == 9 && group[2].frame == 9);
    assert(!group[1].frame && !group[3].frame);
    const auto single = fh_frames::latest_ume_set(rig, 100 * ms);
    assert(single[2].frame == 9 && !single[0].frame);
    const auto expired = fh_frames::latest_ume_set(rig, 104 * ms);
    for (const auto &stamp : expired) assert(!stamp.frame);

    using Rig = std::array<Slots, 4>;
    fh_frames::UmeViewSchedule ume;
    // The upper pair has a newer exposure but is out of step with the sides.
    const Rig skewed{Slots{{{1, 100 * ms, 125 * ms}}}, Slots{{{1, 101 * ms, 125 * ms}}},
                     Slots{{{1, 118 * ms, 125 * ms}}}, Slots{{{1, 119 * ms, 125 * ms}}}};
    const auto sides = ume.select(skewed, 0, 0, 126 * ms, true);
    assert(sides[0].frame == 1 && sides[1].frame == 1 && !sides[2].frame && !sides[3].frame);
    const Rig synchronized{Slots{{{2, 133 * ms, 140 * ms}}}, Slots{{{2, 134 * ms, 140 * ms}}},
                           Slots{{{2, 135 * ms, 140 * ms}}}, Slots{{{2, 136 * ms, 140 * ms}}}};
    const auto all = ume.select(synchronized, 122 * ms, 101 * ms, 141 * ms, true);
    for (const auto &stamp : all) assert(stamp.frame == 2);

    const Rig early_uppers{Slots{}, Slots{}, Slots{{{3, 172 * ms, 179 * ms}}}, Slots{{{3, 173 * ms, 179 * ms}}}};
    const auto waiting = ume.select(early_uppers, 155 * ms, 134 * ms, 180 * ms, true);
    for (const auto &stamp : waiting) assert(!stamp.frame);
    const Rig uppers{Slots{}, Slots{}, Slots{{{5, 250 * ms, 255 * ms}}}, Slots{{{5, 251 * ms, 255 * ms}}}};
    const auto fallback = ume.select(uppers, 155 * ms, 134 * ms, 256 * ms, true);
    assert(!fallback[0].frame && !fallback[1].frame && fallback[2].frame == 5 && fallback[3].frame == 5);
    // Returning sides are newer than the last upper exposure, but inside its normal cadence cutoff.
    const Rig returning{Slots{{{7, 265 * ms, 289 * ms}}}, Slots{{{7, 266 * ms, 289 * ms}}},
                        Slots{{{6, 283 * ms, 289 * ms}}}, Slots{{{6, 284 * ms, 289 * ms}}}};
    const auto recovered = ume.select(returning, 272 * ms, 250 * ms + 1, 290 * ms, true);
    assert(recovered[0].frame == 7 && recovered[1].frame == 7 && !recovered[2].frame && !recovered[3].frame);
    fh_frames::UmeViewSchedule upper_only;
    assert(upper_only.select(uppers, 155 * ms, 134 * ms, 256 * ms, false)[2].frame == 5);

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
