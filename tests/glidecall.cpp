// Calls a Glide DLL by its exports' names, draws with it and reads back (glidecall.h).
#include "glidecall.h"

#include <cstdarg>

FILE* g_out;
static volatile LONG g_ownBeat;
volatile LONG* g_beat = &g_ownBeat;
char* g_lastCall;
int g_glide = 2;
HWND g_window;

const char* DllName(int glide) { return glide == 3 ? "glide3x.dll" : glide == 21 ? "glide.dll" : "glide2x.dll"; }

int g_broken;

namespace {
HMODULE g_dll;
FxU32 g_context;
}  // namespace

// ---------------------------------------------------------------- the DLL's functions

void* Export(const char* name, int bytes) {
    char full[96];
    snprintf(full, sizeof(full), "_%s@%d", name, bytes);
    if (void* p = reinterpret_cast<void*>(GetProcAddress(g_dll, full))) return p;
    return reinterpret_cast<void*>(GetProcAddress(g_dll, full + 1));
}

bool Has(const char* name, int args) { return Export(name, args * 4) != nullptr; }

namespace {
// 3dfx's own answer to an error it takes for fatal is a message box, Glide shut down and the program
// ended. This one goes into the answers instead, and back out of the call that made it.
void* g_back[5];
bool g_canGoBack;
DWORD g_thread;  // the one calling
void ErrorSaid(const char* text, FxBool fatal) {
    char line[256];
    snprintf(line, sizeof(line), "%s", text ? text : "");
    for (char* c = line; *c; c++)
        if (*c == '\r' || *c == '\n') *c = ' ';
    P(" {%s \"%s\"}", fatal ? "fatal" : "error", line);
    fflush(g_out);
    g_broken += fatal != 0;
    if (!fatal || !g_canGoBack) return;
    g_canGoBack = false;
    __builtin_longjmp(g_back, 1);
}
FxU32 Push(void* p, int n, const FxU32* a);

// (Glide sets its own again as it starts.)
bool SetsErrors(const char* name) {
    for (const char* n :
         {"grGlideInit", "grSstQueryBoards", "grSstQueryHardware", "grSstWinOpen", "grSstOpen", "grGlideShutdown"})
        if (!strcmp(name, n)) return true;
    return false;
}

void CatchErrors() {
    void* const set = Export("grErrorSetCallback", 4);
    const FxU32 ours = FxU32(reinterpret_cast<UINT_PTR>(&ErrorSaid));
    if (set) Push(set, 1, &ours);
}

FxU32 Push(void* p, int n, const FxU32* a) {
    // The arguments pushed as they are: the callee takes them off.
    FxU32 result;
    __asm__ volatile(
        "movl %%esp, %%edi\n\t"
        "movl %[n], %%ecx\n\t"
        "1: testl %%ecx, %%ecx\n\t"
        "jz 2f\n\t"
        "decl %%ecx\n\t"
        "pushl (%[a],%%ecx,4)\n\t"
        "jmp 1b\n\t"
        "2: call *%[p]\n\t"
        "movl %%edi, %%esp"
        : "=a"(result)
        : [n] "m"(n), [a] "S"(a), [p] "b"(p)
        : "ecx", "edx", "edi", "memory", "cc");
    return result;
}
// A crash inside a call goes into the answers too, and back out of the call. (Not from within the
// exception's handling: the thread goes on in LeaveCall.)
void LeaveCall() { __builtin_longjmp(g_back, 1); }
LONG WINAPI Crashed(EXCEPTION_POINTERS* e) {
    static int crashes;
    if (!g_canGoBack || GetCurrentThreadId() != g_thread || ++crashes > 100) return EXCEPTION_CONTINUE_SEARCH;
    g_canGoBack = false;
    g_broken++;
    P(" {crash %lx}", e->ExceptionRecord->ExceptionCode);
    fflush(g_out);
    e->ContextRecord->Eip = DWORD(reinterpret_cast<UINT_PTR>(&LeaveCall));
    e->ContextRecord->EFlags &= ~0x500u;  // (no direction flag, no single step)
    return EXCEPTION_CONTINUE_EXECUTION;
}
__attribute__((noinline)) FxU32 Guarded(void* p, int n, const FxU32* a) {
    static unsigned long handlers;  // (the exception handlers in place: those of the call left are gone with it)
    handlers = __readfsdword(0);
    if (__builtin_setjmp(g_back)) {
        __writefsdword(0, handlers);
        return 0;
    }
    g_thread = GetCurrentThreadId();
    g_canGoBack = true;
    const FxU32 result = Push(p, n, a);
    g_canGoBack = false;
    return result;
}
}  // namespace

