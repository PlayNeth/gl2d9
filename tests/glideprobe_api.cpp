// glideprobe, sections 1 to 49: what the calls answer. Glide 3's own are in glideprobe_three.cpp.
#include "glideprobe.h"

namespace {

// ---------------------------------------------------------------- 1: the machine and the DLL

void Machine() {
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExA(&v);
    P("Windows %lu.%lu.%lu %s\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber & 0xFFFF, v.szCSDVersion);
    HDC dc = GetDC(nullptr);
    P("desktop %dx%d, %d bits\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
      GetDeviceCaps(dc, BITSPIXEL));
    ReleaseDC(nullptr, dc);
    char path[MAX_PATH] = "";
    GetModuleFileNameA(GetModuleHandleA(g_glide == 3    ? "glide3x.dll"
                                        : g_glide == 21 ? "glide.dll"
                                                        : "glide2x.dll"),
                       path, MAX_PATH);
    const HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    P("%s, %lu bytes\n", path, f == INVALID_HANDLE_VALUE ? 0 : GetFileSize(f, nullptr));
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    char version[256];
    memset(version, 0, sizeof(version));
    if (!Three()) {
        Call("grGlideGetVersion", version);
        P("grGlideGetVersion: \"%s\"\n", version);
    }
}

// Which of the calls the headers name the DLL has.
void Exports() {
    static const struct {
        const char* name;
        int bytes;
    } kNames[] = {
#define E(n, b) {#n, b}
        E(grAADrawLine, 8),
        E(grAADrawPoint, 4),
        E(grAADrawPolygon, 12),
        E(grAADrawPolygonVertexList, 8),
        E(grAADrawTriangle, 24),
        E(grBufferNumPending, 0),
        E(grCheckForRoom, 4),
        E(grConstantColorValue4, 16),
        E(grDrawPlanarPolygon, 12),
        E(grDrawPlanarPolygonVertexList, 8),
        E(grDrawPolygon, 12),
        E(grDrawPolygonVertexList, 8),
        E(grGammaCorrectionValue, 4),
        E(grGlideShamelessPlug, 4),
        E(grHints, 8),
        E(grLfbBegin, 0),
        E(grLfbEnd, 0),
        E(grLfbBypassMode, 4),
        E(grLfbGetReadPtr, 4),
        E(grLfbGetWritePtr, 4),
        E(grLfbOrigin, 4),
        E(grLfbWriteMode, 4),
        E(grLfbLock, 24),
        E(grLfbWriteRegion, 32),
        E(grLfbWriteRegion, 36),
        E(grResetTriStats, 0),
        E(grSplash, 0),
        E(grSplash, 20),
        E(grSstControl, 4),
        E(grSstControlMode, 4),
        E(grSstIdle, 0),
        E(grSstIsBusy, 0),
        E(grSstOpen, 24),
        E(grSstPassthruMode, 4),
        E(grSstPerfStats, 4),
        E(grSstQueryBoards, 4),
        E(grSstQueryHardware, 4),
        E(grSstResetPerfStats, 0),
        E(grSstScreenHeight, 0),
        E(grSstScreenWidth, 0),
        E(grSstStatus, 0),
        E(grSstVRetraceOn, 0),
        E(grSstVideoLine, 0),
        E(grSstVidMode, 8),
        E(grSstWinClose, 0),
        E(grSstWinClose, 4),
        E(grSstWinOpen, 28),
        E(grStippleMode, 4),
        E(grStipplePattern, 4),
        E(grTexCombineFunction, 8),
        E(grTexDownloadTable, 8),
        E(grTexDownloadTable, 12),
        E(grTexNCCTable, 4),
        E(grTexNCCTable, 8),
        E(grTriStats, 8),
        E(guAADrawTriangleWithClip, 12),
        E(guAlphaSource, 4),
        E(guColorCombineFunction, 4),
        E(guDrawPolygonVertexListWithClip, 8),
        E(guDrawTriangleWithClip, 12),
        E(guEncodeRLE16, 16),
        E(guEndianSwapBytes, 4),
        E(guEndianSwapWords, 4),
        E(guFbReadRegion, 24),
        E(guFbWriteRegion, 24),
        E(guMPInit, 0),
        E(guMPDrawTriangle, 12),
        E(guMPTexSource, 8),
        E(guMPTexCombineFunction, 4),
        E(guMovieStart, 0),
        E(guMovieStop, 0),
        E(guMovieSetName, 4),
        E(guTexAllocateMemory, 60),
        E(guTexChangeAttributes, 48),
        E(guTexCreateColorMipMap, 0),
        E(guTexCombineFunction, 8),
        E(guTexDownloadMipMap, 12),
        E(guTexDownloadMipMapLevel, 12),
        E(guTexGetCurrentMipMap, 4),
        E(guTexGetMipMapInfo, 4),
        E(guTexMemQueryAvail, 4),
        E(guTexMemReset, 0),
        E(guTexSource, 4),
        E(ConvertAndDownloadRle, 64),
        E(pciOpen, 0),
        E(pciFindCard, 12),
        E(pioInByte, 4),
        E(grGetProcAddress, 4),
        E(grLoadGammaTable, 16),
        E(guGammaCorrectionRGB, 12),
        E(grGlideSetVertexLayout, 4),
        E(grSetNumPendingBuffers, 4),
        E(grFinish, 0),
        E(grFlush, 0),
        E(gdbg_init, 0),
        E(grSelectContext, 4),
        E(grReset, 4),
        E(grTexDownloadMipMapLevelPartial, 40),
        E(grTexDownloadTablePartial, 16),
        E(grTexDownloadTablePartial, 20),
        E(grDisableAllEffects, 0),
        E(grSstConfigPipeline, 12)
#undef E
    };
    P("there:");
    for (const auto& n : kNames)
        if (Export(n.name, n.bytes)) P(" %s@%d", n.name, n.bytes);
    P("\nnot there:");
    for (const auto& n : kNames)
        if (!Export(n.name, n.bytes)) P(" %s@%d", n.name, n.bytes);
    P("\n");
}

// ---------------------------------------------------------------- 3: the hardware, and calls before and after

void Hardware() {
    GrHwConfiguration hw;
    auto ask = [&](const char* when) {
        memset(&hw, 0xEE, sizeof(hw));
        FxU32 r = Call("grSstQueryBoards", &hw);
        P("%s: grSstQueryBoards %lx, %d boards, then %lx\n", when, static_cast<unsigned long>(r), hw.num_sst,
          static_cast<unsigned long>(reinterpret_cast<FxU32*>(&hw)[1]));
        memset(&hw, 0xEE, sizeof(hw));
        r = Call("grSstQueryHardware", &hw);
        P("%s: grSstQueryHardware %lx\n", when, static_cast<unsigned long>(r));
        Dwords("  filled in", &hw, sizeof(hw));
    };
    ask("before grGlideInit");
    Call("grGlideInit");
    ask("after it");
    P("grSstSelect(0) %lx\n", static_cast<unsigned long>(Call("grSstSelect", 0)));
    P("not open: grSstScreenWidth %08lx, Height %08lx\n", static_cast<unsigned long>(Call("grSstScreenWidth")),
      static_cast<unsigned long>(Call("grSstScreenHeight")));
    if (!Open()) return;
    ask("open");
    P("open: grSstScreenWidth %08lx, Height %08lx\n", static_cast<unsigned long>(Call("grSstScreenWidth")),
      static_cast<unsigned long>(Call("grSstScreenHeight")));
    P("texture memory:");
    for (int t = 0; t < 2; t++)
        P(" TMU %d %lx to %lx", t, static_cast<unsigned long>(Call("grTexMinAddress", t)),
          static_cast<unsigned long>(Call("grTexMaxAddress", t)));
    P("\n");
}

// ---------------------------------------------------------------- 4 to 6: opening

const char* const kResolutions[] = {"320x200",  "320x240",   "400x256",   "512x384", "640x200", "640x350",
                                    "640x400",  "640x480",   "800x600",   "960x720", "856x480", "512x256",
                                    "1024x768", "1280x1024", "1600x1200", "400x300"};

FxU32 TryOpen(FxU32 window, int res, int refresh, int format, int origin, int color, int aux) {
    const FxU32 r = Call("grSstWinOpen", window, res, refresh, format, origin, color, aux);
    if (r) {
        P(" opened");
        if (!Three())
            P(" %ldx%ld", static_cast<unsigned long>(Call("grSstScreenWidth")),
              static_cast<unsigned long>(Call("grSstScreenHeight")));
        if (Three()) Call("grSstWinClose", r);
        else Call("grSstWinClose");
    } else {
        P(" refused");
    }
    return r;
}

void Resolutions() {
    Call("grGlideInit");
    GrHwConfiguration hw;
    if (!Three()) Call("grSstQueryHardware", &hw);
    Call("grSstSelect", 0);
    for (int r = 0; r < 16; r++) {
        P("%s:", kResolutions[r]);
        static const int kBuffers[][2] = {{2, 1}, {2, 0}, {3, 1}, {3, 0}};
        for (const auto& b : kBuffers) {
            P(" %d+%d", b[0], b[1]);
            TryOpen(WindowToOpen(), r, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, b[0], b[1]);
        }
        P("\n");
    }
}

void OpenArguments() {
    Call("grGlideInit");
    GrHwConfiguration hw;
    if (!Three()) Call("grSstQueryHardware", &hw);
    Call("grSstSelect", 0);
    static const char* const kRefresh[] = {"60", "70", "72", "75", "80", "90", "100", "85", "120", "255"};
    for (int i = 0; i < 10; i++) {
        P("640x480 at %s:", kRefresh[i]);
        TryOpen(WindowToOpen(), GR_RESOLUTION_640x480, i == 9 ? 255 : i, 0, 0, 2, 1);
        P("\n");
    }
    for (int i = 0; i < 6; i++) {
        P("colour format %d:", i);
        TryOpen(WindowToOpen(), GR_RESOLUTION_640x480, 0, i, 0, 2, 1);
        P(" origin %d:", i);
        TryOpen(WindowToOpen(), GR_RESOLUTION_640x480, 0, 0, i, 2, 1);
        P("\n");
    }
    static const int kBuffers[][2] = {{0, 0}, {1, 0}, {1, 1}, {4, 0}, {2, 2}, {3, 2}};
    for (const auto& b : kBuffers) {
        P("%d colour buffers and %d aux:", b[0], b[1]);
        TryOpen(WindowToOpen(), GR_RESOLUTION_640x480, 0, 0, 0, b[0], b[1]);
        P("\n");
    }
    P("resolution 255:"), TryOpen(WindowToOpen(), 255, 0, 0, 0, 2, 1);
    P("\na window handle of 0:"), TryOpen(0, GR_RESOLUTION_640x480, 0, 0, 0, 2, 1);
    P("\na window handle of -1:"), TryOpen(0xFFFFFFFF, GR_RESOLUTION_640x480, 0, 0, 0, 2, 1);
    P("\n");
    // Opened twice.
    FxU32 a = Call("grSstWinOpen", WindowToOpen(), GR_RESOLUTION_640x480, 0, 0, 0, 2, 1);
    FxU32 b = Call("grSstWinOpen", WindowToOpen(), GR_RESOLUTION_800x600, 0, 0, 0, 2, 1);
    P("opened twice: %d, %d", a != 0, b != 0);
    if (!Three())
        P(", %ldx%ld", static_cast<unsigned long>(Call("grSstScreenWidth")),
          static_cast<unsigned long>(Call("grSstScreenHeight")));
    P("\n");
}

char g_messages[4096];
int g_used;
LRESULT CALLBACK NoteMessage(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m != WM_TIMER && g_used < 4000)
        g_used += snprintf(g_messages + g_used, 40, " %x(%lx)", m, static_cast<unsigned long>(w));
    return DefWindowProcA(h, m, w, l);
}

void Window() {
    // What opening does to the program's window, and to the desktop.
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = NoteMessage;
    wc.lpszClassName = "glideprobe";
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    RegisterClassA(&wc);
    const HWND h = CreateWindowA("glideprobe", "glideprobe", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 50, 300, 200,
                                 nullptr, nullptr, wc.hInstance, nullptr);
    SetForegroundWindow(h);
    Pump(500);
    auto tell = [&](const char* when) {
        RECT r;
        GetWindowRect(h, &r);
        P("%s: window %ld,%ld-%ld,%ld style %08lx %08lx visible %d iconic %d in front %d; desktop %dx%d; messages%s\n",
          when, r.left, r.top, r.right, r.bottom, GetWindowLongA(h, GWL_STYLE), GetWindowLongA(h, GWL_EXSTYLE),
          IsWindowVisible(h), IsIconic(h), GetForegroundWindow() == h, GetSystemMetrics(SM_CXSCREEN),
          GetSystemMetrics(SM_CYSCREEN), g_messages);
        g_used = 0, g_messages[0] = 0;
    };
    g_used = 0, g_messages[0] = 0;
    tell("before");
    Call("grGlideInit");
    GrHwConfiguration hw;
    if (!Three()) Call("grSstQueryHardware", &hw);
    Call("grSstSelect", 0);
    const FxU32 c = Call("grSstWinOpen", h, GR_RESOLUTION_640x480, 0, 0, 0, 2, 1);
    tell("opened on it");
    Pump(500);
    tell("half a second on");
    for (int i = 0; i < 5; i++) Swap(1);
    tell("five swaps on");
    if (Three()) Call("grSstWinClose", c);
    else Call("grSstWinClose");
    Pump(500);
    tell("closed");
    Call("grGlideShutdown");
}

// ---------------------------------------------------------------- 7, 8: the state

// Glide's state as grGlideGetState gives it: what changed since the last time, as offset=value.
FxU32 g_state[256], g_before[256];
int StateBytes() {
    if (!Three()) return 312;
    FxI32 n = 0;
    Call("grGet", GR_GLIDE_STATE_SIZE, 4, &n);
    return n > 0 && n <= int(sizeof(g_state)) ? n : int(sizeof(g_state));
}
void Changed(const char* what, int a = -1, int b = -1, int c = -1, int d = -1, int e = -1, int f = -1, int g = -1) {
    memcpy(g_before, g_state, sizeof(g_before));
    Call("grGlideGetState", g_state);
    P("%s(", what);
    for (const int v : {a, b, c, d, e, f, g})
        if (v != -1) P("%x ", v);
    P("):");
    const int n = StateBytes() / 4;
    for (int i = 0; i < n; i++)
        if (g_state[i] != g_before[i]) P(" %x=%lx", i * 4, static_cast<unsigned long>(g_state[i]));
    P("\n");
}

void FirstState() {
    Call("grGlideInit");
    GrHwConfiguration hw;
    if (!Three()) Call("grSstQueryHardware", &hw);
    Call("grSstSelect", 0);
    if (!Call("grSstWinOpen", WindowToOpen(), GR_RESOLUTION_640x480, 0, 0, 0, 2, 1)) return P("(not opened)\n"), void();
    memset(g_state, 0xEE, sizeof(g_state));
    Call("grGlideGetState", g_state);
    P("%d bytes\n", StateBytes());
    Dwords("just opened", g_state, StateBytes());
    Call("grDisableAllEffects");
    Changed("grDisableAllEffects");
    // The picture just opened, and what a triangle with nothing set draws.
    const FxU16* px = ReadColor();
    P("the back buffer: %08x (all of one colour: %d, %04x)\n", Hash(px, kW * kH * 2),
      !memcmp(px, px + 1, kW * kH * 2 - 2), px[0]);
    px = ReadDepth();
    P("the depth buffer: %08x, %04x\n", Hash(px, kW * kH * 2), px[0]);
}

void States() {
    if (!Open()) return;
    Call("grGlideGetState", g_state);
#define S1(name, a) Call(name, a), Changed(name, a)
#define S2(name, a, b) Call(name, a, b), Changed(name, a, b)
#define S3(name, a, b, c) Call(name, a, b, c), Changed(name, a, b, c)
#define S4(name, a, b, c, d) Call(name, a, b, c, d), Changed(name, a, b, c, d)
#define S5(name, a, b, c, d, e) Call(name, a, b, c, d, e), Changed(name, a, b, c, d, e)
    for (int s = 0; s < 16; s++) S4("grAlphaBlendFunction", s, 0, 0, 0);
    for (int s = 0; s < 16; s++) S4("grAlphaBlendFunction", 4, s, 0, 0);
    for (int s = 0; s < 16; s++) S4("grAlphaBlendFunction", 4, 0, s, 0);
    for (int s = 0; s < 16; s++) S4("grAlphaBlendFunction", 4, 0, 4, s);
    for (int s = 0; s < 18; s++) S5("grColorCombine", s, 0, 0, 0, 0);
    for (int s = 0; s < 16; s++) S5("grColorCombine", 3, s, 0, 0, 0);
    for (int s = 0; s < 4; s++) S5("grColorCombine", 1, 0, s, 0, 0);
    for (int s = 0; s < 4; s++) S5("grColorCombine", 3, 8, 0, s, 0);
    S5("grColorCombine", 3, 8, 0, 0, 1);
    for (int s = 0; s < 18; s++) S5("grAlphaCombine", s, 0, 0, 0, 0);
    for (int s = 0; s < 16; s++) S5("grAlphaCombine", 3, s, 0, 0, 0);
    for (int s = 0; s < 4; s++) S5("grAlphaCombine", 1, 0, s, 0, 0);
    for (int s = 0; s < 4; s++) S5("grAlphaCombine", 3, 8, 0, s, 0);
    S5("grAlphaCombine", 3, 8, 0, 0, 1);
    for (int t = 0; t < 2; t++) {
        for (int s = 0; s < 18; s++)
            Call("grTexCombine", t, s, 0, 1, 0, 0, 0), Changed("grTexCombine", t, s, 0, 1, 0, 0, 0);
        for (int s = 0; s < 16; s++)
            Call("grTexCombine", t, 3, s, 1, 0, 0, 0), Changed("grTexCombine", t, 3, s, 1, 0, 0, 0);
        for (int s = 0; s < 18; s++)
            Call("grTexCombine", t, 1, 0, s, 0, 0, 0), Changed("grTexCombine", t, 1, 0, s, 0, 0, 0);
        for (int s = 0; s < 16; s++)
            Call("grTexCombine", t, 1, 0, 3, s, 0, 0), Changed("grTexCombine", t, 1, 0, 3, s, 0, 0);
        Call("grTexCombine", t, 1, 0, 1, 0, 1, 0), Changed("grTexCombine", t, 1, 0, 1, 0, 1, 0);
        Call("grTexCombine", t, 1, 0, 1, 0, 0, 1), Changed("grTexCombine", t, 1, 0, 1, 0, 0, 1);
        for (int s = 0; s < 4; s++) S3("grTexClampMode", t, s, 0);
        for (int s = 0; s < 4; s++) S3("grTexClampMode", t, 0, s);
        for (int s = 0; s < 3; s++) S3("grTexFilterMode", t, s, 0);
        for (int s = 0; s < 3; s++) S3("grTexFilterMode", t, 0, s);
        for (int s = 0; s < 4; s++) S3("grTexMipMapMode", t, s, 0);
        for (int s = 0; s < 4; s++) S3("grTexMipMapMode", t, s, 1);
        S3("grTexMipMapMode", t, 0, 0);
        for (int b = -40; b <= 40; b++)
            Call("grTexLodBiasValue", t, float(b) / 8.0f), Changed("grTexLodBiasValue, eighths", t, b & 0xFF);
        for (int lb = -40; lb <= 40; lb += 8)
            Call("grTexDetailControl", t, lb, lb & 7, 0.5f), Changed("grTexDetailControl", t, lb & 0xFF, lb & 7);
        for (int i = 0; i <= 10; i++)
            Call("grTexDetailControl", t, 0, 0, float(i) / 8.0f), Changed("grTexDetailControl, max eighths", t, i);
        S2("grTexMultibase", t, 1);
        S2("grTexMultibase", t, 0);
        if (Three()) S1("grTexNCCTable", t);
        else S2("grTexNCCTable", t, 1), S2("grTexNCCTable", t, 0);
    }
    for (int s = 0; s < 9; s++) S1("grAlphaTestFunction", s);
    for (const int s : {0, 1, 0x80, 0xFF, 0x100}) S1("grAlphaTestReferenceValue", s);
    for (int s = 0; s < 3; s++) S1("grAlphaControlsITRGBLighting", s);
    for (int s = 0; s < 3; s++) S1("grChromakeyMode", s);
    S1("grChromakeyValue", 0x12345678);
    for (int s = 0; s < 4; s++) S2("grColorMask", s & 1, s >> 1);
    S1("grConstantColorValue", 0x12345678);
    if (!Three()) Call("grConstantColorValue4", 10.5f, 20.25f, 30.75f, 40.0f), Changed("grConstantColorValue4");
    for (int s = 0; s < 4; s++) S1("grCullMode", s);
    for (const int s : {0, 1, -2, 0x7FFF, 0x8000, 0xFFFF}) S1("grDepthBiasLevel", s);
    for (int s = 0; s < 6; s++) S1("grDepthBufferMode", s);
    for (int s = 0; s < 9; s++) S1("grDepthBufferFunction", s);
    for (int s = 0; s < 3; s++) S1("grDepthMask", s);
    for (int s = 0; s < 4; s++) S1("grDitherMode", s);
    S1("grFogColorValue", 0x12345678);
    for (int s = 0; s < 6; s++) S1("grFogMode", s);
    for (const int s : {0x101, 0x102, 0x201, 0x202, 0x302, 0}) S1("grFogMode", s);
    for (int s = 0; s < 4; s++) S1("grRenderBuffer", s);
    S1("grRenderBuffer", 1);
    S1("grSstOrigin", 1), S1("grSstOrigin", 0);
    S4("grClipWindow", 10, 20, 30, 40), S4("grClipWindow", 0, 0, 640, 480), S4("grClipWindow", 100, 100, 50, 50);
    S4("grClipWindow", 0, 0, 1000, 1000), S4("grClipWindow", 0, 0, 640, 480);
    S1("grLfbConstantAlpha", 0x80), S1("grLfbConstantDepth", 0x1234);
    for (int s = 0; s < 4; s++) S1("grLfbWriteColorFormat", s);
    for (int s = 0; s < 4; s++) S2("grLfbWriteColorSwizzle", s & 1, s >> 1);
    if (Three()) {
        for (int s = 0; s < 3; s++) S1("grStippleMode", s);
        S1("grStipplePattern", 0x12345678);
        for (const int s : {1, 2, 3, 5}) S1("grEnable", s), S1("grDisable", s);
        S4("grViewport", 1, 2, 300, 200);
        Call("grDepthRange", 0.25f, 0.75f), Changed("grDepthRange");
        S1("grCoordinateSpace", 1), S1("grCoordinateSpace", 0);
        S3("grVertexLayout", GR_PARAM_Z, 24, 0), S3("grVertexLayout", GR_PARAM_PARGB, 60, 1);
    } else {
        for (int s = 0; s < 7; s++) S2("grHints", s, 1), S2("grHints", s, 0);
        for (int s = 0; s < 17; s++) S1("guColorCombineFunction", s);
        for (int s = 0; s < 5; s++) S1("guAlphaSource", s);
        for (int t = 0; t < 2; t++)
            for (int s = 0; s < 12; s++) S2("grTexCombineFunction", t, s);
        for (int t = 0; t < 2; t++)
            for (int s = 0; s < 12; s++) S2("guTexCombineFunction", t, s);
    }
    // grTexSource: every level range and format.
    static FxU16 data[4];
    for (int t = 0; t < 2; t++)
        for (int f = 0; f < 16; f++) {
            GrTexInfo i = TexInfo(0, 8, 0, f, data);
            Call("grTexSource", t, 0x1000 * f, 3, &i), Changed("grTexSource, format", t, f);
        }
    for (int a = -3; a <= 3; a++)
        for (int l = 8; l >= 0; l--)
            for (int m = 1; m <= 3; m++) {
                GrTexInfo i = TexInfo(l > 3 ? l - 3 : 0, l, a, GR_TEXFMT_RGB_565, data);
                Call("grTexSource", 0, 0x20000, m, &i), Changed("grTexSource, aspect, largest, mask", a + 3, l, m);
            }
    for (int r = 0; r < 4; r++) {
        GrTexInfo i = TexInfo(0, 8, 0, GR_TEXFMT_RGB_565, data);
        Call("grTexMultibaseAddress", 0, r, 0x40000 * (r + 1), 3, &i), Changed("grTexMultibaseAddress", r);
    }
    // Saved and put back.
    static FxU32 saved[256];
    memcpy(saved, g_state, sizeof(saved));
    Base();
    Call("grGlideSetState", saved);
    Changed("grGlideSetState");
}

// ---------------------------------------------------------------- 10 to 13: sizes, tables and the helpers

void Sizes() {
    if (!Open()) return;
    for (int f = 0; f < 16; f++)
        for (int a = -3; a <= 3; a++) {
            P("format %d, aspect %d:", f, a);
            for (int l = 8; l >= 0; l--)
                P(" %lx", static_cast<unsigned long>(Call("grTexCalcMemRequired", Lod(0), Lod(l), Aspect(a), f)));
            for (int l = 8; l >= 0; l--)
                P(" %lx", static_cast<unsigned long>(Call("grTexCalcMemRequired", Lod(l), Lod(l), Aspect(a), f)));
            P("\n");
        }
    static FxU16 data[4];
    for (int m = 0; m <= 3; m++)
        for (int a = -3; a <= 3; a++) {
            P("mask %d, aspect %d:", m, a);
            for (int l = 8; l >= 0; l--) {
                GrTexInfo i = TexInfo(0, l, a, GR_TEXFMT_RGB_565, data);
                P(" %lx", static_cast<unsigned long>(Call("grTexTextureMemRequired", m, &i)));
            }
            P("\n");
        }
}

void FogTables() {
    P("guFogTableIndexToW:");
    for (int i = 0; i < 64; i++) {
        float w;
        __asm__ volatile("pushl %1\n\tcall *%2\n\tfstps %0"
                         : "=m"(w)
                         : "r"(i), "r"(Export("guFogTableIndexToW", 4))
                         : "eax", "ecx", "edx", "memory", "cc");
        P(" %lx", static_cast<unsigned long>(F(w)));
    }
    P("\n");
    auto tell = [](const char* what, float a, float b, const FxU8* t) {
        P("%s %g %g:", what, double(a), double(b));
        for (int i = 0; i < 64; i++) P(" %x", t[i]);
        P("\n");
    };
    FxU8 t[80];
    for (const float d : {0.0f, 0.0001f, 0.001f, 0.005f, 0.01f, 0.05f, 0.1f, 1.0f, 0.00002f, 0.00005f, 0.00013f,
                          0.0002f, 0.00034f, 0.0007f, 0.0023f}) {
        memset(t, 0xEE, sizeof(t)), Call("guFogGenerateExp", t, d), tell("exp", d, 0, t);
        memset(t, 0xEE, sizeof(t)), Call("guFogGenerateExp2", t, d), tell("exp2", d, 0, t);
    }
    static const float kRange[][2] = {{0, 65535}, {1, 1000}, {100, 200},    {200, 100},
                                      {5, 5},     {0, 1},    {1000, 60000}, {-10, 50}};
    for (const auto& r : kRange)
        memset(t, 0xEE, sizeof(t)), Call("guFogGenerateLinear", t, r[0], r[1]), tell("linear", r[0], r[1], t);
}

void Helpers() {
    P("guEndianSwapWords %lx, guEndianSwapBytes %lx\n",
      static_cast<unsigned long>(Call("guEndianSwapWords", 0x12345678)),
      static_cast<unsigned long>(Call("guEndianSwapBytes", 0x12345678) & 0xFFFF));
    // (Not guEncodeRLE16: 3dfx's runs on past its last run, in its source too, and writes over the program.)
}

void Files() {
    // .3df files of each format, right and wrong.
    static const char* const kNames[] = {"rgb332",   "yiq",    "a8",       "i8",       "ai44", "p8",   "argb8332",
                                         "ayiq8422", "rgb565", "argb1555", "argb4444", "ai88", "ap88", "nosuch"};
    for (const char* name : kNames)
        for (const char* aspect : {"1 1", "2 1", "1 8"}) {
            FILE* f = fopen("probe.3df", "wb");
            if (!f) return;
            fprintf(f, "3df v1.1\n%s\nlod range: 1 8\naspect ratio: %s\n", name, aspect);
            const bool table = !strcmp(name, "p8") || !strcmp(name, "ap88"), ncc = strstr(name, "yiq") != nullptr;
            for (int i = 0; i < (table ? 1024 : ncc ? 80 : 0); i++) fputc(i * 7 & 0xFF, f);
            for (int i = 0; i < 400; i++) fputc(i * 3 & 0xFF, f);
            fclose(f);
            static Gu3dfInfo info;
            memset(&info, 0, sizeof(info));
            const FxU32 r = Call("gu3dfGetInfo", "probe.3df", &info);
            P("%s, aspect %s: %lx; %lux%lu, lods %d %d, aspect %d, format %d, %lu bytes\n", name, aspect,
              static_cast<unsigned long>(r), static_cast<unsigned long>(info.header.width),
              static_cast<unsigned long>(info.header.height), info.header.small_lod, info.header.large_lod,
              info.header.aspect_ratio, info.header.format, static_cast<unsigned long>(info.mem_required));
            static FxU8 data[4096];
            memset(data, 0xEE, sizeof(data));
            info.data = data;
            if (r && info.mem_required <= sizeof(data)) {
                const FxU32 l = Call("gu3dfLoad", "probe.3df", &info);
                P("  loaded %lx: %08x, table %08x\n", static_cast<unsigned long>(l), Hash(data, info.mem_required),
                  Hash(&info.table, sizeof(info.table)));
            }
        }
    DeleteFileA("probe.3df");
    Gu3dfInfo none;
    memset(&none, 0, sizeof(none));
    P("a file that isn't there: %lx\n", static_cast<unsigned long>(Call("gu3dfGetInfo", "nosuch.3df", &none)));
}

// Glide 2's texture manager.
void Manager() {
    if (!Open()) return;
    for (int t = 0; t < 3; t++) P("TMU %d: %lx free\n", t, static_cast<unsigned long>(Call("guTexMemQueryAvail", t)));
    for (int i = 0; i < 12; i++) {
        const int t = i % 2, large = i % 9, format = i & 1 ? GR_TEXFMT_RGB_565 : GR_TEXFMT_P_8, aspect = i % 7,
                  mask = i % 3 + 1;
        // tmu, mask, width, height, format, mip mode, smallest, largest, aspect, clamp s and t, filters, lod bias,
        // trilinear
        const int w = 256 >> large, h = 256 >> large;
        const FxU32 id =
            Call("guTexAllocateMemory", t, mask, w, h, format, 1, GR_LOD_1, large, aspect, 0, 1, 1, 0, 0.5f, i == 5);
        P("guTexAllocateMemory TMU %d, mask %d, largest %d, aspect %d, format %d: %lx, %lx free\n", t, mask, large,
          aspect, format, static_cast<unsigned long>(id), static_cast<unsigned long>(Call("guTexMemQueryAvail", t)));
        if (const FxU32* m = reinterpret_cast<const FxU32*>(UINT_PTR(Call("guTexGetMipMapInfo", id)))) {
            FxU32 copy[22];
            memcpy(copy, m, sizeof(copy));
            copy[5] = 0;  // (the data's address)
            Dwords("  its record", copy, sizeof(copy));
        }
        Call("guTexSource", id);
        P("  current: %lx %lx\n", static_cast<unsigned long>(Call("guTexGetCurrentMipMap", 0)),
          static_cast<unsigned long>(Call("guTexGetCurrentMipMap", 1)));
        P("  changed: %lx\n",
          static_cast<unsigned long>(Call("guTexChangeAttributes", id, -1, -1, -1, 0, -1, -1, -1, 1, 1, 0, 0)));
    }
    P("guTexGetMipMapInfo(1000) %d\n", Call("guTexGetMipMapInfo", 1000) != 0);
    Call("guTexMemReset");
    for (int t = 0; t < 2; t++)
        P("reset: %lx free, current %lx\n", static_cast<unsigned long>(Call("guTexMemQueryAvail", t)),
          static_cast<unsigned long>(Call("guTexGetCurrentMipMap", t)));
    const FxU16* m = reinterpret_cast<const FxU16*>(UINT_PTR(Call("guTexCreateColorMipMap")));
    if (m) P("guTexCreateColorMipMap: %08x, %04x\n", Hash(m, 87381 * 2), m[0]);
    // Filled up.
    int n = 0;
    while (n < 200 && Call("guTexAllocateMemory", 0, 3, 256, 256, GR_TEXFMT_RGB_565, 1, GR_LOD_1, GR_LOD_256,
                           GR_ASPECT_1x1, 0, 0, 0, 0, 0.0f, 0) != 0xFFFFFFFF)
        n++;
    P("256x256 textures of 16 bits that fit: %d, %lx free\n", n,
      static_cast<unsigned long>(Call("guTexMemQueryAvail", 0)));
}

// ---------------------------------------------------------------- 20 to 23: the frame buffer's locks

FxU32 g_base;
void Lock(const char* note, int type, int buffer, int mode, int origin, int pipe, int size = sizeof(GrLfbInfo_t),
          bool unlock = true) {
    GrLfbInfo_t i;
    memset(&i, 0xEE, sizeof(i));
    i.size = size;
    const FxU32 r = Call("grLfbLock", type, buffer, mode, origin, pipe, &i);
    if (!g_base && r) g_base = FxU32(UINT_PTR(i.lfbPtr));
    P("%s type %x buffer %d mode %x origin %x pipeline %d: %lx", note, type, buffer, mode, origin, pipe,
      static_cast<unsigned long>(r));
    if (r)
        P(", at %lx, stride %lu, mode %x, origin %x", static_cast<unsigned long>(FxU32(UINT_PTR(i.lfbPtr)) - g_base),
          static_cast<unsigned long>(i.strideInBytes), i.writeMode, i.origin);
    if (unlock) P("; unlocked %lx", static_cast<unsigned long>(Call("grLfbUnlock", type, buffer)));
    P("\n");
}

void Locks() {
    if (!Open()) return;
    Clear(0, 0, 0);
    for (const int type : {0, 1, 0x10, 0x11, 2})
        for (int buffer = 0; buffer < 6; buffer++) {
            for (const int mode : {0, 1, 2, 3, 4, 5, 6, 0xC, 0xD, 0xE, 0xF, 0xFF})
                if (type == 1 || mode == 0xFF || (mode == 0 && type != 2)) Lock("", type, buffer, mode, 0, 0);
        }
    for (const int origin : {0, 1, 0xFF, 2})
        for (int pipe = 0; pipe < 3; pipe++) Lock("", 1, 1, 0, origin, pipe), Lock("", 0, 1, 0xFF, origin, pipe);
    for (const int size : {0, 4, 16, 20, 24, 100}) P("size %d: ", size), Lock("", 1, 1, 0, 0, 0, size);
    P("two at once\n");
    Lock("read", 0, 1, 0xFF, 0xFF, 0, 20, false), Lock("read again", 0, 1, 0xFF, 0xFF, 0, 20, false);
    Lock("read another", 0, 0, 0xFF, 0xFF, 0, 20, false), Lock("write", 1, 1, 0, 0xFF, 0, 20, false);
    Lock("write again", 1, 1, 0, 0xFF, 0, 20, false), Lock("write aux", 1, 2, 0xF, 0xFF, 0, 20, false);
    for (int b = 0; b < 3; b++)
        for (int k = 0; k < 2; k++)
            P("unlock read %d: %lx, write: %lx\n", b, static_cast<unsigned long>(Call("grLfbUnlock", 0, b)),
              static_cast<unsigned long>(Call("grLfbUnlock", 1, b)));
}

// Every write mode, written in place and through the pipeline: a row of values, and what the buffers hold.
void LockWrites() {
    if (!Open()) return;
    static const FxU32 kValues[] = {0x00000000, 0xFFFFFFFF, 0x12345678, 0x87654321, 0xF800F800, 0x07E007E0,
                                    0x001F001F, 0x7C007C00, 0x80008000, 0x00FF0000, 0x0000FF00, 0x000000FF,
                                    0xFF000000, 0x80808080, 0x01020304, 0x08040201};
    for (int format = 0; format < 4; format++)
        for (int swizzle = 0; swizzle < 4; swizzle++)
            for (const int mode : {0, 1, 2, 4, 5, 0xC, 0xD, 0xE, 0xF})
                for (int pipe = 0; pipe < 2; pipe++) {
                    if ((format && swizzle) || (pipe && (format > 1 || swizzle))) continue;
                    Call("grLfbWriteColorFormat", format);
                    Call("grLfbWriteColorSwizzle", swizzle & 1, swizzle >> 1);
                    Call("grLfbConstantAlpha", 0x40), Call("grLfbConstantDepth", 0x2468);
                    Call("grDepthMask", FXTRUE), Call("grDepthBufferMode", GR_DEPTHBUFFER_ZBUFFER);
                    Clear(0x00808080, 0, 0x7777);
                    GrLfbInfo_t i;
                    memset(&i, 0, sizeof(i));
                    i.size = sizeof(i);
                    const int buffer = mode == 0xF ? GR_BUFFER_AUXBUFFER : GR_BUFFER_BACKBUFFER;
                    if (!Call("grLfbLock", 1, buffer, mode, 0, pipe, &i)) {
                        P("mode %x pipeline %d: refused\n", mode, pipe);
                        continue;
                    }
                    const bool wide = mode == 4 || mode == 5 || mode >= 0xC;
                    for (int k = 0; k < 16; k++)
                        if (wide) static_cast<volatile FxU32*>(i.lfbPtr)[k] = kValues[k];
                        else static_cast<volatile FxU16*>(i.lfbPtr)[k] = FxU16(kValues[k]);
                    Call("grLfbUnlock", 1, buffer);
                    char what[64];
                    snprintf(what, sizeof(what), "format %d swizzle %d mode %x pipeline %d colour", format, swizzle,
                             mode, pipe);
                    Words(what, ReadColor(GR_BUFFER_BACKBUFFER, 0, 1), 34);
                    Words("  depth", ReadDepth(0, 1), 34);
                }
}

// Writes through the pixel pipeline, with each test and function of it on.
void PipelineWrites() {
    if (!Open()) return;
    auto write = [](const char* what, int mode) {
        GrLfbInfo_t i;
        memset(&i, 0, sizeof(i));
        i.size = sizeof(i);
        if (!Call("grLfbLock", 1, GR_BUFFER_BACKBUFFER, mode, 0, FXTRUE, &i)) return P("%s: refused\n", what), void();
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 64; x++) {
                const FxU32 v = mode == GR_LFBWRITEMODE_8888
                                    ? FxU32(x * 4) << 24 | FxU32(x * 4) << 16 | FxU32(255 - x * 4) << 8 | FxU32(y * 60)
                                : mode == GR_LFBWRITEMODE_565_DEPTH
                                    ? FxU32(x * 1000) << 16 | FxU32(x << 11 | x << 5 | y)
                                    : 0;
                *reinterpret_cast<volatile FxU32*>(static_cast<FxU8*>(i.lfbPtr) + y * i.strideInBytes + x * 4) = v;
            }
        Call("grLfbUnlock", 1, GR_BUFFER_BACKBUFFER);
        const FxU16* px = ReadColor(GR_BUFFER_BACKBUFFER, 0, 4);
        P("%s, mode %x\n", what, mode);
        for (int y = 0; y < 4; y++) Words("  ", px + y * kW, 65);
        Words("  depth", ReadDepth(0, 1), 65);
    };
    FxU8 fog[64];
    for (int i = 0; i < 64; i++) fog[i] = FxU8(i * 4);
    for (const int mode : {GR_LFBWRITEMODE_8888, GR_LFBWRITEMODE_565_DEPTH}) {
        auto plain = [&] {
            Base(), Call("grDepthMask", FXTRUE), Clear(0x00404040, 0, 0x8000), Call("grLfbConstantAlpha", 0x80),
                Call("grLfbConstantDepth", 0x4000);
        };
        plain(), write("plain", mode);
        plain(), Call("grAlphaTestFunction", GR_CMP_GREATER), Call("grAlphaTestReferenceValue", 0x80),
            write("alpha test GREATER 80", mode);
        plain(),
            Call("grAlphaBlendFunction", GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ZERO,
                 GR_BLEND_ZERO),
            write("blended by alpha", mode);
        plain(), Call("grDepthBufferMode", GR_DEPTHBUFFER_ZBUFFER), Call("grDepthBufferFunction", GR_CMP_LESS),
            write("Z LESS 8000", mode);
        plain(), Call("grDepthBufferMode", GR_DEPTHBUFFER_WBUFFER), Call("grDepthBufferFunction", GR_CMP_LESS),
            write("W LESS 8000", mode);
        plain(), Call("grChromakeyMode", 1), Call("grChromakeyValue", 0x0000FF00), write("chroma key 00FF00", mode);
        plain(), Call("grFogColorValue", 0x00FF0000), Call("grFogTable", fog), Call("grFogMode", GR_FOG_WITH_TABLE),
            write("table fog", mode);
        plain(), Call("grDitherMode", GR_DITHER_4x4), write("dithered 4x4", mode);
        plain(), Call("grColorMask", 0, 0), write("colour mask off", mode);
        plain(), Call("grClipWindow", 10, 1, 40, 3), write("clip window 10,1-40,3", mode);
        plain(), Iterated(), write("colour combine iterated", mode);
        plain(), Constant(0x80123456), write("colour combine constant", mode);
    }
}

