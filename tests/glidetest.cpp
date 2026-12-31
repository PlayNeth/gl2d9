// glidetest: what Wine alone doesn't put gl2d9 through, what a game's threads do to it, and how fast it
// is. (As dd2d9's losstest and ddbench.) It calls the DLL by its exports' names, any of the three.
//
//   glidetest <2|3|21> loss       lost Direct3D 9 devices. Needs lossshim.dll beside it as d3d9.dll (with
//                                 d3d9=game in gl2d9.ini and Wine's d3d9=n,b): the picture comes back, by
//                                 one reset (Direct3D 9) or one device made anew (9Ex), whichever of the
//                                 game's threads draws; and after a driver's restart, no device to be had
//                                 for a while.
//   glidetest <2|3|21> threads    a game drawing without a pause on one thread, its window's messages
//                                 handled on another, and a third that reads the frame buffer: each gets
//                                 its turn.
//   glidetest <2|3|21> reads      frame buffer writes, triangles, clears and swaps in any order: every read
//                                 is what the buffers hold.
//   glidetest <2|3|21> resize     the window resized, minimized and restored while the game draws
//                                 (display=window).
//   glidetest <2|3|21> focus [w]  another program comes in front and goes: the desktop's mode back, the
//                                 game minimized first, and the picture back with it. With display=switch
//                                 the width of the game's mode is given: skipped where the display hasn't
//                                 it. Windows only (Wine without a window manager has nobody to do it).
//   glidetest <2|3|21> soak [s [case]]   the same things done over and over (frames, textures, frame buffer
//                                 locks, Glide opened and closed, resolutions, sizes, lost devices): the
//                                 program's memory, handles and Direct3D 9 objects level off (glidesoak.cpp).
//   glidetest <2|3|21> bench [s]  milliseconds a frame of what games do most (glidebench.cpp).
//
// Prints PASS, FAIL and SKIP lines and how many failed; tools/runtests.sh and tests/wintests.cpp run them.
#include "glidetest.h"

#include <algorithm>
#include <cstdarg>

int g_fail;
bool g_ex;

const FxU32 kColours[6] = {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFF00FFFF, 0xFFFF00FF};

bool Check(bool ok, const char* format, ...) {
    char line[1024];
    va_list a;
    va_start(a, format);
    vsnprintf(line, sizeof(line), format, a);
    va_end(a);
    P("%s %s\n", ok ? "PASS" : "FAIL", line);
    g_fail += !ok;
    return ok;
}

// ---------------------------------------------------------------- lossshim.dll

namespace {
struct ShimCalls {
    void(WINAPI* lose)(int);
    void(WINAPI* gone)(int);
    void(WINAPI* counts)(void*);
    LONG(WINAPI* live)();
} g_shim;
template <class F>
void Get(HMODULE m, const char* name, F* f) {
    *f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
}
}  // namespace

bool Shim() {
    if (!g_shim.lose)
        if (const HMODULE m = GetModuleHandleA("d3d9.dll")) {
            Get(m, "ShimLose", &g_shim.lose), Get(m, "ShimGone", &g_shim.gone);
            Get(m, "ShimCounts", &g_shim.counts), Get(m, "ShimLive", &g_shim.live);
        }
    return g_shim.lose != nullptr;
}
void Lose(int stage) { g_shim.lose(stage); }
void Gone(bool gone) { g_shim.gone(gone); }
Counts Count() {
    Counts c = {};
    if (Shim()) g_shim.counts(&c);
    return c;
}
LONG Live() { return Shim() ? g_shim.live() : 0; }

// ---------------------------------------------------------------- the window and the picture

namespace {
// What the window was told, in order: minimized ('m'), a display mode ('d' and its width), in front
// ('a'), not in front ('i').
char g_told[256];
void Tell(const char* what) {
    if (strlen(g_told) + strlen(what) + 2 < sizeof(g_told)) strcat(g_told, *g_told ? " " : ""), strcat(g_told, what);
}
LRESULT CALLBACK GameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    char what[24];
    if (m == WM_SIZE && w == SIZE_MINIMIZED) Tell("minimized");
    if (m == WM_ACTIVATEAPP) Tell(w ? "front" : "away");
    if (m == WM_DISPLAYCHANGE) snprintf(what, sizeof(what), "mode%d", LOWORD(l)), Tell(what);
    return DefWindowProcA(h, m, w, l);
}
}  // namespace