FxU32 CallExport(const char* name, int n, const FxU32* a) {
    // (The last few looked up: the drawing calls.)
    static struct {
        const char* name;
        int n;
        void* p;
        bool setsErrors;
    } known[64];
    const unsigned slot = unsigned(UINT_PTR(name) >> 2 ^ UINT_PTR(name) >> 8) % 64;
    auto& k = known[slot];
    if (k.name != name || k.n != n) k = {name, n, Export(name, n * 4), SetsErrors(name)};
    if (!k.p) {
        static const char* missing[64];
        static int count;
        for (int i = 0; i < count; i++)
            if (!strcmp(missing[i], name)) return 0;
        if (count < 64) missing[count++] = name;
        P("(no %s with %d arguments)\n", name, n);
        return 0;
    }
    if (g_lastCall) strncpy(g_lastCall, name, 63);
    const FxU32 result = Guarded(k.p, n, a);
    *g_beat = *g_beat + 1;
    if (k.setsErrors) CatchErrors();
    return result;
}

bool Load() {
    if (!g_dll) g_dll = LoadLibraryA(DllName(g_glide));
    SetUnhandledExceptionFilter(Crashed);
    return g_dll != nullptr;
}

// ---------------------------------------------------------------- opening and the plain state

namespace {
bool g_open;
}

FxU32 WindowToOpen() {
    static HWND made;
    if (!g_window && Three() && !made) {
        made = CreateWindowA("STATIC", "glide", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, nullptr, nullptr,
                             GetModuleHandleA(nullptr), nullptr);
        SetForegroundWindow(made);
    }
    return FxU32(reinterpret_cast<UINT_PTR>(g_window ? g_window : made));
}

bool Open(int res, int color, int aux, int format, int origin) {
    Call("grGlideInit");
    if (g_glide != 21) {
        GrHwConfiguration hw;
        memset(&hw, 0, sizeof(hw));
        if (!Three()) Call("grSstQueryHardware", &hw);
    }
    Call("grSstSelect", 0);
    if (g_glide == 21)
        g_context = Call("grSstOpen", res, GR_REFRESH_60Hz, format, origin, 0 /* GR_SMOOTHING_DISABLE */, color);
    else g_context = Call("grSstWinOpen", WindowToOpen(), res, GR_REFRESH_60Hz, format, origin, color, aux);
    if (!g_context) {
        P("(not opened)\n");
        return false;
    }
    g_open = true;
    Base();
    return true;
}

void Close() {
    if (!g_open) return;
    g_open = false;
    if (Three()) Call("grSstWinClose", g_context);
    else if (g_glide == 2) Call("grSstWinClose");
    Call("grGlideShutdown");
}