void Regions() {
    if (!Open()) return;
    // grLfbWriteRegion: each source format.
    static FxU32 src[64 * 64];
    const auto region = [](int buffer, int x, int y, int format, int w, int h, int stride, const void* p) {
        return Three() ? Call("grLfbWriteRegion", buffer, x, y, format, w, h, FXFALSE, stride, p)
                       : Call("grLfbWriteRegion", buffer, x, y, format, w, h, stride, p);
    };
    Seed(7);
    for (int i = 0; i < 64 * 64; i++)
        src[i] = FxU32(Random(0x8000)) << 17 ^ FxU32(Random(0x8000)) << 8 ^ FxU32(Random(0x8000));
    for (int f = 0; f < 17; f++) {
        Call("grDepthMask", FXTRUE), Clear(0x00808080, 0, 0x7777);
        const FxU32 a = region(GR_BUFFER_BACKBUFFER, 5, 3, f, 16, 2, 64, src);
        char what[64];
        snprintf(what, sizeof(what), "source format %x: %lx, colour", f, static_cast<unsigned long>(a));
        Words(what, ReadColor(GR_BUFFER_BACKBUFFER, 3, 1) + 3 * kW, 24);
        Words("  depth", ReadDepth(3, 1) + 3 * kW, 24);
        const FxU32 b = region(GR_BUFFER_AUXBUFFER, 5, 3, f, 16, 2, 64, src);
        snprintf(what, sizeof(what), "  to the depth buffer: %lx", static_cast<unsigned long>(b));
        Words(what, ReadDepth(3, 1) + 3 * kW, 24);
    }
    // Sizes past the screen, none, odd ones.
    static const int kPlaces[][4] = {{630, 100, 16, 4}, {0, 470, 16, 20}, {640, 0, 4, 4}, {0, 480, 4, 4},
                                     {3, 3, 0, 4},      {3, 3, 4, 0},     {1, 1, 3, 3},   {639, 479, 1, 1}};
    for (const auto& p : kPlaces) {
        Clear(0);
        const FxU32 r = region(GR_BUFFER_BACKBUFFER, p[0], p[1], GR_LFBWRITEMODE_565, p[2], p[3], 64, src);
        const FxU16* px = ReadColor();
        P("%d,%d %dx%d: %lx, %08x\n", p[0], p[1], p[2], p[3], static_cast<unsigned long>(r), Hash(px, kW * kH * 2));
        static FxU16 back[64 * 64];
        memset(back, 0xEE, sizeof(back));
        const FxU32 r2 = Call("grLfbReadRegion", GR_BUFFER_BACKBUFFER, p[0], p[1], p[2], p[3], 128, back);
        P("  read: %lx, %08x\n", static_cast<unsigned long>(r2), Hash(back, sizeof(back)));
    }
    for (int b = 0; b < 6; b++) {
        static FxU16 back[16];
        memset(back, 0xEE, sizeof(back));
        P("grLfbReadRegion of buffer %d: %lx, %04x\n", b,
          static_cast<unsigned long>(Call("grLfbReadRegion", b, 0, 0, 4, 1, 32, back)), back[0]);
    }
    // A lower-left origin: which row is y 0, for writes, reads, locks, clears and triangles.
    Call("grSstOrigin", GR_ORIGIN_LOWER_LEFT);
    Clear(0);
    region(GR_BUFFER_BACKBUFFER, 0, 0, GR_LFBWRITEMODE_565, 16, 2, 64, src);
    const FxU16* px = ReadColor();
    P("lower left: written at 0,0 read back at row 0 %04x, row 1 %04x, row 478 %04x, row 479 %04x\n", px[0],
      At(px, 0, 1), At(px, 0, 478), At(px, 0, 479));
    Clear(0);
    Constant(0xFFFF0000);
    Quad(0, 0, 8, 1, Vtx(0, 0));
    px = ReadColor();
    P("a quad of y 0 to 1: row 0 %04x, row 479 %04x\n", px[0], At(px, 0, 479));
    Call("grClipWindow", 0, 0, 640, 100);
    Clear(0xFFFFFF);
    px = ReadColor();
    P("cleared in the clip window 0,0-640,100: rows 0 %04x, 100 %04x, 379 %04x, 380 %04x, 479 %04x\n", px[0],
      At(px, 0, 100), At(px, 0, 379), At(px, 0, 380), At(px, 0, 479));
    for (int origin = 0; origin < 2; origin++) {
        GrLfbInfo_t i;
        memset(&i, 0, sizeof(i));
        i.size = sizeof(i);
        if (Call("grLfbLock", 0, 1, 0xFF, origin, 0, &i)) {
            const FxU16* p = static_cast<const FxU16*>(i.lfbPtr);
            P("read lock of origin %d: first row %04x, row 479 %04x\n", origin, p[0], p[479 * i.strideInBytes / 2]);
            Call("grLfbUnlock", 0, 1);
        }
    }
}

