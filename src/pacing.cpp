// When frames are presented: fpslimit=, the swap interval, and vsync under the desktop compositor.
#include "common.h"

#include <dwmapi.h>

namespace gl2d9 {

int64_t QpcNow() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
int64_t QpcFrequency() {
    static const int64_t frequency = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    return frequency;
}

// Sleeps until QueryPerformanceCounter reaches `target`: a high-resolution waitable timer
// (Windows 10 1803 and later) for all but the last half millisecond, which is spun; without
// one, Sleep for all but the last ~1.5 ms. (Spinning the last 2 ms on Sleep(0) cost the game
// its only core with cpus=1.)
void SleepUntilQpc(int64_t target) {
    // One high-resolution timer per thread, closed with the thread. Without one (Windows
    // before 10 1803): Sleep, with the system's timer at 1 ms (asked once: at the default
    // 15.6 ms a Sleep(15) took 31 ms, and fpslimit=60 gave an erratic 32-64 fps).
    struct ThreadTimer {
        HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        ~ThreadTimer() {
            if (h) CloseHandle(h);
        }
    };
    thread_local ThreadTimer threadTimer;
    HANDLE timer = threadTimer.h;
    // (winmm.dll loaded only then: linked, it was loaded into every game.)
    static LONG periodSet;
    auto finePeriod = [] {
        if (InterlockedExchange(&periodSet, 1)) return;
        if (auto begin = Proc<UINT(WINAPI*)(UINT)>(LoadLibraryW(L"winmm.dll"), "timeBeginPeriod")) begin(1);
    };
    if (!timer) finePeriod();
    for (;;) {
        const int64_t left = target - QpcNow();
        if (left <= 0) return;
        const double ms = double(left) * 1000.0 / double(QpcFrequency());
        if (timer && ms > 0.6) {
            LARGE_INTEGER due;
            due.QuadPart = -int64_t((ms - 0.5) * 10000.0);  // relative, in 100 ns
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer, INFINITE);
                continue;
            }
            // (Refused: Sleep from here on, not a busy wait for the rest.)
            timer = nullptr;
            finePeriod();
        }
        if (!timer && ms > 2.0) Sleep(DWORD(ms - 1.5));
        // The last half millisecond: the processor offered to the process's other threads
        // meanwhile (with cpus=1 they share the game's one: its sound, a renderer's thread).
        else if (!SwitchToThread()) YieldProcessor();
    }
}

// ---------------------------------------------------------------- fpslimit= (dd2d9's)

// fpslimit=N: frames spaced 1/N s apart. A frame later than a whole period starts the
// count again (no burst of frames to catch up).
void LimitFrame() {
    if (g_config.fpsLimit <= 0) return;
    static int64_t next;
    const int64_t period = QpcFrequency() / g_config.fpsLimit;
    const int64_t now = QpcNow();
    if (!next || now > next + period) next = now;
    SleepUntilQpc(next);
    next += period;
}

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
    const int64_t period = QpcFrequency() * interval / hz;
    const int64_t now = QpcNow();
    // (Less a tenth of a refresh: the swap's own wait for the refresh lines it up.)
    if (!next || now > next + period) next = now;
    SleepUntilQpc(next - QpcFrequency() / (10 * int64_t(hz)));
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
namespace {
using DwmTimingFn = HRESULT(WINAPI*)(HWND, DWM_TIMING_INFO*);
using DwmEnabledFn = HRESULT(WINAPI*)(BOOL*);
struct Dwm {
    DwmTimingFn timing = nullptr;
    DwmEnabledFn enabled = nullptr;
};
const Dwm& DwmFunctions() {
    static const Dwm dwm = [] {
        Dwm r;
        if (g_config.vsync == kVSyncOff) return r;
        if (OnWine()) return r;
        const HMODULE m = LoadSystemDll(L"dwmapi.dll");
        r.enabled = Proc<DwmEnabledFn>(m, "DwmIsCompositionEnabled");
        r.timing = Proc<DwmTimingFn>(m, "DwmGetCompositionTimingInfo");
        if (!r.enabled || !r.timing) r = Dwm();
        return r;
    }();
    return dwm;
}

// The compositor's clock: QueryPerformanceCounter's value at the last vblank, and the refresh
// period in its units. False with vsync=off, under Wine, while composition is off, or when
// the compositor won't tell.
bool CompositorClock(int64_t* vblank, int64_t* period) {
    const Dwm& dwm = DwmFunctions();
    if (!dwm.timing) return false;
    DWM_TIMING_INFO t = {};
    t.cbSize = sizeof(t);
    // (nullptr: the whole desktop's timing, as Windows 8.1 and later require; fails while
    // composition is off)
    if (FAILED(dwm.timing(nullptr, &t)) || !t.qpcRefreshPeriod || !t.qpcVBlank) return false;
    *vblank = int64_t(t.qpcVBlank);
    *period = int64_t(t.qpcRefreshPeriod);
    return true;
}
}  // namespace

bool CompositorPaced() {
    if (g_config.vsync == kVSyncOff) return false;
    const Dwm& dwm = DwmFunctions();
    BOOL on = FALSE;
    const bool paced = dwm.enabled && SUCCEEDED(dwm.enabled(&on)) && on;
    static volatile LONG logged = -1;  // what the log said last (-1: nothing yet)
    if (InterlockedExchange(&logged, paced) != LONG(paced))
        GL_LOG(paced ? "vsync: frames paced by gl2d9 to the desktop compositor's refresh"
                     : "vsync: Direct3D 9's (Wine, or no desktop compositor)");
    return paced;
}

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
        const bool clock = CompositorClock(&vblank, &period);
        if (!clock) period = QpcFrequency() / DisplayHz();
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
