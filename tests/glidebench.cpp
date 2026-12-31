// glidetest bench: milliseconds a frame of what games do most, each for some seconds, and how much of them
// the game's own thread was at work (gl2d9 and Direct3D 9 on it; the rest is the display adapter's, or
// other threads'). For comparing two builds on one machine (vsync=off in gl2d9.ini; the calls go through
// the DLL's own pointers).
#include "glidetest.h"

namespace {

template <class F>
F Fn(const char* name, int args) {
    return reinterpret_cast<F>(Export(name, args * 4));
}
using TriFn = void(__stdcall*)(const GrVertex*, const GrVertex*, const GrVertex*);
using ConstantFn = void(__stdcall*)(FxU32);
using SourceFn = void(__stdcall*)(int, FxU32, FxU32, GrTexInfo*);
using BlendFn = void(__stdcall*)(int, int, int, int);
TriFn g_tri;
ConstantFn g_constant;
SourceFn g_source;
BlendFn g_blend;
SourceFn g_download;

constexpr int kTextures = 64;
constexpr FxU32 kTextureBytes = 64 * 64 * 2;
FxU16 g_texels[64 * 64];

GrTexInfo Tex64() { return TexInfo(6, 6, 0, GR_TEXFMT_RGB_565, g_texels); }

// `n` quads of a pixel size, `each` before every one.
template <class E>
void Quads(int n, float size, E each) {
    GrVertex v[4];
    for (int i = 0; i < 4; i++) {
        v[i] = Vtx(0, 0);
        v[i].r = 255, v[i].g = float(i * 60), v[i].b = 0;
        v[i].tmuvtx[0].sow = i & 1 ? 256.0f : 0.0f, v[i].tmuvtx[0].tow = i & 2 ? 256.0f : 0.0f;
    }
    for (int q = 0; q < n; q++) {
        const float x = float(q * 37 % 600), y = float(q * 23 % 440);
        for (int i = 0; i < 4; i++) v[i].x = i & 1 ? x + size : x, v[i].y = i & 2 ? y + size : y;
        each(q);
        g_tri(&v[0], &v[1], &v[3]);
        g_tri(&v[0], &v[3], &v[2]);
    }
}
void Nothing(int) {}

double ThreadSeconds() {
    FILETIME made, ended, kernel, user;
    GetThreadTimes(GetCurrentThread(), &made, &ended, &kernel, &user);
    const auto seconds = [](const FILETIME& t) {
        return (double(t.dwHighDateTime) * 4294967296.0 + t.dwLowDateTime) / 1e7;
    };
    return seconds(kernel) + seconds(user);
}

void Empty() {}
void Small() { Quads(2500, 8, Nothing); }  // 5000 triangles of one state
void Large() { Quads(60, 400, Nothing); }
void Tinted() {  // the constant colour changed for each
    Quads(1000, 8, [](int q) { g_constant(0xFF000000u + FxU32(q) * 0x10307); });
}
void Blended() {  // the blending changed for each
    Quads(1000, 8,
          [](int q) { g_blend(q & 1 ? GR_BLEND_SRC_ALPHA : GR_BLEND_ONE, GR_BLEND_ONE, GR_BLEND_ONE, GR_BLEND_ZERO); });
}
void Sourced() {  // the texture changed for each
    GrTexInfo i = Tex64();
    Quads(1000, 8, [&](int q) { g_source(0, FxU32(q % kTextures) * kTextureBytes, 3, &i); });
}
void Downloads() {  // each of 64 textures written and drawn with
    GrTexInfo i = Tex64();
    Quads(kTextures, 32, [&](int q) {
        g_texels[q] = FxU16(g_texels[q] + 1);
        g_download(0, FxU32(q) * kTextureBytes, 3, &i);
        g_source(0, FxU32(q) * kTextureBytes, 3, &i);
    });
}
void Palettes() {  // 32 palettes, each drawn with
    static FxU32 palette[256];
    Quads(32, 32, [](int q) {
        for (int i = 0; i < 256; i++) palette[i] = FxU32(i * 0x10101 + q);
        Palette(0, palette);
    });
}
void Lock(int type, int mode) {
    GrLfbInfo_t lock = {};
    lock.size = sizeof(lock);
    if (!Call("grLfbLock", type, GR_BUFFER_BACKBUFFER, mode, 0, FXFALSE, &lock)) return;
    static char row[640 * 4];
    static int frames;
    frames++;
    const size_t bytes = mode == GR_LFBWRITEMODE_8888 ? 640 * 4 : 640 * 2;
    for (int y = 0; y < 480; y++) {
        char* const p = static_cast<char*>(lock.lfbPtr) + FxU32(y) * lock.strideInBytes;
        if (type == GR_LFB_READ_ONLY) memcpy(row, p, bytes);
        else memset(p, y + frames, bytes);
    }
    Call("grLfbUnlock", type, GR_BUFFER_BACKBUFFER);
}
void Write565() { Lock(GR_LFB_WRITE_ONLY, GR_LFBWRITEMODE_565); }
void Write8888() { Lock(GR_LFB_WRITE_ONLY, GR_LFBWRITEMODE_8888); }
void ReadBack() { Lock(GR_LFB_READ_ONLY, 0); }
void Overlay() {  // a small write among triangles, as a HUD
    static FxU16 px[64 * 32];
    for (int i = 0; i < 8; i++) {
        Quads(20, 8, Nothing);
        WriteRegion(i * 70, 400, 64, 32, px);
    }
}

}  // namespace

