// The linear frame buffer's pixel formats (GR_LFBWRITEMODE_*), a row at a time, to and from the
// ARGB and 16-bit depth the renderer takes. Free of Windows and of the rest of gl2d9, so that
// tests/pixels.cpp can check them natively.
#pragma once
#include <cstddef>

#include "glidedefs.h"

namespace gl2d9 {

// Bytes a pixel of a write mode takes.
int PixelBytes(int mode);
// The write modes with a depth value in the upper 16 bits.
bool HasDepth(int mode);

// A row of n pixels of a color format as ARGB, and its depth values where it has them and `depth`
// isn't null. lanes: grLfbWriteColorFormat's order of the channels (ARGB, ABGR, RGBA, BGRA).
// constantAlpha: grLfbConstantAlpha's, for the formats without alpha (what the pixel pipeline
// tests and blends with).
void RowToArgb(int mode, int lanes, FxU32 constantAlpha, const void* row, FxU32* argb, FxU16* depth, size_t n);
// And back: a row of the format from ARGB and depth (null: 0).
void RowFromArgb(int mode, int lanes, const FxU32* argb, const FxU16* depth, void* row, size_t n);

}  // namespace gl2d9
