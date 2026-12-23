// Which frames are shown when a game swaps without waiting for the refresh (grBufferSwap(0),
// vsync=off) and the display makes presents wait all the same: Vulkan without an immediate mode
// (DXVK on X11, some Wayland compositors), where DXVK queues the frames, one a refresh, and
// Present waits once the queue is full. The game then ran at the refresh rate. A Voodoo swapped
// at once: only the frames there is room for are presented, one a refresh, the others swapped
// and not shown (their pictures would never have been seen). On a schedule a little faster than
// the refresh, which each wait felt puts back: a frame is then always queued ahead of the
// refresh, and no present waits long. (As dd2d9's PresentPacer.) Times in any one unit; no
// Windows here (tools/san_pixels.sh runs it against such a queue).
#pragma once

#include <algorithm>
#include <cstdint>

namespace gl2d9 {

class SwapPacer {
public:
    bool Waits() const { return waits_; }  // presents were found to wait: Due applies
    void Reset() { *this = SwapPacer(); }

    // Whether a frame swapped now is to be presented; from when on one is.
    bool Due(int64_t now) const { return !waits_ || now >= due_; }
    int64_t DueAt() const { return due_; }

    // A present asked for at `from` whose call returned at `to`, a refresh being `period`. True:
    // from this one on, presents are taken to wait.
    bool Presented(int64_t from, int64_t to, int64_t period) {
        const int64_t took = to - from;
        if (!waits_) {
            // (Added up, less an eighth of a refresh each: a present that takes long now and
            // then isn't it.)
            waited_ = std::max<int64_t>(waited_ + std::min(took, period) - period / 8, 0);
            if (waited_ < 2 * period) return false;
            waits_ = true;
            due_ = to + period;
            return true;
        }
        took_[at_++ % kLast] = took;
        // What a present takes in any case isn't the refresh's: the least the last ones took. Put
        // back by a little more than the rest, so that a wait all of them had goes too.
        const int64_t least = *std::min_element(took_, took_ + std::min(at_, kLast));
        due_ += period - period / 64;
        if (took - least > period / 32) due_ += took - least + period / 32;
        // (Late by more than a refresh: the queue has run dry, and the next frame fills it.)
        due_ = std::max(due_, from);
        return false;
    }

private:
    bool waits_ = false;
    int64_t waited_ = 0;  // before waits_: see Presented
    int64_t due_ = 0;
    static constexpr unsigned kLast = 16;
    int64_t took_[kLast] = {};  // the last presents'
    unsigned at_ = 0;
};

}  // namespace gl2d9