HWND MakeWindow(int w, int h) {
    static bool made;
    WNDCLASSA c = {};
    c.lpfnWndProc = GameProc;
    c.hInstance = GetModuleHandleA(nullptr);
    c.lpszClassName = "glidetest";
    c.hCursor = LoadCursorA(nullptr, reinterpret_cast<LPCSTR>(IDC_ARROW));
    if (!made) made = RegisterClassA(&c) != 0;
    RECT r = {0, 0, w, h};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    const HWND window = CreateWindowA("glidetest", "glidetest", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20,
                                      r.right - r.left, r.bottom - r.top, nullptr, nullptr, c.hInstance, nullptr);
    SetForegroundWindow(window);
    return window;
}

double Now() {
    LARGE_INTEGER t, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / double(f.QuadPart);
}

namespace {
constexpr int kPictureRows = 64;
constexpr FxU32 kPlain = 0, kPaletted = 0x10000, kLevels = 0x20000;  // the textures' places

FxU32 Checks(int, int x, int y) { return FxU32((x << 11 & 0xF800) | (y << 5 & 0x7E0) | ((x ^ y) & 31)); }
FxU32 Index(int, int x, int y) { return FxU32(x * 7 + y * 13) & 0xFF; }
FxU32 LevelColour(int log2, int, int) { return FxU32(0x1111 * (log2 + 3)); }

void Source(FxU32 at, int log2, int format, bool levels) {
    static FxU16 none[4];
    GrTexInfo i = TexInfo(levels ? 0 : log2, log2, 0, format, none);
    Call("grTexSource", 0, at, GR_MIPMAPLEVELMASK_BOTH, &i);
}
}  // namespace

bool OpenGame(int res) {
    if (!Open(res)) return false;
    Texture(0, 6, 0, GR_TEXFMT_RGB_565, false, kPlain, Checks);
    Texture(0, 6, 0, GR_TEXFMT_P_8, false, kPaletted, Index);
    Texture(0, 7, 0, GR_TEXFMT_ARGB_4444, true, kLevels, LevelColour);
    static FxU32 palette[256];
    for (int i = 0; i < 256; i++) palette[i] = FxU32(i * 0x10305);
    Palette(0, palette);
    static FxU8 fog[GR_FOG_TABLE_SIZE];
    for (int i = 0; i < GR_FOG_TABLE_SIZE; i++) fog[i] = FxU8(i * 4);
    Call("grFogTable", fog);
    Call("grFogColorValue", 0x00FF8000);
    // (The device's kind: only gl2d9's log says it. lossshim.dll counts them.)
    g_ex = Shim() && Count().devicesEx > 0;
    return true;
}

