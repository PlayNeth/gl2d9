// glideprobe, sections 100 to 119: what Glide 3 has of its own.
#include "glideprobe.h"

namespace {

void Gets(const char* when) {
    P("%s\n", when);
    for (int what = 0; what <= 0x30; what++) {
        P(" %02x:", what);
        for (const int bytes : {0, 1, 4, 8, 12, 16, 28, 32, 64}) {
            FxI32 v[20];
            memset(v, 0xEE, sizeof(v));
            const FxU32 r = Call("grGet", what, bytes, v);
            if (!r) continue;
            P(" [%d: %lu", bytes, static_cast<unsigned long>(r));
            for (int i = 0; i < 16; i++)
                if (v[i] != FxI32(0xEEEEEEEE)) P(" %lx", static_cast<unsigned long>(v[i]));
            P("]");
        }
        P("\n");
    }
}

void AllGets() {
    if (!Open()) return;
    Gets("open");
    Close();
    if (Open(GR_RESOLUTION_800x600, 3, 0)) Gets("open, 800x600, three buffers and no depth");
}

void Strings() {
    if (!Open()) return;
    {
        for (int what = 0x9F; what <= 0xA6; what++) {
            const char* const s = reinterpret_cast<const char*>(UINT_PTR(Call("grGetString", what)));
            P("grGetString(%x): %s\n", what, s ? s : "(null)");
        }
        static const char* const kNames[] = {"grFogCoordEXT",
                                             "grTexChromaModeExt",
                                             "grTexChromaRangeExt",
                                             "grChromaRangeModeExt",
                                             "grChromaRangeExt",
                                             "grSstWinOpen",
                                             "grGetRegistryOrEnvironmentStringExt",
                                             "grTexDownloadTableExt",
                                             "txImgQuantize",
                                             "grSetGammaRampExt",
                                             "grTexNCCTableExt",
                                             "guQueryResolutionsExt",
                                             "grGet"};
        for (const char* n : kNames) P("grGetProcAddress(%s): %d\n", n, Call("grGetProcAddress", n) != 0);
    }
}

void QueryResolutions() {
    Call("grGlideInit");
    Call("grSstSelect", 0);
    static const int kAsk[][4] = {{-1, -1, -1, -1}, {7, -1, -1, -1}, {-1, 0, -1, -1}, {-1, -1, 2, 1},
                                  {-1, -1, 3, 1},   {8, 0, 2, 1},    {14, 0, 2, 0},   {-1, -1, 9, -1}};
    for (const auto& a : kAsk) {
        GrResolution want = {a[0], a[1], a[2], a[3]};
        static GrResolution got[400];
        const int bytes = int(Call("grQueryResolutions", &want, nullptr));
        memset(got, 0xEE, sizeof(got));
        P("%d %d %d %d: %d bytes", a[0], a[1], a[2], a[3], bytes);
        if (bytes > 0 && bytes <= int(sizeof(got))) {
            const int again = int(Call("grQueryResolutions", &want, got));
            P(", %d;", again);
            for (int i = 0; i < bytes / int(sizeof(GrResolution)); i++)
                P(" %d.%d.%d.%d", got[i].resolution, got[i].refresh, got[i].numColorBuffers, got[i].numAuxBuffers);
        }
        P("\n");
    }
}

// ---------------------------------------------------------------- vertex arrays

void Picture(const char* what) {
    const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, 0, 64);
    P("%s: %08x;", what, Hash(px, kW * 64 * 2));
    for (int y = 4; y < 36; y += 8) {
        P(" ");
        for (int x = 4; x < 76; x += 8) P("%04x.", At(px, x, y));
    }
    P("\n");
}

GrVertex g_v[24];
GrVertex* g_p[24];
const char* const kModes[] = {"points",       "line strip", "lines",           "polygon",      "triangle strip",
                              "triangle fan", "triangles",  "strip continued", "fan continued"};
