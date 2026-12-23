// See lfbformat.h.
#include "lfbformat.h"

#include <algorithm>
#include <cstring>

#include "pixconv.h"

namespace gl2d9 {

namespace {

constexpr size_t kPart = 256;  // pixels converted at a time through a row of 16-bit ones on the stack

// The 16-bit formats with five bits a channel: in the RGBA and BGRA lanes their alpha (or
// unused) bit is the lowest instead of the highest (5551, as MAME's Voodoo has it).
bool Is555(int mode) {
    return mode == GR_LFBWRITEMODE_555 || mode == GR_LFBWRITEMODE_555_DEPTH || mode == GR_LFBWRITEMODE_1555 ||
           mode == GR_LFBWRITEMODE_1555_DEPTH;
}
bool Is1555(int mode) { return mode == GR_LFBWRITEMODE_1555 || mode == GR_LFBWRITEMODE_1555_DEPTH; }
bool Is32(int mode) { return mode == GR_LFBWRITEMODE_888 || mode == GR_LFBWRITEMODE_8888; }
bool RedBlueSwapped(int lanes) { return lanes == 1 || lanes == 3; }

// A 32-bit pixel's channels put in ARGB order, or ARGB in theirs.
void FromLanes(int lanes, const void* in, FxU32* out, size_t n) {
    switch (lanes) {
    case 1: pix::RowSwapRedBlue(in, out, n); break;
    case 2: pix::RowRotate(in, out, n, 24); break;  // RGBA
    case 3: pix::RowSwapBytes(in, out, n); break;   // BGRA
    default: memcpy(out, in, n * 4); break;
    }
}
void ToLanes(int lanes, const FxU32* in, void* out, size_t n) {
    switch (lanes) {
    case 1: pix::RowSwapRedBlue(in, out, n); break;
    case 2: pix::RowRotate(in, out, n, 8); break;
    case 3: pix::RowSwapBytes(in, out, n); break;
    default: memcpy(out, in, n * 4); break;
    }
}

}  // namespace

int PixelBytes(int mode) { return Is32(mode) || HasDepth(mode) ? 4 : 2; }

bool HasDepth(int mode) { return mode >= GR_LFBWRITEMODE_565_DEPTH && mode <= GR_LFBWRITEMODE_1555_DEPTH; }

void RowToArgb(int mode, int lanes, FxU32 constantAlpha, const void* row, FxU32* argb, FxU16* depth, size_t n) {
    if (Is32(mode)) {
        FromLanes(lanes, row, argb, n);
        if (mode == GR_LFBWRITEMODE_888) pix::RowSetAlpha(argb, n, constantAlpha);
        return;
    }
    const bool wide = HasDepth(mode), five = Is555(mode);
    const auto* in = static_cast<const FxU8*>(row);
    FxU16 part[kPart];
    for (size_t at = 0; at < n; at += kPart) {
        const size_t m = std::min(kPart, n - at);
        if (wide) {
            pix::RowSplit(in + at * 4, part, depth ? depth + at : nullptr, m);
        } else {
            memcpy(part, in + at * 2, m * 2);
        }
        if (five) {
            if (lanes >= 2) pix::RowRotate16(part, m, 15);  // 5551 to 1555
            pix::Row1555(part, argb + at, m);
        } else {
            pix::Row565(part, argb + at, m);
        }
    }
    if (!Is1555(mode)) pix::RowSetAlpha(argb, n, constantAlpha);
    if (RedBlueSwapped(lanes)) pix::RowSwapRedBlue(argb, argb, n);
}

void RowFromArgb(int mode, int lanes, const FxU32* argb, const FxU16* depth, void* row, size_t n) {
    if (Is32(mode)) {
        ToLanes(lanes, argb, row, n);
        return;
    }
    auto* out = static_cast<FxU8*>(row);
    FxU32 swapped[kPart];
    FxU16 part[kPart];
    for (size_t at = 0; at < n; at += kPart) {
        const size_t m = std::min(kPart, n - at);
        const FxU32* in = argb + at;
        if (RedBlueSwapped(lanes)) {
            pix::RowSwapRedBlue(in, swapped, m);
            in = swapped;
        }
        if (Is555(mode)) {
            pix::RowTo555(in, part, m, Is1555(mode) ? 0x8000 : 0);
            if (lanes >= 2) pix::RowRotate16(part, m, 1);  // 1555 to 5551
        } else {
            pix::RowTo565(in, part, m);
        }
        if (HasDepth(mode)) pix::RowJoin(part, depth ? depth + at : nullptr, out + at * 4, m);
        else memcpy(out + at * 2, part, m * 2);
    }
}

}  // namespace gl2d9