void Draw(FxU32 colour) {
    Base();
    Call("grFogColorValue", 0x00FF8000);
    Clear(colour & 0xFFFFFF);
    GrVertex v[4];
    for (GrVertex& c : v) c = Vtx(0, 0);
    const auto corners = [&](float s, float t, float oow) {
        for (int i = 0; i < 4; i++) {
            const float w = i & 1 ? oow : 1.0f;
            v[i].r = i & 1 ? 255.0f : 0.0f, v[i].g = i & 2 ? 255.0f : 0.0f, v[i].b = 128.0f;
            v[i].oow = v[i].tmuvtx[0].oow = w;
            v[i].tmuvtx[0].sow = (i & 1 ? s : 0) * w, v[i].tmuvtx[0].tow = (i & 2 ? t : 0) * w;
        }
    };
    // Textures: plain, bilinear and in perspective, a palette's, levels.
    Textured();
    corners(256, 256, 1);
    Source(kPlain, 6, GR_TEXFMT_RGB_565, false), Quad4(0, 0, 64, 64, v);
    corners(512, 256, 0.25f);
    Call("grTexFilterMode", 0, GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR), Quad4(64, 0, 64, 64, v);
    Call("grTexFilterMode", 0, GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED);
    corners(256, 256, 1);
    Source(kPaletted, 6, GR_TEXFMT_P_8, false), Quad4(128, 0, 64, 64, v);
    corners(2048, 512, 1);
    Source(kLevels, 7, GR_TEXFMT_ARGB_4444, true);
    Call("grTexMipMapMode", 0, GR_MIPMAP_NEAREST, FXFALSE), Quad4(192, 0, 64, 64, v);
    Call("grTexMipMapMode", 0, GR_MIPMAP_DISABLE, FXFALSE);
    // Fog by its table.
    Iterated();
    corners(0, 0, 0.001f);
    Call("grFogMode", Three() ? G3_FOG_WITH_TABLE_ON_Q : GR_FOG_WITH_TABLE), Quad4(256, 0, 64, 64, v);
    Call("grFogMode", GR_FOG_DISABLE);
    // The depth buffer: a near one, then a far one across it that shows beside it only.
    corners(0, 0, 1);
    Call("grDepthBufferMode", GR_DEPTHBUFFER_ZBUFFER), Call("grDepthBufferFunction", GR_CMP_LESS);
    Call("grDepthMask", FXTRUE);
    for (GrVertex& c : v) c.ooz = 0x2000;
    Quad4(320, 0, 32, 64, v);
    for (GrVertex& c : v) c.ooz = 0x4000;
    Quad4(320, 16, 64, 32, v);
    Call("grDepthMask", FXFALSE), Call("grDepthBufferMode", GR_DEPTHBUFFER_DISABLE);
    // Blended over it, and written to the frame buffer.
    for (GrVertex& c : v) c.a = 128;
    Call("grAlphaBlendFunction", GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ONE, GR_BLEND_ZERO);
    Quad4(300, 8, 60, 16, v);
    Call("grAlphaBlendFunction", GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ONE, GR_BLEND_ZERO);
    static FxU16 px[32 * 32];
    for (int i = 0; i < 32 * 32; i++) px[i] = FxU16(i * 61);
    WriteRegion(400, 8, 32, 32, px);
}

void WriteRegion(int x, int y, int w, int h, const FxU16* px) {
    if (Three()) Call("grLfbWriteRegion", GR_BUFFER_BACKBUFFER, x, y, 0 /* 565 */, w, h, FXFALSE, w * 2, px);
    else if (g_glide == 2) Call("grLfbWriteRegion", GR_BUFFER_BACKBUFFER, x, y, 0, w, h, w * 2, px);
}

void Frame(FxU32 colour) {
    Draw(colour);
    Swap(0);
}

unsigned Picture() { return Hash(ReadColor(GR_BUFFER_BACKBUFFER, 0, kPictureRows), size_t(kPictureRows) * kW * 2); }

bool Shown(FxU32 colour, DWORD ms) {
    const COLORREF want = RGB(colour >> 16 & 0xFF, colour >> 8 & 0xFF, colour & 0xFF);
    const DWORD start = GetTickCount();
    do {
        RECT r = {};
        GetClientRect(g_window, &r);
        POINT p = {r.right / 2, r.bottom / 2};
        ClientToScreen(g_window, &p);
        const HDC dc = GetDC(nullptr);
        const COLORREF c = GetPixel(dc, p.x, p.y);
        ReleaseDC(nullptr, dc);
        if (c == want) return true;
        Pump();
        Sleep(5);
    } while (GetTickCount() - start < ms);
    return false;
}

// ---------------------------------------------------------------- lost devices

