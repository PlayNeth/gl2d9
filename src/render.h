// The renderer: what the Voodoo registers describe, drawn with Direct3D 9.
#pragma once
#include "voodoo.h"

namespace gl2d9 {

// A vertex as the Voodoo's triangle setup takes it (screen coordinates, Glide's units).
struct RVtx {
    float x, y;
    float ooz;                      // Z buffer value (0..65535)
    float oow;                      // 1/w (the FBI's)
    float r, g, b, a;               // 0..255
    float sow[2], tow[2], oowt[2];  // per TMU: s/w, t/w (256-texel units) and its 1/w
    float fog;                      // what the fog table is looked up with (1/w, or Glide 3's fog coordinate)
};

// The device and the buffers, at g_board.screenW x screenH (again: another try after one that failed, whose
// refusals are in the log already).
bool RenderOpen(HWND hwnd, bool again = false);
void RenderClose();
bool RenderReady();
// Draws triangles (n vertices, three each), already culled and in drawing order.
void RenderTriangles(const RVtx* v, int n);
// grBufferClear: the draw buffer within the clip window, as the write masks allow.
void RenderClear(FxU32 argb, FxU8 alpha, FxU16 depth);
// grBufferSwap: the back buffer shown. False: nothing could be shown (minimized, the device
// lost or being made again).
bool RenderSwap(int interval);
// Whether the device presents at once and gl2d9 paces the frames to the desktop compositor
// (PaceSwap), not Direct3D 9's vsync. Lock held.
bool RenderPacedByCompositor();
// After a swap whose frame may not have been shown (SwapPacer): whether the GPU is at most a
// couple of milliseconds' frames behind the game, since `start` (QpcNow). False: asked again.
// (Present, which waits for a GPU too far behind, isn't called for those.) Lock held.
bool RenderCaughtUp(int64_t start);
void RenderFlush();  // draws what is batched (before the state or the texture memory changes)
void RenderSetGamma(float gamma);
// The window was moved, resized or activated: its picture redrawn.
void RenderRefresh();

// The texture memory or a table was written: what is batched drawn first, the textures
// looked at again.
void RenderTexturesChanged();

// After a call failed (CallFailed): what it had batched dropped, and memory given back (the
// spare textures, and those not used for a second) for the next call.
void RenderRecover();

// The linear frame buffer. A color buffer (front or back) at the game's resolution as ARGB. Null:
// it can't be read. (The renderer's own copy, there until the next read or draw; so the aux
// buffer's.)
const FxU32* RenderReadBuffer(int buffer);
// The aux buffer as Glide's 16-bit values: the depth buffer's Z or W, or (the alpha
// buffer enabled) the alpha.
const FxU16* RenderReadAux();
// Writes pixels w x h at x, y: argb into the color buffer (null: none), aux into the aux
// buffer (null: none), only where mask is set (null: all). Through the pixel pipeline
// (chroma key, alpha and depth tests, fog, blending; the depth the pixel's or the constant
// one) or directly.
void RenderWritePixels(int buffer, int x, int y, int w, int h, const FxU32* argb, const FxU16* aux, const FxU8* mask,
                       bool pipeline);

}  // namespace gl2d9