bool OpenArrays() {
    if (!Open()) return false;
    for (int i = 0; i < 24; i++) {
        g_v[i] = Vtx(float(i / 2 * 8), float(i % 2 * 16));
        g_v[i].r = float(i * 10), g_v[i].g = float(255 - i * 10), g_v[i].b = float(i % 3 * 100);
        g_p[i] = &g_v[i];
    }
    Iterated();
    return true;
}
void Array(const char* kind, int mode, int count) {
    char what[64];
    snprintf(what, sizeof(what), "%s%s of %d", kind, kModes[mode], count);
    Clear(0), Call("grDrawVertexArray", mode, count, g_p), Picture(what);
    Clear(0), Call("grDrawVertexArrayContiguous", mode, count, g_v, sizeof(GrVertex)), Picture("  contiguous");
}
// Continued: a strip and a fan in two calls.
void Continued() {
    for (int k = 0; k < 2; k++) {
        Clear(0);
        Call("grDrawVertexArray", GR_TRIANGLE_STRIP + k, 5, g_p),
            Call("grDrawVertexArray", GR_TRIANGLE_STRIP_CONTINUE + k, 4, g_p + 5);
        Picture(k ? "a fan of 5 and 4 more" : "a strip of 5 and 4 more");
    }
}

void Arrays() {
    if (!OpenArrays()) return;
    for (int mode = 0; mode < 9; mode++)
        for (const int count : {0, 1, 2, 3, 4, 7, 12}) Array("", mode, count);
    Continued();
}

void CullingAndColors() {
    if (!OpenArrays()) return;
    for (int cull = 1; cull < 3; cull++) {
        Call("grCullMode", cull);
        for (const int mode : {3, 4, 5, 6})
            Clear(0), Call("grDrawVertexArray", mode, 12, g_p),
                Picture(cull == 1 ? "culling negative" : "culling positive");
    }
    Call("grCullMode", 0);
    // The colour in one packed word, and left out.
    static FxU32 packed[24][16];
    GrVertex* q[24];
    for (int i = 0; i < 24; i++)
        memcpy(packed[i], &g_v[i], sizeof(GrVertex)), packed[i][15] = 0x80FF4000u + FxU32(i) * 8,
                                                      q[i] = reinterpret_cast<GrVertex*>(packed[i]);
    Call("grVertexLayout", GR_PARAM_RGB, 12, 0), Call("grVertexLayout", GR_PARAM_A, 28, 0),
        Call("grVertexLayout", GR_PARAM_PARGB, 60, 1);
    Clear(0), Call("grDrawVertexArray", GR_TRIANGLE_STRIP, 12, q), Picture("packed colours");
    Call("grVertexLayout", GR_PARAM_RGB, 12, 1);
    Clear(0), Call("grDrawVertexArray", GR_TRIANGLE_STRIP, 12, q), Picture("packed and separate both on");
    Call("grVertexLayout", GR_PARAM_RGB, 12, 0), Call("grVertexLayout", GR_PARAM_PARGB, 60, 0);
    Clear(0), Call("grDrawVertexArray", GR_TRIANGLE_STRIP, 12, q), Picture("no colours");
}

// Antialiased. (Whole primitives only: of no vertices 3dfx's DLL draws lines until it runs into memory that
// isn't there, and leaves the Voodoo waiting for the rest of one for ever.)
void AntialiasedArrays() {
    if (!OpenArrays()) return;
    Call("grEnable", GR_AA_ORDERED), Call("grAlphaBlendFunction", 1, 5, 0, 0);
    static const struct {
        int mode, counts[3];
    } kDraw[] = {{0, {1, 3, 12}}, {1, {2, 4, 12}}, {2, {2, 4, 12}}, {3, {3, 4, 12}},
                 {4, {3, 4, 12}}, {5, {3, 4, 12}}, {6, {3, 6, 12}}};
    for (const auto& d : kDraw)
        for (const int count : d.counts) Array("antialiased ", d.mode, count);
    Continued();
}

