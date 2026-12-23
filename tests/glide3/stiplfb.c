#include <windows.h>
#include <glide.h>
#include <stdio.h>
#include <string.h>
/* Stipple rotate mode and frame buffer writes through the pixel pipeline: the register written, 5
   pixels written (by nothing, by a lock, by grLfbWriteRegion), then a triangle whose top row
   starts at 0,0: its first 32 pixels are the pattern from where the register got to.
   Right: 0 of 32 wrong, three times. */
#define W 640
#define H 480
typedef struct { float x, y; } V;
static const unsigned kPattern = 0xF0E1A53Cu;
int main(void) {
  static FxU16 row[W]; static const char *how[3] = {"nothing", "lock", "region"};
  FxU16 five[5] = {0x07E0, 0x07E0, 0x07E0, 0x07E0, 0x07E0};
  V a = {0, 0}, b = {64, 0}, c = {0, 64}; int f, i, k, wrong;
  grGlideInit(); grSstSelect(0);
  grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  grVertexLayout(GR_PARAM_XY, 0, GR_PARAM_ENABLE);
  grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_NONE, FXFALSE);
  grConstantColorValue(0xFFFFFFFF);
  for (f = 0; f < 100000; f++) {
    for (k = 0; k < 3; k++) {
      grBufferClear(0, 0, 0xFFFF);
      grStippleMode(GR_STIPPLE_ROTATE); grStipplePattern(kPattern);
      if (k == 1) {
        GrLfbInfo_t info; info.size = sizeof(info);
        if (grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXTRUE, &info)) {
          memcpy((char *)info.lfbPtr + 300 * info.strideInBytes + 300 * 2, five, sizeof(five));
          grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
        }
      } else if (k == 2)
        grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 300, 300, GR_LFB_SRC_FMT_565, 5, 1, FXTRUE, 10, five);
      grDrawTriangle(&a, &b, &c);
      grStippleMode(GR_STIPPLE_DISABLE);
      if (f != 3) continue;
      grLfbReadRegion(GR_BUFFER_BACKBUFFER, 0, 0, W, 1, W * 2, row);
      for (wrong = i = 0; i < 32; i++)
        wrong += (row[i] != 0) != ((kPattern >> ((30u - (unsigned)(i + (k ? 5 : 0))) & 31u)) & 1);
      printf("after %s: %d of 32 wrong\n", how[k], wrong); fflush(stdout);
    }
    grBufferSwap(1);
  }
  grGlideShutdown(); return 0;
}