namespace {

unsigned g_right;  // the picture as it was first

// Frames until one reads back right and shows (at most `most`), or -1.
int FramesUntilRight(int most) {
    for (int i = 1; i <= most; i++) {
        Pump();
        const FxU32 colour = kColours[i % 6];
        Draw(colour);
        // (Its colour is in the picture's gaps: the frame's own is the one to compare.)
        const bool same = i % 6 == 0 && Picture() == g_right;
        Swap(0);
        if (same && Shown(colour, 200)) return i;
    }
    return -1;
}

bool FirstPicture() {
    if (!OpenGame()) return Check(false, "Glide opened");
    for (int i = 0; i < 12; i++) Frame(kColours[i % 6]), Pump();
    Draw(kColours[0]);
    g_right = Picture();
    Swap(0);
    int different = 0;
    const FxU16* const px = ReadColor(GR_BUFFER_FRONTBUFFER, 0, kPictureRows);
    for (int x = 0; x < 448; x += 8) different += At(px, x + 3, 20) != At(px, 500, 20);
    return Check(different > 40 && Shown(kColours[0], 2000),
                 "the first picture: something drawn in %d of 56 places, shown", different);
}

// The device lost for 5 frames, then ready for its reset.
void LoseAndRecover(const char* what) {
    Lose(0);
    Lose(1);
    // (A 9Ex one is hung, and made anew, at most once a second.)
    if (!g_ex) {
        for (int i = 0; i < 5; i++) Pump(), Frame(kColours[i]);
        Lose(2);
    } else {
        for (const double start = Now(); !Count().devicesMade && Now() - start < 5;) Pump(), Frame(0), Sleep(5);
    }
    const int frames = FramesUntilRight(240);
    const Counts c = Count();
    const bool once = g_ex ? c.devicesMade == 1 && !c.resets : c.resets == 1 && !c.devicesMade;
    Check(
        frames > 0 && once && !c.resetsRefused && !c.resetsFailed,
        "%s: the picture back after %d frames; %ld reset(s), %ld refused on another thread, %ld failed, %ld device(s) "
        "made anew (%s)",
        what, frames, c.resets, c.resetsRefused, c.resetsFailed, c.devicesMade,
        g_ex ? "9Ex: 1 made anew, no reset" : "1 reset, no device");
}

void Losses(const char* where) {
    char what[160];
    if (!FirstPicture()) return;
    if (!Shim()) {
        P("SKIP lost devices: lossshim.dll isn't the d3d9.dll in use\n");
        return;
    }
    for (int n = 1; n <= 2; n++) {
        snprintf(what, sizeof(what), "%s, loss %d", where, n);
        LoseAndRecover(what);
        for (int i = 0; i < 12; i++) Frame(kColours[i % 6]), Pump();
    }
    // Lost while a lock is held, the pixels written through it.
    if (g_glide != 21) {
        GrLfbInfo_t lock = {};
        lock.size = sizeof(lock);
        Lose(0);
        const FxU32 got =
            Call("grLfbLock", GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565, 0, FXFALSE, &lock);
        Lose(1);
        if (got)
            for (int y = 0; y < 480; y++)
                memset(static_cast<char*>(lock.lfbPtr) + FxU32(y) * lock.strideInBytes, y, 1280);
        Call("grLfbUnlock", GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
        snprintf(what, sizeof(what), "%s, lost while the frame buffer is locked", where);
        LoseAndRecover(what);
    }
    if (!g_ex) return;
    // The device hung and the adapter gone for 3 seconds.
    Lose(0);
    Gone(true);
    Lose(1);
    for (const double start = Now(); Now() - start < 3;) Pump(), Frame(kColours[0]), Sleep(10);
    const Counts gone = Count();
    Gone(false);
    for (const double start = Now(); !Count().devicesMade && Now() - start < 10;) Pump(), Frame(kColours[0]), Sleep(10);
    const int frames = FramesUntilRight(240);
    const Counts c = Count();
    Check(frames > 0 && !gone.devicesMade && gone.devicesRefused && c.devicesMade == 1,
          "%s, the adapter gone for 3 s: %ld device(s) refused, %ld made meanwhile (none); then the picture back after "
          "%d "
          "frames, %ld device(s) made (1)",
          where, gone.devicesRefused, gone.devicesMade, frames, c.devicesMade);
}

DWORD WINAPI LossThread(void*) {
    Losses("drawn on a thread beside the window's");
    Close();
    return 0;
}

// Runs it on a thread of its own, this one handling the window's messages and repainting it meanwhile.
bool Beside(LPTHREAD_START_ROUTINE run, DWORD seconds) {
    const HANDLE t = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    bool ended = false;
    for (const double start = Now(); !ended && Now() - start < seconds;) {
        Pump();
        InvalidateRect(g_window, nullptr, FALSE);
        ended = WaitForSingleObject(t, 10) == WAIT_OBJECT_0;
    }
    CloseHandle(t);
    return Check(ended, "the drawing thread ended within %lu s", seconds);
}

void RunLoss() {
    g_window = MakeWindow();
    Losses("a game on one thread");
    Close();
    // (The next one made before this one goes: no other program comes in front in between.)
    const HWND first = g_window;
    g_window = MakeWindow();
    DestroyWindow(first);
    Beside(LossThread, 120);
}

// ---------------------------------------------------------------- threads

volatile LONG g_stop, g_frames, g_reads;

DWORD WINAPI DrawThread(void*) {
    if (!FirstPicture()) return 0;
    while (!g_stop) Draw(kColours[2]), Swap(0), g_frames = g_frames + 1;
    const int frames = FramesUntilRight(24);
    Check(frames > 0, "threads: the picture right afterwards (frame %d)", frames);
    Close();
    return 0;
}

// (By its own pointer: glidecall's Call is one thread's.)
DWORD WINAPI ReadThread(void*) {
    using ReadFn = FxBool(__stdcall*)(int, FxU32, FxU32, FxU32, FxU32, FxU32, void*);
    const auto read = reinterpret_cast<ReadFn>(Export("grLfbReadRegion", 28));
    static FxU16 px[16 * 16];
    while (!g_stop && read) {
        if (read(GR_BUFFER_FRONTBUFFER, 500, 300, 16, 16, 32, px)) g_reads = g_reads + 1;
        Sleep(1);
    }
    return 0;
}

void RunThreads() {
    g_window = MakeWindow();
    const HANDLE draw = CreateThread(nullptr, 0, DrawThread, nullptr, 0, nullptr);
    for (const double start = Now(); g_frames < 5 && Now() - start < 20;) Pump(), Sleep(1);
    const HANDLE read = CreateThread(nullptr, 0, ReadThread, nullptr, 0, nullptr);
    // The window repainted and asked things, as fast as it answers.
    const LONG before = g_frames;
    int painted = 0;
    double longest = 0, all = 0;
    const double start = Now();
    while (Now() - start < 4) {
        const double from = Now();
        InvalidateRect(g_window, nullptr, FALSE);
        UpdateWindow(g_window);
        SendMessageA(g_window, WM_GETTEXTLENGTH, 0, 0);
        Pump();
        const double took = Now() - from;
        longest = std::max(longest, took), all += took;
        painted++;
        Sleep(1);
    }
    const LONG frames = g_frames - before, reads = g_reads;
    g_stop = 1;
    // (Messages go on being handled: Glide closing on the other thread sends some.)
    bool ended = false;
    for (const double from = Now(); !ended && Now() - from < 20;)
        Pump(), ended = WaitForSingleObject(draw, 10) == WAIT_OBJECT_0;
    ended = WaitForSingleObject(read, 5000) == WAIT_OBJECT_0 && ended;
    Check(ended, "threads: both ended");
    Check(frames > 40, "threads: %ld frames drawn in 4 s (more than 40)", frames);
    Check(painted > 40 && longest < 1,
          "threads: the window repainted %d times (more than 40), %.1f ms each, at most %.0f (1000)", painted,
          all * 1000 / painted, longest * 1000);
    if (g_glide != 21)
        Check(reads > 40, "threads: %ld reads of the front buffer on another thread (more than 40)", reads);
}

// ---------------------------------------------------------------- frame buffer reads kept

// gl2d9 keeps what it read of the frame buffer, and puts what a game writes to it there too. Writes of
// every kind, triangles, clears and swaps in any order: what is read is what the buffers hold (read again
// after a clear that writes nothing, which has gl2d9 ask Direct3D 9).
void RunReads() {
    g_window = MakeWindow();
    if (!OpenGame()) return void(Check(false, "Glide opened"));
    static FxU16 px[640 * 480], first[2][640 * 480];
    Seed(7);
    int wrong = 0, done[6] = {};
    for (int n = 0; n < 400; n++) {
        const int what = Random(6), x = Random(600), y = Random(440), w = 1 + Random(640 - x), h = 1 + Random(480 - y);
        done[what]++;
        if (what == 0) {
            for (int i = 0; i < w * h; i++) px[i] = FxU16(Random(0x8000) * 2);
            WriteRegion(x, y, w, h, px);
        } else if (what <= 2) {
            // Through a lock: a rectangle, or every seventh pixel of it.
            static const int kModes[] = {GR_LFBWRITEMODE_565, GR_LFBWRITEMODE_1555, GR_LFBWRITEMODE_8888,
                                         GR_LFBWRITEMODE_565_DEPTH};
            const int mode = kModes[Random(4)], buffer = Random(4) ? GR_BUFFER_BACKBUFFER : GR_BUFFER_FRONTBUFFER;
            const int origin = Random(2), step = what == 1 ? 1 : 7, bytes = mode >= GR_LFBWRITEMODE_888 ? 4 : 2;
            GrLfbInfo_t lock = {};
            lock.size = sizeof(lock);
            if (Call("grLfbLock", GR_LFB_WRITE_ONLY, buffer, mode, origin, FXFALSE, &lock)) {
                for (int j = 0; j < h; j++)
                    for (int i = 0; i < w; i += step) {
                        const FxU32 v = FxU32(Random(0x8000)) * 0x20003;
                        memcpy(static_cast<char*>(lock.lfbPtr) + FxU32(y + j) * lock.strideInBytes + (x + i) * bytes,
                               &v, size_t(bytes));
                    }
                Call("grLfbUnlock", GR_LFB_WRITE_ONLY, buffer);
            }
        } else if (what == 3) {
            Constant(0xFF000000 | FxU32(Random(0x8000)) << 8);
            Quad(float(x), float(y), float(w), float(h), Vtx(0, 0));
        } else if (what == 4) {
            Clear(FxU32(Random(0x8000)) * 0x155);
        } else {
            Swap(0);
        }
        for (const int buffer : {GR_BUFFER_BACKBUFFER, GR_BUFFER_FRONTBUFFER})
            memcpy(first[buffer], ReadColor(buffer), sizeof(px));
        Call("grColorMask", FXFALSE, FXFALSE);
        Clear(0xFFFFFF);
        Call("grColorMask", FXTRUE, FXFALSE);
        for (const int buffer : {GR_BUFFER_BACKBUFFER, GR_BUFFER_FRONTBUFFER})
            if (memcmp(first[buffer], ReadColor(buffer), sizeof(px))) {
                if (!wrong++) P("  the first difference: step %d, a change of kind %d, buffer %d\n", n, what, buffer);
            }
        // (Kept from here on for half of the steps; else read anew by the next.)
        if (Random(2)) ReadColor(), ReadColor(GR_BUFFER_FRONTBUFFER);
        Pump();
    }
    Check(!wrong,
          "reads: 400 changes (%d regions, %d and %d locks, %d quads, %d clears, %d swaps), %d reads that weren't the "
          "buffer's",
          done[0], done[1], done[2], done[3], done[4], done[5], wrong);
    Close();
}

// ---------------------------------------------------------------- the window's size

void RunResize() {
    g_window = MakeWindow();
    if (!FirstPicture()) return;
    int wrong = 0, unseen = 0;
    for (int i = 0; i < 40; i++) {
        const int w = 200 + Random(900), h = 150 + Random(500);
        SetWindowPos(g_window, nullptr, 10, 10, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        Pump();
        for (int f = 1; f <= 6; f++) {
            Draw(kColours[f % 6]);
            if (f == 6) wrong += Picture() != g_right;
            Swap(0);
        }
        unseen += !Shown(kColours[0], 500);
    }
    Check(!wrong && !unseen, "40 sizes: %d with a wrong picture, %d not shown", wrong, unseen);
    for (int i = 0; i < 3; i++) {
        ShowWindow(g_window, SW_MINIMIZE), Pump();
        for (int f = 0; f < 10; f++) Frame(kColours[f % 6]), Pump();
        ShowWindow(g_window, SW_RESTORE), Pump();
        SetForegroundWindow(g_window);
        const int frames = FramesUntilRight(60);
        Check(frames > 0, "minimized and restored: the picture back after %d frames", frames);
    }
    Close();
}

// ---------------------------------------------------------------- another program in front

// (That program: this one again, `front`: a window taken in front for four seconds, or until it is closed.)
int InFront() {
    const HWND h = CreateWindowA("STATIC", "in front", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 300, 200, nullptr,
                                 nullptr, nullptr, nullptr);
    SetForegroundWindow(h);
    for (const double start = Now(); IsWindow(h) && Now() - start < 4;) Pump(), Sleep(10);
    AllowSetForegroundWindow(ASFW_ANY);  // (the game comes back in front)
    DestroyWindow(h);
    return 0;
}

int ScreenWidth() {
    DEVMODEA m = {};
    m.dmSize = sizeof(m);
    EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &m);
    return int(m.dmPelsWidth);
}

void RunFocus(int mode) {
    if (GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version")) {
        P("SKIP focus: Wine (its window manager does the switching)\n");
        return;
    }
    const int desktop = ScreenWidth();
    g_window = MakeWindow();
    if (!FirstPicture()) return;
    const int game = ScreenWidth();
    if (mode && game != mode) {
        P("SKIP focus: the display didn't take a mode %d wide\n", mode);
        return Close();
    }
    for (int n = 1; n <= 3; n++) {
        g_told[0] = 0;
        // (By its name alone: Windows looks beside this program first, wherever that is.)
        char exe[MAX_PATH], cmd[MAX_PATH + 16];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const char* const slash = strrchr(exe, '\\');
        snprintf(cmd, sizeof(cmd), "\"%s\" front", slash ? slash + 1 : exe);
        STARTUPINFOA si = {};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            Check(false, "focus: the other program started");
            break;
        }
        AllowSetForegroundWindow(pi.dwProcessId);
        // (The game draws on, as many do.)
        const auto left = [&] { return IsIconic(g_window) && ScreenWidth() == desktop; };
        for (const double start = Now(); Now() - start < 1 || (!left() && Now() - start < 3.5);)
            Frame(kColours[0]), Pump(), Sleep(5);
        const bool away = IsIconic(g_window) != FALSE;
        const int width = ScreenWidth();
        char order[sizeof(g_told)];
        strcpy(order, g_told);
        const char* const minimized = strstr(order, "minimized");
        const char* const mode = strstr(order, "mode");
        Check(away && width == desktop && minimized && (!mode || minimized < mode),
              "focus %d: another program in front: minimized %d, the screen %d wide (%d), minimized before the mode "
              "changed (%s)",
              n, away, width, desktop, order);
        for (const double start = Now(); WaitForSingleObject(pi.hProcess, 0) && Now() - start < 10;)
            Frame(0), Pump(), Sleep(5);
        CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
        ShowWindow(g_window, SW_RESTORE);
        SetForegroundWindow(g_window);
        const int frames = FramesUntilRight(120);
        Check(frames > 0 && ScreenWidth() == game && !IsIconic(g_window),
              "focus %d: the game in front again: the picture back after %d frames, the screen %d wide (%d)", n, frames,
              ScreenWidth(), game);
    }
    Close();
    Pump();
    Check(ScreenWidth() == desktop, "focus: closed, the screen %d wide (%d)", ScreenWidth(), desktop);
}

}  // namespace