// Clip coordinates: the viewport, the depth range, and what is off the screen.
void ClipSpace() {
    if (!Open()) return;
    Call("grCoordinateSpace", GR_CLIP_COORDS);
    // x, y, z, w and a colour, 0 to 1.
    struct V {
        float x, y, z, w, r, g, b, a, s, t;
    };
    static const int kLayout[][2] = {{GR_PARAM_XY, 0},   {GR_PARAM_Z, 8},  {GR_PARAM_W, 12},
                                     {GR_PARAM_RGB, 16}, {GR_PARAM_A, 28}, {GR_PARAM_ST0, 32}};
    for (const int off : {GR_PARAM_Q, GR_PARAM_Q0, GR_PARAM_ST1, GR_PARAM_Q1}) Call("grVertexLayout", off, 0, 0);
    for (const auto& l : kLayout) Call("grVertexLayout", l[0], l[1], 1);
    Iterated();
    Call("grDepthMask", 1);
    for (const int depth : {GR_DEPTHBUFFER_ZBUFFER, GR_DEPTHBUFFER_WBUFFER}) {
        Call("grDepthBufferMode", depth);
        for (int k = 0; k < 6; k++) {
            Call("grDepthRange", k == 1 ? 0.25f : k == 2 ? 1.0f : 0.0f, k == 1 ? 0.5f : k == 2 ? 0.0f : 1.0f);
            if (k == 3) Call("grViewport", 100, 50, 200, 100);
            if (k == 4) Call("grViewport", 0, 0, 640, 480), Call("grSstOrigin", 1);
            if (k == 5) Call("grSstOrigin", 0);
            Clear(0, 0, 0x5555);
            V v[4];
            for (int i = 0; i < 4; i++) {
                const float w = i & 1 ? 3.0f : 1.0f;
                v[i] = {(i & 1 ? 1.0f : -1.0f) * w,
                        (i & 2 ? -1.0f : 1.0f) * w,
                        (i & 1 ? 0.75f : 0.25f) * w,
                        w,
                        i & 1 ? 1.0f : 0,
                        i & 2 ? 1.0f : 0,
                        0.5f,
                        1,
                        0,
                        0};
                if (k == 5) v[i].x *= 1.5f;
            }
            V* p[4] = {&v[0], &v[1], &v[2], &v[3]};
            Call("grDrawVertexArray", GR_TRIANGLE_STRIP, 4, p);
            const FxU16* px = ReadColor();
            P("depth mode %d, case %d: %08x;", depth, k, Hash(px, kW * kH * 2));
            for (int y = 20; y < 480; y += 110)
                for (int x = 20; x < 640; x += 100) P(" %04x", At(px, x, y));
            px = ReadDepth();
            P("; depth %08x;", Hash(px, kW * kH * 2));
            for (int x = 20; x < 640; x += 100) P(" %04x", At(px, x, 130));
            P("\n");
        }
    }
    // Textured, with 1/w from W.
    Texture(0, 4, 0, GR_TEXFMT_ARGB_4444, false, 0,
            [](int, int x, int y) -> FxU32 { return FxU32(0xF000 | x << 8 | y << 4); });
    Textured();
    for (const float most : {1.0f, 256.0f}) {
        Clear(0);
        V v[4];
        for (int i = 0; i < 4; i++) {
            const float w = i & 1 ? 3.0f : 1.0f;
            v[i] = {(i & 1 ? 1.0f : -1.0f) * w,
                    (i & 2 ? -1.0f : 1.0f) * w,
                    0,
                    w,
                    1,
                    1,
                    1,
                    1,
                    i & 1 ? most : 0,
                    i & 2 ? most : 0};
        }
        V* p[4] = {&v[0], &v[1], &v[2], &v[3]};
        Call("grDrawVertexArray", GR_TRIANGLE_STRIP, 4, p);
        const FxU16* const px = ReadColor();
        P("textured, s and t to %g:", double(most));
        for (int x = 5; x < 640; x += 20) P(" %04x", At(px, x, 200));
        P("\n");
    }
}

// ---------------------------------------------------------------- stipple

