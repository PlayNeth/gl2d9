// When frames are presented: the swap interval, and vsync under the desktop compositor.
#include "common.h"

namespace gl2d9 {

// The display's refresh rate, asked again every few seconds (the game may switch modes). Lock
// held, or on the thread that swaps.
DWORD DisplayHz() {
    static DWORD hz, hzAt;
    const DWORD tick = GetTickCount();
    if (!hzAt || tick - hzAt > 5000) {
        DEVMODEW dm = {};
        dm.dmSize = sizeof(dm);
        hz = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1
                 ? dm.dmDisplayFrequency
                 : 60;
        hzAt = tick | 1;
    }
    return hz;
}

// vsync=auto and grBufferSwap(N), N 2 or more: frames N refreshes apart. The swap waits for
// one refresh (D3DPRESENT_INTERVAL_ONE); the rest is waited here, from the display's rate
// (asked again every few seconds: the game may switch modes). A frame later than that starts
// the count again.
void LimitSwapInterval(int interval) {
    static int64_t next;
    if (interval < 2) {
        next = 0;
        return;
    }
    const DWORD hz = DisplayHz();
    const int64_t period = QpcFreq() * interval / hz;
    const int64_t now = QpcNow();
    // (Less a tenth of a refresh: the swap's own wait for the refresh lines it up.)
    if (!next || now > next + period) next = now;
    SleepUntilQpc(next - QpcFreq() / (10 * int64_t(hz)));
    next += period;
}

// ---------------------------------------------------------------- vsync under the compositor
// (dd2d9's, 1.5.0.) A windowed frame is shown at the desktop compositor's next pass whenever
// it is presented, so the pacing that matters is one frame a refresh, which gl2d9 keeps
// itself (PaceSwap): Direct3D 9's own windowed vsync makes Present wait for a vblank, and
// Intel's driver spins the CPU for it (with dd2d9, N.I.C.E. 2 on a UHD 620: Present 7-8 ms a
// frame, the game's own work slowed from 3-5 to 7-10 ms on the shared power budget, a frame
// now and then a refresh late; presented at once and paced, all 600 frames of 10 s on time).
// Here it is the game's own thread that Present held. Not under Wine, whose compositor isn't
// Windows' (Present's vsync as before), nor without one.
bool CompositorPaced() { return g_config.vsync != kVSyncOff && CompositorOn(); }

// Frames `slots` refresh periods apart, on a schedule as fpslimit's: a frame late by less
// than a period doesn't move the next one (snapping to the vblank after it instead, as tried
// in dd2d9 with DwmFlush, had N.I.C.E. 2 two or three refreshes a frame for good, the game's
// timing catching up), and one later than that starts the schedule again. The schedule leans
// toward the compositor's vblanks, an eighth of the way a slot: the game starts its frame at
// one and its present is shown at the next, whatever the clocks' drift. Without the
// compositor's clock (Windows 7's turned off since the device was made), the display's rate
// gives the period, and nothing to lean to.
void PaceSwap(int slots) {
    static int64_t next;
    for (int i = 0; i < slots; i++) {
        const int64_t now = QpcNow();
        int64_t vblank = 0, period = 0;
        const bool clock = g_config.vsync != kVSyncOff && CompositorClock(&vblank, &period);
        if (!clock) period = QpcFreq() / DisplayHz();
        int64_t due = next;
        if (!due || now > due + period) due = now;  // the first, or a whole period late
        if (clock) {
            int64_t off = ((due - vblank) % period + period) % period;  // due is off past a vblank
            if (off > period / 2) off -= period;                        // or -off before the next
            due -= off / 8;
        }
        SleepUntilQpc(due);
        next = due + period;
    }
}

}  // namespace gl2d9
