// A Glide DLL called by its exports' names (no import library, no header of 3dfx's), whichever of the
// three it is: what the test programs that ask it everything (glideprobe.cpp) and put gl2d9 through
// more than a game does (glidetest.cpp) share. Small cells to draw in, what was drawn read back, and
// the output.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "../src/glidedefs.h"

extern FILE* g_out;
// Into the answers; a line that ends is on the disk at once, whatever comes next.
void P(const char* format, ...) __attribute__((format(printf, 1, 2)));

// Counts the calls and what is written, for whoever watches that it goes on.
extern volatile LONG* g_beat;
extern char* g_lastCall;  // 64 bytes: the call being made, or the last one (null: not wanted)

// Which Glide is asked: glide.dll (21), glide2x.dll (2) or glide3x.dll (3).
extern int g_glide;
inline bool Three() { return g_glide == 3; }
const char* DllName(int glide);
// That DLL loaded. false: there is none. (From grGlideInit on its errors go into the output: 3dfx's own way
// with a fatal one is a message box and the program's end.)
bool Load();

// The DLL's export of that name and argument bytes (_name@bytes, or without its underscore); null: none.
void* Export(const char* name, int bytes);

// CALL(name, args): the export called with DWORD arguments (floats: F(x)), its EAX returned; 0 and a
// note in the output, once, where the DLL hasn't got it.
FxU32 CallExport(const char* name, int n, const FxU32* args);
inline FxU32 F(float f) {
    FxU32 u;
    memcpy(&u, &f, 4);
    return u;
}
template <class T>
inline FxU32 Arg(T v) {
    return FxU32(v);
}
template <class T>
inline FxU32 Arg(T* v) {
    return FxU32(UINT_PTR(v));
}
inline FxU32 Arg(float v) { return F(v); }
template <class... A>
inline FxU32 Call(const char* name, A... a) {
    const FxU32 args[] = {Arg(a)..., 0};
    return CallExport(name, int(sizeof...(a)), args);
}
bool Has(const char* name, int args);

// ---- the screen
constexpr int kW = 640, kH = 480;
extern HWND g_window;  // what grSstWinOpen is given (0: Glide finds or makes one)
// Glide opened at 640x480 (or `res`), two colour buffers and the aux buffer, colours ARGB, the upper
// left the origin, and every state set to something plain (Base). false: not opened, which is said.
// What to give grSstWinOpen: g_window, or where that is 0, for Glide 3, a window made here (3dfx's refuses 0).
FxU32 WindowToOpen();
bool Open(int res = GR_RESOLUTION_640x480, int color = 2, int aux = 1, int format = GR_COLORFORMAT_ARGB,
          int origin = GR_ORIGIN_UPPER_LEFT);
void Close();
void Base();
void Clear(FxU32 color = 0, int alpha = 0, FxU32 depth = 0xFFFF);
void Swap(int interval = 0);

// ---- drawing: Glide 2's vertex for all three (Glide 3's vertex layout says the same places)
GrVertex Vtx(float x, float y);
void Tri(const GrVertex& a, const GrVertex& b, const GrVertex& c);
// The pixels x to x+w, y to y+h; v: what the four corners have beside their places.
void Quad(float x, float y, float w, float h, const GrVertex& v);
void Quad4(float x, float y, float w, float h,
           const GrVertex (&v)[4]);  // upper left, upper right, lower left, lower right
// Cell n of 4x4 pixels, 160 a row.
constexpr int kCell = 4, kCells = kW / kCell, kAllCells = kCells * (kH / kCell);
void Cell(int n, const GrVertex& v);

constexpr int kNone = 0;  // GR_COMBINE_FACTOR_NONE
// The colour the pixels get: a constant one; the iterated one; TMU 0's texel.
void Constant(FxU32 argb);
void Iterated();
void Textured();
void ColorCombine(int fn, int factor, int local, int other, int invert);
void AlphaCombine(int fn, int factor, int local, int other, int invert);
void TexCombine(int tmu, int fn, int factor, int afn, int afactor, int invert, int ainvert);

// A square texture of side 1 << log2 (aspect: Glide 3's, 3 for 8x1 to -3 for 1x8), one level or down to
// 1x1, at `at` in the TMU's memory; texel(level's log2, x, y).
int Lod(int log2);
int Aspect(int log2);
void Texture(int tmu, int log2, int aspect, int format, bool levels, FxU32 at, FxU32 (*texel)(int log2, int x, int y));
GrTexInfo TexInfo(int small, int large, int aspect, int format, void* data);
void Palette(int tmu, const FxU32* entries, bool alpha = false);

// ---- what was drawn
// The buffer in 5-6-5, kW to a row: all of it, or `rows` rows from `y` (reading is slow; the others are
// left as they were).
const FxU16* ReadColor(int buffer = GR_BUFFER_BACKBUFFER, int y = 0, int rows = kH);
const FxU16* ReadDepth(int y = 0, int rows = kH);
const FxU16* ReadCells(int n);  // the rows of the first n cells
const FxU16* ReadDepthCells(int n);
FxU16 At(const FxU16* px, int x, int y);
FxU16 CellAt(const FxU16* px, int n, int dx = 1, int dy = 1);

// ---- the output: words in hex, the same one n times in a row as value*n
void Words(const char* what, const FxU16* v, int n);
void Cells(const char* what, const FxU16* px, int from, int n);  // the pixels of n cells
void Dwords(const char* what, const void* p, int bytes);
unsigned Hash(const void* p, size_t bytes);
float Exp2(float x);  // 2 to the x (without the C library's powf)
int Random(int n);    // 0 to n - 1, the same each time
void Seed(unsigned s);
void Pump(int ms = 0);  // the window messages waiting handled, for that long
extern int g_broken;    // calls that crashed or ended in a fatal error
