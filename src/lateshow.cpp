// The front buffer shown a little later than it changed, by a thread of gl2d9's: what a game
// draws straight into it (a Voodoo's display showed that as it was drawn; a present after every
// triangle would wait for the refresh each time), frame buffer writes to it that come within a
// refresh of the last present, and a swapped frame SwapPacer left out, where no other follows.
// The game's next present shows them as well: the thread is for the game that stops there.
#include "renderint.h"

namespace gl2d9 {

namespace {

HANDLE g_wake;             // set when something is to be shown and the thread waits for it
volatile LONG64 g_showAt;  // when (QueryPerformanceCounter; 0: nothing). Written with the lock held
constexpr DWORD kThreadStack = 256 * 1024;

DWORD WINAPI ShowLate(void*) {
    for (;;) {
        WaitForSingleObject(g_wake, INFINITE);
        while (const int64_t at = InterlockedCompareExchange64(&g_showAt, 0, 0)) {
            const int64_t left = at - QpcNow();
            if (left > 0) {
                Sleep(DWORD(left * 1000 / QpcFrequency()) + 1);
                continue;
            }
            Guard l;
            if (g_showAt > QpcNow() || !g_showAt) continue;  // (shown meanwhile, or put off)
            g_showAt = 0;                                    // (whatever comes of it: a minimized window shows nothing)
            try {
                if (g_board.open) RenderRefresh();
            } catch (...) {  // (memory run out: as in a Glide call)
                RenderRecover();
            }
        }
    }
}

}  // namespace

// The thread runs for the rest of the process: the DLL stays loaded once a board was opened (Hook).
void ShowLater(int64_t at) {
    if (g_showAt) return;  // (already to be shown, sooner)
    static bool tried;
    if (!tried) {
        tried = true;
        g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        const HANDLE t =
            g_wake ? CreateThread(nullptr, kThreadStack, ShowLate, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr)
                   : nullptr;
        if (t) {
            // (It may share the game's one processor, cpus=1, with a game that never waits.)
            SetThreadPriority(t, THREAD_PRIORITY_ABOVE_NORMAL);
            CloseHandle(t);
        } else {
            GL_LOG("no thread to show the front buffer later (%lu)", GetLastError());
            if (g_wake) CloseHandle(g_wake);
            g_wake = nullptr;
        }
    }
    if (!g_wake) return;
    InterlockedExchange64(&g_showAt, at);
    SetEvent(g_wake);
}

void ShownNow() { InterlockedExchange64(&g_showAt, 0); }

}  // namespace gl2d9
