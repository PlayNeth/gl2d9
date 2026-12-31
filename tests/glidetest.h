// What glidetest's files share (glidetest.cpp, glidesoak.cpp, glidebench.cpp).
#pragma once
#include "glidecall.h"
#include "shimcounts.h"

extern int g_fail;
// A PASS or FAIL line; its value.
bool Check(bool ok, const char* format, ...) __attribute__((format(printf, 2, 3)));

// ---- lossshim.dll, where it is the d3d9.dll in use (tests/lossshim.cpp)
bool Shim();
void Lose(int stage);
void Gone(bool gone);
Counts Count();
LONG Live();       // the references to its devices: what is alive on them (0 without the shim)
extern bool g_ex;  // the device is a 9Ex one

// ---- a game's window and its picture
HWND MakeWindow(int w = 640, int h = 480);
double Now();  // seconds

// Glide opened on g_window, and what the picture is made of downloaded: textures of three kinds (one a
// palette's, one with levels), a fog table.
bool OpenGame(int res = GR_RESOLUTION_640x480);
// A frame: `colour` over the screen, and over its upper part each of those things drawn, tested
// against the depth buffer, blended, and written to the frame buffer.
void Draw(FxU32 colour);
void Frame(FxU32 colour);                                       // drawn and swapped
void WriteRegion(int x, int y, int w, int h, const FxU16* px);  // 565 pixels (Glide 2.1 has no such call)
unsigned Picture();                  // the upper part, read back and hashed (after Draw, before the swap)
bool Shown(FxU32 colour, DWORD ms);  // whether the screen shows it within `ms`

extern const FxU32 kColours[6];

void RunSoak(int seconds, const char* only);
void RunBench(int seconds);