// ---------------------------------------------------------------- 30 to 33: swaps, statistics, the rest

void Swaps() {
    if (!Open()) return;
    for (int interval = 0; interval <= 4; interval++) {
        for (int i = 0; i < 5; i++) Swap(interval);
        Call("grSstIdle");
        const DWORD start = GetTickCount();
        int most = 0;
        for (int i = 0; i < 60; i++) {
            Clear(FxU32(i) * 0x040404);
            Swap(interval);
            const int pending = Three() ? 0 : int(Call("grBufferNumPending"));
            most = pending > most ? pending : most;
        }
        const DWORD called = GetTickCount() - start;
        if (Three()) Call("grFinish");
        else Call("grSstIdle");
        // (Rounded: within the machine's own pace.)
        P("60 swaps of interval %d: %lu tenths of a second, %lu until idle, %d pending at most\n", interval,
          (called + 50) / 100, (GetTickCount() - start + 50) / 100, most);
    }
    P("idle: busy %lx, status %lx, pending %lx\n", static_cast<unsigned long>(Call("grSstIsBusy")),
      static_cast<unsigned long>(Call("grSstStatus")), static_cast<unsigned long>(Call("grBufferNumPending")));
    FxU32 least = ~0u, most = 0;
    int on = 0, off = 0;
    for (const DWORD start = GetTickCount(); GetTickCount() - start < 200;) {
        const FxU32 line = Call("grSstVideoLine");
        least = line < least ? line : least, most = line > most ? line : most;
        (Call("grSstVRetraceOn") ? on : off)++;
    }
    P("grSstVideoLine from %lu to %lu; grSstVRetraceOn %d%% of the time\n", static_cast<unsigned long>(least),
      static_cast<unsigned long>(most), on * 100 / (on + off));
    // What the buffers hold after a swap, with two and three of them.
    for (int buffers = 2; buffers <= 3; buffers++) {
        Close();
        if (!Open(GR_RESOLUTION_640x480, buffers)) return;
        for (int i = 1; i <= 7; i++) {
            Clear(FxU32(i) << 21);
            Swap(1);
            if (!Three()) Call("grSstIdle");
            const unsigned back = ReadColor(GR_BUFFER_BACKBUFFER, 0, 1)[0],
                           front = ReadColor(GR_BUFFER_FRONTBUFFER, 0, 1)[0];
            P("%d buffers, frame %d shown: back %04x, front %04x\n", buffers, i << 2, back, front);
        }
        Call("grRenderBuffer", GR_BUFFER_FRONTBUFFER);
        Clear(0x0000FF);
        P("cleared with the front buffer to be drawn: back %04x, front %04x\n", ReadColor(GR_BUFFER_BACKBUFFER)[0],
          ReadColor(GR_BUFFER_FRONTBUFFER)[0]);
    }
}