int main(int argc, char** argv) {
    g_out = stdout;
    if (argc > 1 && !strcmp(argv[1], "front")) return InFront();
    const char* const what = argc > 2 ? argv[2] : "";
    g_glide = argc > 1 ? atoi(argv[1]) : 0;
    if ((g_glide != 2 && g_glide != 3 && g_glide != 21) || !*what) {
        P("glidetest <2|3|21> loss|threads|reads|resize|focus|soak|bench (see tests/glidetest.cpp)\n");
        return 2;
    }
    if (!Load()) {
        P("%s: not loaded (%lu)\n", DllName(g_glide), GetLastError());
        return 2;
    }
    const int seconds = argc > 3 ? atoi(argv[3]) : 0;
    if (!strcmp(what, "loss")) RunLoss();
    else if (!strcmp(what, "threads")) RunThreads();
    else if (!strcmp(what, "reads")) RunReads();
    else if (!strcmp(what, "resize")) RunResize();
    else if (!strcmp(what, "focus")) RunFocus(seconds);
    else if (!strcmp(what, "soak")) RunSoak(seconds ? seconds : 8, argc > 4 ? argv[4] : "");
    else if (!strcmp(what, "bench")) RunBench(seconds ? seconds : 2);
    else return 2;
    if (g_broken) P("\n"), Check(false, "%d calls crashed, or ended in a fatal error", g_broken);
    P("== %d failure(s)\n", g_fail);
    return g_fail != 0;
}
