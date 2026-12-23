#include <windows.h>
#include <glide.h>
#include <stdio.h>
/* Drawing straight to the front buffer, no swap after it: a Voodoo's display showed it as it was
   drawn. A triangle, a clear and 200 frame buffer writes of a pixel, each looked for on the
   screen half a second later; the writes mustn't each wait for the display's refresh.
   Right: a blue triangle, a green clear and a white line on the screen; the writes in under a second. */
#define W 640
#define H 480
typedef struct { float x, y; } V;
static COLORREF Screen(void) {  /* the middle of the screen */
  HDC dc; COLORREF c; MSG m; DWORD t = GetTickCount();
  while (GetTickCount() - t < 500) {
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    Sleep(5);
  }
  dc = GetDC(NULL); c = GetPixel(dc, GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2);
  ReleaseDC(NULL, dc); return c;
}
static const char *Is(COLORREF c, int r, int g, int b) {
  return (GetRValue(c) > 128) == r && (GetGValue(c) > 128) == g && (GetBValue(c) > 128) == b ? "shown" : "not shown";
}
int main(void) {
  V a = {0, 0}, b = {2 * W, 0}, c = {0, 2 * H}; int i; DWORD t; FxU16 white = 0xFFFF;
  grGlideInit(); grSstSelect(0);
  grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
  grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_NONE, FXFALSE);
  for (i = 0; i < 10; i++) { grBufferClear(0xFFFF0000, 0, 0xFFFF); grBufferSwap(1); }
  printf("swapped red: %s\n", Is(Screen(), 1, 0, 0)); fflush(stdout);
  grRenderBuffer(GR_BUFFER_FRONTBUFFER);
  grConstantColorValue(0xFF0000FF); grDrawTriangle(&a, &b, &c);
  printf("triangle: %s\n", Is(Screen(), 0, 0, 1)); fflush(stdout);
  grBufferClear(0xFF00FF00, 0, 0xFFFF);
  printf("clear: %s\n", Is(Screen(), 0, 1, 0)); fflush(stdout);
  t = GetTickCount();
  for (i = 0; i < 200; i++) grLfbWriteRegion(GR_BUFFER_FRONTBUFFER, W / 2 - 100 + i, H / 2, GR_LFB_SRC_FMT_565, 1, 1, FXFALSE, 2, &white);
  t = GetTickCount() - t;
  printf("writes: %s, %s\n", Is(Screen(), 1, 1, 1), t < 1000 ? "at once" : "a refresh each"); fflush(stdout);
  fprintf(stderr, "%lu ms\n", t);
  Sleep(20000);
  grGlideShutdown(); return 0;
}