void Statistics() {
    if (!Open()) return;
    GrSstPerfStats_t s;
    auto tell = [&](const char* what) {
        Call("grSstIdle");
        memset(&s, 0xEE, sizeof(s));
        Call("grSstPerfStats", &s);
        FxU32 processed = 0xEE, drawn = 0xEE;
        Call("grTriStats", &processed, &drawn);
        P("%s: in %lu, chroma %lu, depth %lu, alpha %lu, out %lu; triangles %lu, drawn %lu\n", what,
          static_cast<unsigned long>(s.pixelsIn), static_cast<unsigned long>(s.chromaFail),
          static_cast<unsigned long>(s.zFuncFail), static_cast<unsigned long>(s.aFuncFail),
          static_cast<unsigned long>(s.pixelsOut), static_cast<unsigned long>(processed),
          static_cast<unsigned long>(drawn));
        Call("grSstResetPerfStats");
        Call("grResetTriStats");
    };
    tell("at first"), tell("reset");
    const GrVertex v = Vtx(0, 0);
    Quad(10, 10, 100, 50, v), tell("a quad of 5000 pixels");
    Clear(0), tell("a clear");
    Call("grAlphaTestFunction", GR_CMP_NEVER), Quad(10, 10, 100, 50, v), tell("alpha test NEVER");
    Call("grAlphaTestFunction", GR_CMP_ALWAYS);
    Call("grDepthBufferMode", GR_DEPTHBUFFER_ZBUFFER), Call("grDepthBufferFunction", GR_CMP_NEVER),
        Quad(10, 10, 100, 50, v), tell("depth test NEVER");
    Call("grDepthBufferMode", GR_DEPTHBUFFER_DISABLE);
    Call("grChromakeyMode", 1), Call("grChromakeyValue", 0xFFFFFF), Quad(10, 10, 100, 50, v), tell("all keyed");
    Call("grChromakeyMode", 0);
    Call("grClipWindow", 0, 0, 60, 480), Quad(10, 10, 100, 50, v), tell("half clipped");
    Call("grClipWindow", 0, 0, 640, 480);
    Call("grCullMode", GR_CULL_NEGATIVE), Quad(10, 10, 100, 50, v), tell("negative culled");
    Call("grCullMode", GR_CULL_POSITIVE), Quad(10, 10, 100, 50, v), tell("positive culled");
    Call("grCullMode", GR_CULL_DISABLE);
    Tri(Vtx(10, 10), Vtx(10, 10), Vtx(100, 50)), tell("a triangle without an area");
    GrVertex a = Vtx(10, 10), b = Vtx(50, 10);
    Call("grDrawPoint", &a), tell("a point");
    Call("grDrawLine", &a, &b), tell("a line of 40 pixels");
    Call("grAADrawTriangle", &a, &b, &v, 1, 1, 1), tell("an antialiased triangle");
}