void Base() {
    if (Three()) {
        static const struct {
            int param, offset;
        } kLayout[] = {{GR_PARAM_XY, 0},   {GR_PARAM_RGB, 12}, {GR_PARAM_Z, 24},   {GR_PARAM_A, 28}, {GR_PARAM_Q, 32},
                       {GR_PARAM_ST0, 36}, {GR_PARAM_Q0, 44},  {GR_PARAM_ST1, 48}, {GR_PARAM_Q1, 56}};
        Call("grCoordinateSpace", GR_WINDOW_COORDS);
        for (const auto& l : kLayout) Call("grVertexLayout", l.param, l.offset, GR_PARAM_ENABLE);
        Call("grStippleMode", GR_STIPPLE_DISABLE);
    } else {
        Call("grHints", GR_HINT_STWHINT, 0x1F);  // (each TMU's own s, t and w)
    }
    Call("grRenderBuffer", GR_BUFFER_BACKBUFFER);
    Call("grClipWindow", 0, 0, kW, kH);
    Call("grAlphaBlendFunction", GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ONE, GR_BLEND_ZERO);
    Call("grAlphaTestFunction", GR_CMP_ALWAYS);
    Call("grAlphaTestReferenceValue", 0);
    Call("grChromakeyMode", GR_CHROMAKEY_DISABLE);
    Call("grColorMask", FXTRUE, FXFALSE);
    Call("grCullMode", GR_CULL_DISABLE);
    Call("grDepthBufferMode", GR_DEPTHBUFFER_DISABLE);
    Call("grDepthBufferFunction", GR_CMP_ALWAYS);
    Call("grDepthMask", FXFALSE);
    Call("grDepthBiasLevel", 0);
    Call("grDitherMode", GR_DITHER_DISABLE);
    Call("grFogMode", GR_FOG_DISABLE);
    Call("grFogColorValue", 0);
    Call("grAlphaControlsITRGBLighting", FXFALSE);
    for (int t = 0; t < 2; t++) {
        Call("grTexClampMode", t, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
        Call("grTexFilterMode", t, GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED);
        Call("grTexMipMapMode", t, GR_MIPMAP_DISABLE, FXFALSE);
        Call("grTexLodBiasValue", t, 0.0f);
        Call("grTexMultibase", t, FXFALSE);
        TexCombine(t, GR_COMBINE_FUNCTION_LOCAL, kNone, GR_COMBINE_FUNCTION_LOCAL, kNone, 0, 0);
    }
    Constant(0xFFFFFFFF);
}

void Clear(FxU32 color, int alpha, FxU32 depth) { Call("grBufferClear", color, alpha, depth); }
void Swap(int interval) { Call("grBufferSwap", interval); }

// ---------------------------------------------------------------- drawing

GrVertex Vtx(float x, float y) {
    GrVertex v;
    memset(&v, 0, sizeof(v));
    v.x = x, v.y = y;
    v.oow = v.tmuvtx[0].oow = v.tmuvtx[1].oow = 1.0f;
    v.a = 255.0f;
    return v;
}
void Tri(const GrVertex& a, const GrVertex& b, const GrVertex& c) { Call("grDrawTriangle", &a, &b, &c); }
void Quad4(float x, float y, float w, float h, const GrVertex (&c)[4]) {
    GrVertex v[4];
    for (int i = 0; i < 4; i++) v[i] = c[i], v[i].x = i & 1 ? x + w : x, v[i].y = i & 2 ? y + h : y;
    Tri(v[0], v[1], v[3]);
    Tri(v[0], v[3], v[2]);
}
void Quad(float x, float y, float w, float h, const GrVertex& v) {
    const GrVertex four[4] = {v, v, v, v};
    Quad4(x, y, w, h, four);
}
void Cell(int n, const GrVertex& v) { Quad(float(n % kCells * kCell), float(n / kCells * kCell), kCell, kCell, v); }

void ColorCombine(int fn, int factor, int local, int other, int invert) {
    Call("grColorCombine", fn, factor, local, other, invert);
}
void AlphaCombine(int fn, int factor, int local, int other, int invert) {
    Call("grAlphaCombine", fn, factor, local, other, invert);
}
void TexCombine(int tmu, int fn, int factor, int afn, int afactor, int invert, int ainvert) {
    Call("grTexCombine", tmu, fn, factor, afn, afactor, invert, ainvert);
}
void Constant(FxU32 argb) {
    ColorCombine(GR_COMBINE_FUNCTION_LOCAL, kNone, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_CONSTANT, 0);
    AlphaCombine(GR_COMBINE_FUNCTION_LOCAL, kNone, GR_COMBINE_LOCAL_CONSTANT, GR_COMBINE_OTHER_CONSTANT, 0);
    Call("grConstantColorValue", argb);
}
void Iterated() {
    ColorCombine(GR_COMBINE_FUNCTION_LOCAL, kNone, GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_CONSTANT, 0);
    AlphaCombine(GR_COMBINE_FUNCTION_LOCAL, kNone, GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_CONSTANT, 0);
}
void Textured() {
    ColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE, GR_COMBINE_LOCAL_CONSTANT,
                 GR_COMBINE_OTHER_TEXTURE, 0);
    AlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE, GR_COMBINE_LOCAL_CONSTANT,
                 GR_COMBINE_OTHER_TEXTURE, 0);
}

int Lod(int log2) { return Three() ? log2 : 8 - log2; }
int Aspect(int log2) { return Three() ? log2 : 3 - log2; }

GrTexInfo TexInfo(int small, int large, int aspect, int format, void* data) {
    GrTexInfo i;
    i.smallLod = Lod(small), i.largeLod = Lod(large), i.aspectRatio = Aspect(aspect), i.format = format, i.data = data;
    return i;
}

void Texture(int tmu, int log2, int aspect, int format, bool levels, FxU32 at, FxU32 (*texel)(int, int, int)) {
    static FxU16 data[256 * 256 * 2];
    FxU8* const bytes = reinterpret_cast<FxU8*>(data);
    int n = 0;
    for (int l = log2; l >= (levels ? 0 : log2); l--) {
        const int side = 1 << l;
        const int w = aspect < 0 ? (side >> -aspect ? side >> -aspect : 1) : side,
                  h = aspect > 0 ? (side >> aspect ? side >> aspect : 1) : side;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++, n++)
                if (format >= GR_TEXFMT_16BIT) data[n] = FxU16(texel(l, x, y));
                else bytes[n] = FxU8(texel(l, x, y));
    }
    GrTexInfo i = TexInfo(levels ? 0 : log2, log2, aspect, format, data);
    Call("grTexDownloadMipMap", tmu, at, GR_MIPMAPLEVELMASK_BOTH, &i);
    Call("grTexSource", tmu, at, GR_MIPMAPLEVELMASK_BOTH, &i);
}

