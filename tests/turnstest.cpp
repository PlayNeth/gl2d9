// The turns threads take at gl2d9's lock (src/turns.h): one thread that holds it and leaves it without a
// pause, beside another that wants it now and then, or the presenter. How long the other waits, with a
// plain critical section and with the turns. (As dd2d9's locktest.)
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "../src/turns.h"

using gl2d9::Turns;

namespace shared {  // (shared/clock.cpp's, which brings the log and the settings with it)
int64_t QpcNow() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
int64_t QpcFreq() {
    static const int64_t freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    return freq;
}
}  // namespace shared

namespace {

enum Way { kPlain, kGame, kPresenter };

CRITICAL_SECTION g_cs;
Turns g_turns;
Way g_way;
volatile LONG g_stop, g_hotTurns;
int g_holdUs;
std::vector<int> g_waits;  // of the other thread, in microseconds

long long Now() { return shared::QpcNow() * 1000 / (shared::QpcFreq() / 1000); }

void Spin(int us) {
    const long long end = Now() + us;
    while (Now() < end) YieldProcessor();
}

DWORD WINAPI Hot(void*) {
    while (!g_stop) {
        if (g_way == kPlain) EnterCriticalSection(&g_cs);
        else g_turns.Enter(&g_cs);
        Spin(g_holdUs);
        g_hotTurns = g_hotTurns + 1;
        LeaveCriticalSection(&g_cs);
    }
    return 0;
}

DWORD WINAPI Other(void*) {
    while (!g_stop) {
        const long long start = Now();
        if (g_way == kPlain) EnterCriticalSection(&g_cs);
        else if (g_way == kPresenter) g_turns.EnterAsPresenter(&g_cs);
        else g_turns.Enter(&g_cs);
        g_waits.push_back(int(Now() - start));
        Spin(5);
        LeaveCriticalSection(&g_cs);
        Spin(20);
    }
    return 0;
}

}  // namespace

int main() {
    int bad = 0;
    InitializeCriticalSection(&g_cs);
    static const char* const kNames[] = {"a critical section", "turns, a game's thread", "turns, the presenter"};
    for (int hold : {20, 200, 1000}) {
        for (Way way : {kPlain, kGame, kPresenter}) {
            g_way = way;
            g_holdUs = hold;
            g_stop = g_hotTurns = 0;
            g_waits.clear();
            const HANDLE threads[2] = {CreateThread(nullptr, 0, Hot, nullptr, 0, nullptr),
                                       CreateThread(nullptr, 0, Other, nullptr, 0, nullptr)};
            Sleep(1000);
            g_stop = 1;
            WaitForMultipleObjects(2, threads, TRUE, 20000);
            for (HANDLE t : threads) CloseHandle(t);
            std::sort(g_waits.begin(), g_waits.end());
            const size_t n = g_waits.size();
            // (The time it waits is a few milliseconds at most; how often it comes, on a busy machine too, is
            // the steadier measure.)
            const bool ok = way == kPlain || n >= 100;
            bad += !ok;
            printf(
                "%s held for %4d us, %-22s: %6ld times a second, the other %6u, waiting %d us (99%%: %d, at most %d)\n",
                way == kPlain ? "    "
                : ok          ? "PASS"
                              : "FAIL",
                hold, kNames[way], long(g_hotTurns), unsigned(n), n ? g_waits[n / 2] : -1,
                n ? g_waits[n * 99 / 100] : -1, n ? g_waits[n - 1] : -1);
            fflush(stdout);
        }
    }
    printf("== %d failure(s)\n", bad);
    return bad != 0;
}
