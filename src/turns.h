// Turns at the lock Glide's entry points and gl2d9's own thread (lateshow.cpp) take. A game drawing
// without a pause leaves it only to take it again a moment later, before a thread waiting for it has
// woken: Windows gives it to whoever comes first. So those who wait say so, and the others let them in
// before they take the lock again: gl2d9's own thread at once, another of the game's once it has
// waited for a millisecond (sooner, and the two would do little but take turns). (As dd2d9's.)
#pragma once

#include <windows.h>

namespace gl2d9 {

class Turns {
public:
    void Enter(CRITICAL_SECTION* cs) {
        if (waiting_ && !Mine(cs)) GiveWay();
        if (!TryEnterCriticalSection(cs)) Wait(cs);
    }
    void EnterAsPresenter(CRITICAL_SECTION* cs);

private:
    static bool Mine(const CRITICAL_SECTION* cs) {
        return cs->RecursionCount > 0 && cs->OwningThread == reinterpret_cast<HANDLE>(ULONG_PTR(GetCurrentThreadId()));
    }
    void GiveWay();
    void Wait(CRITICAL_SECTION* cs);
    volatile LONG waiting_ = 0;    // threads waiting for the lock, the presenter among them
    volatile LONG games_ = 0;      // those of the game
    volatile LONG presenter_ = 0;  // 1: the presenter waits
    volatile LONG since_ = 0;      // since when a game's thread has waited (Microseconds)
    volatile LONG misses_ = 0;     // how often it was given way to and didn't come
};

}  // namespace gl2d9