void Rest() {
    if (!Open()) return;
    for (int m = 0; m < 6; m++) P("grSstControl(%d): %lx\n", m, static_cast<unsigned long>(Call("grSstControl", m)));
    P("grSstControl(1): %lx\n", static_cast<unsigned long>(Call("grSstControl", 1)));
    for (int r = 0; r < 16; r += 7)
        P("grSstVidMode(0, %d): %lx\n", r, static_cast<unsigned long>(Call("grSstVidMode", 0, r)));
    P("grCheckForRoom(100): %lx\n", static_cast<unsigned long>(Call("grCheckForRoom", 100)));
    for (const float g : {1.0f, 1.7f, 0.5f, 2.2f}) Call("grGammaCorrectionValue", g);
    Clear(0x808080);
    P("after grGammaCorrectionValue the buffer still reads %04x\n", ReadColor()[0]);
    // What the 3dfx logo of grGlideShamelessPlug draws at a swap.
    Call("grGlideShamelessPlug", FXTRUE);
    Clear(0);
    Swap(1);
    const FxU16* px = ReadColor(GR_BUFFER_FRONTBUFFER);
    int x0 = kW, y0 = kH, x1 = -1, y1 = -1;
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++)
            if (At(px, x, y)) x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
    P("the shameless plug: %d,%d to %d,%d, %08x\n", x0, y0, x1, y1, Hash(px, kW * kH * 2));
    Call("grGlideShamelessPlug", FXFALSE);
    P("grSstConfigPipeline: %lx\n", static_cast<unsigned long>(Call("grSstConfigPipeline", 0, 0, 0)));
}