void Palette(int tmu, const FxU32* entries, bool alpha) {
    if (Three()) Call("grTexDownloadTable", alpha ? GR_TEXTABLE_PALETTE_6666_EXT : GR_TEXTABLE_PALETTE, entries);
    else Call("grTexDownloadTable", tmu, GR_TEXTABLE_PALETTE, entries);
}

// ---------------------------------------------------------------- what was drawn

namespace {
const FxU16* Read(FxU16* px, int buffer, int y, int rows) {
    memset(px + y * kW, 0xCC, size_t(rows) * kW * 2);
    if (g_glide == 21) {  // (it has the buffer itself instead, 1024 pixels to a row)
        Call("grLfbBegin");
        if (const FxU16* const from = reinterpret_cast<const FxU16*>(UINT_PTR(Call("grLfbGetReadPtr", buffer))))
            for (int i = y; i < y + rows; i++) memcpy(px + i * kW, from + i * 1024, kW * 2);
        else P("(grLfbGetReadPtr gave nothing)\n");
        Call("grLfbEnd");
    } else if (!Call("grLfbReadRegion", buffer, 0, y, kW, rows, kW * 2, px + y * kW)) {
        P("(grLfbReadRegion failed)\n");
    }
    return px;
}
int CellRows(int n) { return (n + kCells - 1) / kCells * kCell; }
}  // namespace
const FxU16* ReadColor(int buffer, int y, int rows) {
    static FxU16 px[kW * kH];
    return Read(px, buffer, y, rows);
}
const FxU16* ReadDepth(int y, int rows) {
    static FxU16 px[kW * kH];
    return Read(px, GR_BUFFER_AUXBUFFER, y, rows);
}
const FxU16* ReadCells(int n) { return ReadColor(GR_BUFFER_BACKBUFFER, 0, CellRows(n)); }
const FxU16* ReadDepthCells(int n) { return ReadDepth(0, CellRows(n)); }
FxU16 At(const FxU16* px, int x, int y) { return px[y * kW + x]; }
FxU16 CellAt(const FxU16* px, int n, int dx, int dy) {
    return At(px, n % kCells * kCell + dx, n / kCells * kCell + dy);
}

// ---------------------------------------------------------------- the output

void P(const char* format, ...) {
    va_list a;
    va_start(a, format);
    vfprintf(g_out, format, a);
    *g_beat = *g_beat + 1;
    va_end(a);
    const size_t n = strlen(format);
    if (n && format[n - 1] == '\n') fflush(g_out);
}

void Words(const char* what, const FxU16* v, int n) {
    P("%s:", what);
    for (int i = 0; i < n;) {
        int same = 1;
        while (i + same < n && v[i + same] == v[i]) same++;
        if (same > 1) P(" %04x*%d", v[i], same);
        else P(" %04x", v[i]);
        i += same;
    }
    P("\n");
}
void Cells(const char* what, const FxU16* px, int from, int n) {
    static FxU16 v[kAllCells];
    for (int i = 0; i < n; i++) v[i] = CellAt(px, from + i);
    Words(what, v, n);
}
void Dwords(const char* what, const void* p, int bytes) {
    const FxU32* const d = static_cast<const FxU32*>(p);
    P("%s:", what);
    for (int i = 0; i < bytes / 4; i++) P(" %lx", static_cast<unsigned long>(d[i]));
    P("\n");
}
unsigned Hash(const void* p, size_t bytes) {
    unsigned h = 2166136261u;
    for (size_t i = 0; i < bytes; i++) h = (h ^ static_cast<const unsigned char*>(p)[i]) * 16777619u;
    return h;
}

namespace {
unsigned g_seed = 1;
}
float Exp2(float x) {
    // The whole part through the exponent, the rest by its series.
    int whole = int(x);
    if (float(whole) > x) whole--;
    const double f = (double(x) - whole) * 0.6931471805599453;
    double sum = 1, term = 1;
    for (int i = 1; i < 14; i++) sum += term *= f / i;
    for (; whole > 0; whole--) sum *= 2;
    for (; whole < 0; whole++) sum /= 2;
    return float(sum);
}
void Seed(unsigned s) { g_seed = s; }
int Random(int n) {
    g_seed = g_seed * 1103515245u + 12345u;
    return int((g_seed >> 16 & 0x7FFF) * unsigned(n) >> 15);
}

void Pump(int ms) {
    const DWORD start = GetTickCount();
    for (;;) {
        MSG m;
        while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) TranslateMessage(&m), DispatchMessageA(&m);
        if (GetTickCount() - start >= DWORD(ms)) return;
        Sleep(5);
    }
}