void Stipple() {
    if (!Open()) return;
    Constant(0xFFFFFFFF);
    auto map = [](const char* what, FxU32 pattern) {
        const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, 96, 12);
        P("%s %08lx:", what, static_cast<unsigned long>(pattern));
        for (int y = 0; y < 12; y++) {
            FxU32 bits = 0;
            for (int x = 0; x < 32; x++) bits |= At(px, 96 + x, 96 + y) ? 1u << x : 0;
            P(" %lx", static_cast<unsigned long>(bits));
        }
        P("\n");
    };
    static const FxU32 kPatterns[] = {0x00000001, 0x80000000, 0x000000FF, 0x0000FF00, 0x12345678,
                                      0xAAAAAAAA, 0xF0F0F0F0, 0x00000100, 0x01000000};
    for (int mode = 1; mode < 3; mode++) {
        Call("grStippleMode", mode);
        for (const FxU32 pattern : kPatterns) {
            Clear(0), Call("grStipplePattern", pattern), Quad(96, 96, 32, 12, Vtx(0, 0));
            map(mode == 1 ? "pattern" : "rotate", pattern);
        }
        // Which pixels turn it: a second triangle, clipped ones, ones that fail a test, a line, a clear.
        Clear(0), Call("grStipplePattern", 0x0000000F), Tri(Vtx(96, 96), Vtx(103, 96), Vtx(96, 103)),
            Quad(96, 104, 32, 4, Vtx(0, 0)), map("  after a triangle", mode);
        Clear(0), Call("grStipplePattern", 0x0000000F), Call("grClipWindow", 100, 96, 640, 480),
            Quad(96, 96, 32, 12, Vtx(0, 0));
        Call("grClipWindow", 0, 0, 640, 480), map("  clipped by 4", mode);
        Clear(0), Call("grStipplePattern", 0x0000000F), Call("grAlphaTestFunction", GR_CMP_NEVER),
            Quad(96, 96, 5, 1, Vtx(0, 0));
        Call("grAlphaTestFunction", GR_CMP_ALWAYS), Quad(96, 97, 32, 4, Vtx(0, 0)),
            map("  after 5 pixels alpha tested away", mode);
        Call("grStipplePattern", 0x0000000F), Clear(0), Quad(96, 96, 32, 4, Vtx(0, 0)), map("  after a clear", mode);
        Clear(0), Call("grStipplePattern", 0x0000000F);
        GrVertex a = Vtx(96, 96), b = Vtx(103, 96);
        Call("grDrawLine", &a, &b), Quad(96, 98, 32, 4, Vtx(0, 0)), map("  after a line of 7", mode);
        Clear(0), Call("grStipplePattern", 0x0000000F), Swap(0), Clear(0), Quad(96, 96, 32, 4, Vtx(0, 0)),
            map("  after a swap", mode);
        Clear(0), Call("grStipplePattern", 0x0000000F);
        static FxU16 px[8] = {0xF800, 0xF800, 0xF800, 0xF800, 0xF800, 0xF800, 0xF800, 0xF800};
        Call("grLfbWriteRegion", 1, 96, 96, 0, 5, 1, FXTRUE, 16, px), Quad(96, 98, 32, 4, Vtx(0, 0)),
            map("  after 5 pixels through the pipeline", mode);
        Call("grLfbWriteRegion", 1, 96, 96, 0, 5, 1, FXFALSE, 16, px), Clear(0), Quad(96, 98, 32, 4, Vtx(0, 0)),
            map("  after 5 written directly", mode);
    }
}

// ---------------------------------------------------------------- the fog coordinate, the statistics, the contexts

void FogCoordinate() {
    if (!Open()) return;
    FxU8 t[64];
    for (int i = 0; i < 64; i++) t[i] = FxU8(i * 4);
    Call("grFogTable", t);
    Call("grFogColorValue", 0x00FFFFFF);
    Iterated();
    Call("grVertexLayout", GR_PARAM_FOG_EXT, 8, 1);
    for (const int mode : {1, 2, 3, 4}) {
        Call("grFogMode", mode);
        Clear(0);
        int n = 0;
        for (float w = 1.0f; n < 160; w *= 1.075f) {
            GrVertex v = Vtx(0, 0);
            v.oow = 0.01f, v.z = 1 / w;
            Cell(n++, v);
        }
        char what[64];
        snprintf(what, sizeof(what), "fog mode %d with a fog coordinate, 1/w from 1", mode);
        Cells(what, ReadCells(n), 0, n);
    }
}

void Counters() {
    if (!Open()) return;
    auto tell = [](const char* what) {
        Call("grFinish");
        P("%s:", what);
        for (const int g : {0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1E, 0x1F, 0x20, 0x14, 0x08}) {
            FxI32 v = -1;
            Call("grGet", g, 4, &v);
            P(" %x=%ld", g, long(v));
        }
        P("; reset %lx %lx %lx %lx %lx\n", static_cast<unsigned long>(Call("grReset", 0x1D)),
          static_cast<unsigned long>(Call("grReset", 0x21)), static_cast<unsigned long>(Call("grReset", 0x1E)),
          static_cast<unsigned long>(Call("grReset", 0x17)), static_cast<unsigned long>(Call("grReset", 0x99)));
    };
    tell("at first");
    Quad(10, 10, 100, 50, Vtx(0, 0)), tell("a quad of 5000 pixels");
    Call("grAlphaTestFunction", 0), Quad(10, 10, 100, 50, Vtx(0, 0)), Call("grAlphaTestFunction", 7),
        tell("alpha test NEVER");
    Call("grCullMode", 1), Quad(10, 10, 100, 50, Vtx(0, 0)), Call("grCullMode", 0), tell("culled");
    GrVertex a = Vtx(1, 1), b = Vtx(30, 9);
    Call("grDrawPoint", &a), Call("grDrawLine", &a, &b), tell("a point and a line");
    for (int i = 0; i < 6; i++) Swap(1);
    FxI32 h[8];
    memset(h, 0xEE, sizeof(h));
    P("grGet(GR_SWAP_HISTORY) %lu", static_cast<unsigned long>(Call("grGet", 0x22, 32, h)));
    Dwords("", h, 32);
    P("grReset(GR_VERTEX_PARAMETER) %lx\n", static_cast<unsigned long>(Call("grReset", 0x29)));
    static FxU32 layout[64];
    FxI32 n = 0;
    Call("grGet", GR_GLIDE_VERTEXLAYOUT_SIZE, 4, &n);
    if (n > 0 && n <= int(sizeof(layout)))
        Call("grGlideGetVertexLayout", layout), Dwords("the vertex layout after it", layout, n);
}