// Drawn with Glide closed, or never opened: whether it comes back.
void Closed() {
    Call("grGlideInit");
    P("initialized\n");
    P("grLfbUnlock: %lx\n", static_cast<unsigned long>(Call("grLfbUnlock", 0, 1)));
    P("grTexMinAddress %lx, Max %lx\n", static_cast<unsigned long>(Call("grTexMinAddress", 0)),
      static_cast<unsigned long>(Call("grTexMaxAddress", 0)));
    Call("grSstWinClose"), P("closed without having opened\n");
    if (!Open()) return;
    P("opened\n");
    Call("grSstWinClose"), P("closed\n");
    Call("grSstWinClose"), P("closed twice\n");
    Call("grGlideShutdown"), P("shut down\n");
    Call("grGlideShutdown"), P("shut down twice\n");
    Call("grGlideInit"), P("initialized again\n");
    P("opened again: %d\n", Open());
}

// The 3dfx logo as Glide opens, and grSplash.
void Splash() {
    const DWORD start = GetTickCount();
    if (!Open()) return;
    P("opened, with 3dfx's logo not turned off, in %lu seconds\n", (GetTickCount() - start + 500) / 1000);
    P("the front buffer after it: %08x\n", Hash(ReadColor(GR_BUFFER_FRONTBUFFER), kW * kH * 2));
    const DWORD again = GetTickCount();
    Clear(0);
    Call("grSplash", 0.0f, 0.0f, 640.0f, 480.0f, 30);
    P("grSplash of frame 30: %lu seconds, back buffer %08x\n", (GetTickCount() - again + 500) / 1000,
      Hash(ReadColor(), kW * kH * 2));
}

