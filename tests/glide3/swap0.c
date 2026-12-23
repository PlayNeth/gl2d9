#include <windows.h>
#include <glide.h>
#include <stdio.h>
/* grBufferSwap(0): a Voodoo swapped at once, whatever the display. Triangles and swaps for three
   seconds, once it has settled; then a last frame, which must be the one on the screen.
   Right: more frames than the display's refreshes (with a display that makes presents wait too:
   dd2d9's dfshim.dll as d3d9.dll, DFSHIM=fifo, d3d9=game); the last frame shown. */
typedef struct { float x, y; } V;
static void Frame(FxU32 colour) {
  V a = {0, 0}, b = {1280, 0}, c = {0, 960};
  grBufferClear(0, 0, 0xFFFF); grConstantColorValue(colour); grDrawTriangle(&a, &b, &c); grBufferSwap(0);
}
int main(void) {
  int n = 0, shown = 0, k; DWORD t; MSG m; HDC dc; COLORREF c;
  grGlideInit(); grSstSelect(0);
  grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
  grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_NONE, FXFALSE);
  for (t = GetTickCount(); GetTickCount() - t < 1500;) Frame(0xFFFF0000);
  for (t = GetTickCount(); GetTickCount() - t < 3000; n++) Frame(0xFFFF0000);
  printf("frames: %s\n", n > 3 * 90 ? "more than the display's" : "held"); fflush(stdout);
  for (k = 0; k < 8; k++) {
    int j; COLORREF want = k & 1 ? 0xFF0000 : 0x00FF00;
    for (j = 0; j < 5 + k; j++) Frame(0xFFFF0000);
    Frame(k & 1 ? 0xFF0000FF : 0xFF00FF00);
    for (t = GetTickCount(); GetTickCount() - t < 200; Sleep(5)) while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
    dc = GetDC(NULL); c = GetPixel(dc, GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2); ReleaseDC(NULL, dc);
    shown += c == want;
  }
  printf("last frame shown: %d of 8\n", shown); fflush(stdout);
  fprintf(stderr, "%d frames a second\n", n / 3);
  Sleep(20000);
  grGlideShutdown(); return 0;
}
