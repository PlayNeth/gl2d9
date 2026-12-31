// Turns at gl2d9's lock: see turns.h.
#include "turns.h"

#include "common.h"

namespace gl2d9 {

namespace {
// Wraps after 71 minutes: for differences.
LONG Microseconds() {
    const int64_t now = QpcNow(), freq = QpcFreq();
    return LONG(uint32_t(now / freq * 1000000 + now % freq * 1000000 / freq));
}
}  // namespace

void Turns::EnterAsPresenter(CRITICAL_SECTION* cs) {
    if (TryEnterCriticalSection(cs)) return;
    InterlockedExchange(&presenter_, 1);
    InterlockedIncrement(&waiting_);
    EnterCriticalSection(cs);
    InterlockedDecrement(&waiting_);
    InterlockedExchange(&presenter_, 0);
}

void Turns::Wait(CRITICAL_SECTION* cs) {
    const LONG start = Microseconds();
    if (InterlockedIncrement(&games_) == 1) InterlockedExchange(&since_, start);
    InterlockedIncrement(&waiting_);
    EnterCriticalSection(cs);
    InterlockedDecrement(&waiting_);
    InterlockedDecrement(&games_);
    misses_ = 0;
    // The one who waited longest is in: for those who still wait the time starts now. (Another,
    // who came later, leaves it as it is.)
    if (LONG(uint32_t(start) - uint32_t(since_)) <= 0) InterlockedExchange(&since_, Microseconds());
}

void Turns::GiveWay() {
    const LONG start = Microseconds(), since = since_;
    const bool presenter = presenter_ != 0;
    if (!presenter && !games_) return;
    if (!presenter && LONG(uint32_t(start) - uint32_t(since)) < 1000) return;
    // For a millisecond at most, whatever became of the one who waits.
    while (presenter ? presenter_ != 0 : games_ && since_ == since) {
        if (LONG(uint32_t(Microseconds()) - uint32_t(start)) >= 1000) {
            // Nobody came: no processor free for it yet, or a third thread has the lock. Tried again
            // in 10 ms; time after time, a thread ended as it waited (TerminateThread): once a second.
            if (presenter) return;
            const LONG misses = InterlockedIncrement(&misses_);
            InterlockedCompareExchange(&since_, LONG(uint32_t(start) + (misses < 10 ? 10000u : 1000000u)), since);
            return;
        }
        if (!SwitchToThread()) YieldProcessor();
    }
}

}  // namespace gl2d9