// Glide 2.1's frame buffer, taken whole.
void OldBuffer() {
    if (!Open()) return;
    Clear(0x00FF0000);
    Call("grLfbBegin");
    for (int b = 0; b < 3; b++)
        P("grLfbGetReadPtr(%d) %d, grLfbGetWritePtr %d\n", b, Call("grLfbGetReadPtr", b) != 0,
          Call("grLfbGetWritePtr", b) != 0);
    const FxU32 r0 = Call("grLfbGetReadPtr", 0), r1 = Call("grLfbGetReadPtr", 1), w1 = Call("grLfbGetWritePtr", 1),
                w0 = Call("grLfbGetWritePtr", 0);
    P("write front and back: %lx apart; read: %lx\n", static_cast<unsigned long>(w1 - w0),
      static_cast<unsigned long>(r1 - r0));
    if (const volatile FxU16* p = reinterpret_cast<const volatile FxU16*>(UINT_PTR(r1))) P("read %04x\n", p[0]);
    for (const int mode : {0, 1, 2, 4, 5}) {
        Call("grLfbWriteMode", mode), Call("grLfbBypassMode", 1), Call("grLfbOrigin", 0);
        if (volatile FxU32* p = reinterpret_cast<volatile FxU32*>(UINT_PTR(Call("grLfbGetWritePtr", 1))))
            for (int i = 0; i < 4; i++) p[i] = 0x12345678u << i;
        const FxU16* px = reinterpret_cast<const FxU16*>(UINT_PTR(Call("grLfbGetReadPtr", 1)));
        FxU16 row[10];
        for (int i = 0; i < 10; i++) row[i] = px ? px[i] : 0;
        P("mode %x", mode), Words("", row, 10);
    }
    Call("grLfbEnd");
}

}  // namespace