void RunBench(int seconds) {
    g_window = MakeWindow();
    if (!Check(OpenGame(), "bench: Glide opened")) return;
    g_tri = Fn<TriFn>("grDrawTriangle", 3);
    g_constant = Fn<ConstantFn>("grConstantColorValue", 1);
    g_source = Fn<SourceFn>("grTexSource", 4);
    g_blend = Fn<BlendFn>("grAlphaBlendFunction", 4);
    g_download = Fn<SourceFn>("grTexDownloadMipMap", 4);
    for (int i = 0; i < 64 * 64; i++) g_texels[i] = FxU16(i * 7);
    static const struct {
        const char* name;
        void (*draw)();
        int state;  // 0: iterated colours, 1: textured, 2: a palette's texture, 3: the constant colour
        bool locks;
        bool whole;  // writes the whole screen itself: no clear first, as a movie
    } kCases[] = {{"empty frames", Empty, 0, false, false},
                  {"5000 small triangles", Small, 1, false, false},
                  {"120 large triangles", Large, 1, false, false},
                  {"1000 colours", Tinted, 3, false, false},
                  {"1000 blendings", Blended, 1, false, false},
                  {"1000 textures set", Sourced, 1, false, false},
                  {"64 textures written", Downloads, 1, false, false},
                  {"32 palettes", Palettes, 2, false, false},
                  {"a 565 screen written", Write565, 0, true, true},
                  {"an 8888 screen written", Write8888, 0, true, true},
                  {"the screen read", ReadBack, 1, true, false},
                  {"8 regions among triangles", Overlay, 1, true, false}};
    GrTexInfo plain = Tex64();
    for (const auto& c : kCases) {
        if (c.locks && g_glide == 21) continue;
        Base();
        for (int i = 0; i < kTextures; i++) g_download(0, FxU32(i) * kTextureBytes, 3, &plain);
        g_source(0, 0, 3, &plain);
        if (c.state == 2) {
            static FxU8 index[64 * 64];
            for (int i = 0; i < 64 * 64; i++) index[i] = FxU8(i);
            GrTexInfo t = TexInfo(6, 6, 0, GR_TEXFMT_P_8, index);
            g_download(0, 0, 3, &t), g_source(0, 0, 3, &t);
        }
        if (c.state == 1 || c.state == 2) Textured();
        else if (c.state == 0) Iterated();
        const auto frame = [&] {
            Pump();
            if (!c.whole) Clear(0x101010);
            c.draw();
            Swap(0);
        };
        for (const double start = Now(); Now() - start < 0.5;) frame();  // (the shaders made, the caches full)
        // (What is still on its way to the display adapter is waited for: a pixel read.)
        const auto drain = [] { ReadColor(GR_BUFFER_FRONTBUFFER, 0, 1); };
        drain();
        const double start = Now(), worked = ThreadSeconds();
        int frames = 0;
        do {
            for (int i = 0; i < 4; i++, frames++) frame();
            drain();
        } while (Now() - start < seconds);
        P("bench: %-26s %8.3f ms a frame, %8.3f of them the game's thread at work (%d frames)\n", c.name,
          (Now() - start) * 1000 / frames, (ThreadSeconds() - worked) * 1000 / frames, frames);
    }
    Close();
    DestroyWindow(g_window);
}