void Contexts() {
    Call("grGlideInit");
    Call("grSstSelect", 0);
    const FxU32 a = Call("grSstWinOpen", WindowToOpen(), GR_RESOLUTION_640x480, 0, 0, 0, 2, 1);
    P("opened %d; grSelectContext of it %lx\n", a != 0, static_cast<unsigned long>(Call("grSelectContext", a)));
    if (!a) return;
    for (const int s : {1, 2, 3, 4, 5, 6}) Call("grEnable", s), Call("grDisable", s);
    Call("grSetNumPendingBuffers", 1);
    Call("grFlush"), Call("grFinish");
    static FxU8 ramp[256];
    for (int i = 0; i < 256; i++) ramp[i] = FxU8(i);
    Call("grLoadGammaTable", 256, ramp, ramp, ramp), Call("grLoadGammaTable", 32, ramp, ramp, ramp);
    Call("guGammaCorrectionRGB", 1.0f, 1.0f, 1.0f);
    P("closed: %lx\n", static_cast<unsigned long>(Call("grSstWinClose", a)));
    P("gdbg_get_debuglevel(0) %lx, gdbg_get_errors %lx\n", static_cast<unsigned long>(Call("gdbg_get_debuglevel", 0)),
      static_cast<unsigned long>(Call("gdbg_get_errors")));
}

// What games ask before they open the board. (Not every grGet: GR_FOG_TABLE_ENTRIES writes into the board's
// state wherever that would be, and with none open took the whole machine down; others read registers.)
void BeforeOpening() {
    Call("grGlideInit");
    Call("grSstSelect", 0);
    for (int what = 0xA0; what <= 0xA4; what++) {
        const char* const s = reinterpret_cast<const char*>(UINT_PTR(Call("grGetString", what)));
        P("grGetString(%x): %s\n", what, s ? s : "(null)");
    }
    for (const int what : {GR_NUM_BOARDS, GR_NUM_FB, GR_NUM_TMU, GR_MAX_TEXTURE_SIZE, GR_MAX_TEXTURE_ASPECT_RATIO,
                           GR_GLIDE_STATE_SIZE, GR_GLIDE_VERTEXLAYOUT_SIZE, GR_GAMMA_TABLE_ENTRIES, GR_TEXTURE_ALIGN,
                           GR_MEMORY_UMA, GR_MEMORY_FB, GR_MEMORY_TMU}) {
        FxI32 v[4];
        memset(v, 0xEE, sizeof(v));
        const FxU32 got = Call("grGet", what, 4, v);
        P("grGet(%x): %lu, %lx\n", what, static_cast<unsigned long>(got), static_cast<unsigned long>(v[0]));
    }
}

}  // namespace

const Section kThreeSections[] = {{100, "grGet", AllGets, 90, 4},
                                  {101, "grGetString and grGetProcAddress", Strings, 60, 4},
                                  {102, "grQueryResolutions", QueryResolutions, 30, 4},
                                  {103, "vertex arrays", Arrays, 120, 4},
                                  {104, "clip coordinates", ClipSpace, 60, 4},
                                  {105, "stipple", Stipple, 60, 4},
                                  {106, "the fog coordinate", FogCoordinate, 60, 4},
                                  {107, "the counters", Counters, 60, 4},
                                  {108, "contexts", Contexts, 60, 4},
                                  {109, "before opening", BeforeOpening, 30, 4},
                                  {110, "vertex arrays: culling and packed colours", CullingAndColors, 60, 4},
                                  {111, "antialiased vertex arrays", AntialiasedArrays, 60, 4},
                                  {0, nullptr, nullptr, 0, 0}};