const Section kApiSections[] = {{1, "the machine and the DLL", Machine, 30, 7},
                                {2, "the DLL's exports", Exports, 30, 7},
                                {3, "the hardware as it is reported", Hardware, 60, 3},
                                {4, "every resolution opened", Resolutions, 400, 6},
                                {5, "the other arguments of grSstWinOpen", OpenArguments, 300, 6},
                                {6, "the program's window", Window, 60, 6},
                                {7, "the state just opened", FirstState, 60, 6},
                                {8, "what each call sets of the state", States, 120, 6},
                                {10, "the texture memory sizes", Sizes, 60, 7},
                                {11, "the fog tables' helpers", FogTables, 30, 7},
                                {12, "the other helpers", Helpers, 30, 3},
                                {13, "3df files", Files, 60, 7},
                                {14, "the texture manager", Manager, 60, 3},
                                {20, "frame buffer locks", Locks, 60, 6},
                                {21, "writes to a locked frame buffer", LockWrites, 120, 6},
                                {22, "writes through the pixel pipeline", PipelineWrites, 120, 6},
                                {23, "region writes and reads, and the lower-left origin", Regions, 120, 6},
                                {30, "swaps", Swaps, 120, 7},
                                {31, "pixel and triangle statistics", Statistics, 60, 3},
                                {32, "the rest of the calls", Rest, 60, 3},
                                {33, "calls while Glide is closed", Closed, 60, 2},
                                {40, "Glide 2.1's frame buffer", OldBuffer, 60, 1},
                                {121, "3dfx's logo", Splash, 90, 3},
                                {0, nullptr, nullptr, 0, 0}};
