// glideprobe, sections 50 to 79: what the Voodoo makes of a pixel, read back from its frame buffer: the
// combine units, dithering, edges, depth, blending, fog and the tests.
#include "glideprobe.h"

namespace {

GrVertex Coloured(float r, float g, float b, float a) {
    GrVertex v = Vtx(0, 0);
    v.r = r, v.g = g, v.b = b, v.a = a;
    return v;
}
FxU32 Solid4(int, int, int) { return 0x9C5A; }  // (ARGB_4444)

// ---------------------------------------------------------------- 50, 51: colours

// Constant, iterated and textured colours of 0 to 255 in the frame buffer, dithering off, 2x2 and 4x4.
void Dither() {
    if (!Open()) return;
    for (int mode = 0; mode < 3; mode++) {
        Call("grDitherMode", mode);
        Clear(0);
        for (int c = 0; c < 256; c++) Constant(0xFF000000 | FxU32(c) * 0x010101), Cell(c, Vtx(0, 0));
        Iterated();
        for (int c = 0; c < 256; c++) Cell(320 + c, Coloured(float(c), float(c), float(c), 255));
        const FxU16* const px = ReadColor();
        for (int dy = 0; dy < (mode ? 4 : 1); dy++)
            for (int dx = 0; dx < (mode ? 4 : 1); dx++) {
                static FxU16 v[256];
                char what[48];
                for (int c = 0; c < 256; c++) v[c] = CellAt(px, c, dx, dy);
                snprintf(what, sizeof(what), "dither %d constant, pixel %d,%d", mode, dx, dy);
                Words(what, v, 256);
                int differ = 0;
                for (int c = 0; c < 256; c++) differ += v[c] != CellAt(px, 320 + c, dx, dy);
                if (differ) P("  iterated: %d differ\n", differ);
            }
        // Clears.
        for (int c = 0; c < 256; c += 5) {
            Call("grClipWindow", c / 5 * 8, 200, c / 5 * 8 + 8, 208);
            Clear(FxU32(c) * 0x010101);
        }
        Call("grClipWindow", 0, 0, kW, kH);
        const FxU16* const cleared = ReadColor();
        for (int y = 200; y < 204; y++) {
            FxU16 v[52 * 4];
            for (int i = 0; i < 52 * 4; i++) v[i] = At(cleared, i / 4 * 8 + i % 4, y);
            char what[48];
            snprintf(what, sizeof(what), "dither %d cleared, row %d", mode, y - 200);
            Words(what, v, mode ? 52 * 4 : 0);
        }
    }
    // Two places in the pattern: a quad at an odd origin.
    Call("grDitherMode", GR_DITHER_4x4);
    Clear(0);
    Constant(0xFF636363);
    Quad(401, 301, 8, 8, Vtx(0, 0));
    const FxU16* const px = ReadColor();
    for (int y = 300; y < 310; y++) Words("4x4 of 636363 from 401,301", px + y * kW + 400, 10);
}

// Iterated colours: gradients, fractions, and past 0 and 255.
void Gradients() {
    if (!Open()) return;
    Iterated();
    Clear(0);
    int y = 0;
    static const float kEnds[][2] = {{0, 255},         {255, 0},      {0, 100},           {10.5f, 20.25f},
                                     {-100, 355},      {200, 700},    {-300, -10},        {256, 256},
                                     {255.9f, 255.9f}, {0, 1024},     {511, 513},         {-0.5f, 0.5f},
                                     {4095, 4097},     {-5000, 5000}, {127.99f, 128.01f}, {1e9f, 1e9f}};
    for (const auto& e : kEnds) {
        GrVertex v[4];
        for (int i = 0; i < 4; i++) v[i] = Coloured(e[i & 1], e[i & 1], e[i & 1], 255);
        Quad4(0, float(y), 256, 4, v);
        y += 6;
    }
    const FxU16* px = ReadColor();
    y = 0;
    for (const auto& e : kEnds) {
        char what[64];
        snprintf(what, sizeof(what), "from %g to %g over 256 pixels", double(e[0]), double(e[1]));
        Words(what, px + (y + 1) * kW, 257);
        y += 6;
    }
    // Slanted triangles at fractional places.
    Clear(0);
    Seed(11);
    for (int i = 0; i < 8; i++) {
        GrVertex v[3];
        for (auto& c : v) {
            c = Coloured(float(Random(2560)) / 10, float(Random(2560)) / 10, float(Random(2560)) / 10, 255);
            c.x = float(i * 80) + float(Random(1280)) / 16, c.y = float(Random(1280)) / 16;
        }
        Tri(v[0], v[1], v[2]);
    }
    px = ReadColor();
    for (int row = 5; row < 80; row += 15) Words("eight shaded triangles, a row", px + row * kW, 640);
}

// ---------------------------------------------------------------- 52 to 55: the combine units

constexpr int kFactors[] = {0, 1, 2, 3, 4, 5, 8, 9, 0xA, 0xB, 0xC, 0xD};
constexpr int kFunctions[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x10};

void ColorUnit() {
    if (!Open()) return;
    // Four sets of inputs: iterated, constant (ARGB), texel (4444).
    static const struct {
        float r, g, b, a;
        FxU32 constant;
    } kInputs[] = {{200, 100, 50, 160, 0x60A05014}, {255, 0, 128, 255, 0xFFFFFFFF}, {31, 224, 16, 0, 0x01204080}};
    Texture(0, 3, 0, GR_TEXFMT_ARGB_4444, false, 0, Solid4);
    for (const auto& in : kInputs) {
        Clear(0);
        int n = 0;
        Call("grConstantColorValue", in.constant);
        for (int invert = 0; invert < 2; invert++)
            for (const int fn : kFunctions)
                for (const int factor : kFactors)
                    for (int local = 0; local < 2; local++)
                        for (int other = 0; other < 3; other++) {
                            ColorCombine(fn, factor, local, other, invert);
                            AlphaCombine(1, 0, local, other, 0);
                            Cell(n++, Coloured(in.r, in.g, in.b, in.a));
                        }
        const FxU16* const px = ReadColor();
        P("inputs %g %g %g %g, constant %08lx, texel 9C5A (inverted, function, factor, local, other):\n", double(in.r),
          double(in.g), double(in.b), double(in.a), static_cast<unsigned long>(in.constant));
        n = 0;
        for (int invert = 0; invert < 2; invert++)
            for (const int fn : kFunctions) {
                char what[32];
                snprintf(what, sizeof(what), " %d %x", invert, fn);
                Cells(what, px, n, 72);
                n += 72;
            }
    }
}

void AlphaUnit() {
    if (!Open()) return;
    Texture(0, 3, 0, GR_TEXFMT_ARGB_4444, false, 0, Solid4);
    // (The alpha seen: white times it.)
    Call("grAlphaBlendFunction", GR_BLEND_SRC_ALPHA, GR_BLEND_ZERO, GR_BLEND_ZERO, GR_BLEND_ZERO);
    for (const float a : {160.0f, 37.0f}) {
        Clear(0);
        int n = 0;
        for (int invert = 0; invert < 2; invert++)
            for (const int fn : kFunctions)
                for (const int factor : kFactors)
                    for (int local = 0; local < 3; local++)
                        for (int other = 0; other < 3; other++) {
                            Call("grConstantColorValue", 0x60FFFFFF);
                            ColorCombine(0, 0, 0, 0, 1);  // (zero, inverted: white)
                            AlphaCombine(fn, factor, local, other, invert);
                            GrVertex v = Coloured(255, 255, 255, a);
                            v.ooz = 0x4000;
                            Cell(n++, v);
                        }
        const FxU16* const px = ReadColor();
        P("iterated %g, constant 60, texel 9 (inverted, function; factor, local, other):\n", double(a));
        n = 0;
        for (int invert = 0; invert < 2; invert++)
            for (const int fn : kFunctions) {
                char what[32];
                snprintf(what, sizeof(what), " %d %x", invert, fn);
                Cells(what, px, n, 108);
                n += 108;
            }
    }
    // grAlphaControlsITRGBLighting: iterated colours where the texture's alpha has its high bit, constant elsewhere.
    Call("grAlphaBlendFunction", GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ZERO, GR_BLEND_ZERO);
    Clear(0);
    for (int on = 0; on < 2; on++)
        for (int texel = 0; texel < 2; texel++) {
            Texture(
                0, 3, 0, GR_TEXFMT_ARGB_4444, false, 0, texel ? Solid4 : [](int, int, int) -> FxU32 { return 0x6C5A; });
            Iterated();
            Call("grConstantColorValue", 0xFF0000FF);
            AlphaCombine(3, 8, 0, 1, 0);
            Call("grAlphaControlsITRGBLighting", on);
            Cell(on * 2 + texel, Coloured(255, 0, 0, 255));
        }
    Cells("alpha controls lighting: off, on; texel's alpha 6, 9", ReadCells(4), 0, 4);
}

FxU32 Texel1(int, int, int) { return 0x4E93; }
void TextureUnit() {
    if (!Open()) return;
    Textured();
    // TMU 1's texel is TMU 0's other.
    Texture(0, 3, 0, GR_TEXFMT_ARGB_4444, false, 0, Solid4);
    Texture(1, 3, 0, GR_TEXFMT_ARGB_4444, false, 0, Texel1);
    Call("grTexDetailControl", 0, 24, 0, 1.0f);
    for (int part = 0; part < 2; part++) {  // colour, alpha
        if (part) {
            ColorCombine(0, 0, 0, 0, 1);
            Call("grAlphaBlendFunction", GR_BLEND_SRC_ALPHA, GR_BLEND_ZERO, GR_BLEND_ZERO, GR_BLEND_ZERO);
        }
        for (int tmu = 0; tmu < 2; tmu++) {
            Clear(0);
            int n = 0;
            TexCombine(1, 1, 0, 1, 0, 0, 0);
            if (tmu) TexCombine(0, 3, 8, 3, 8, 0, 0);  // (TMU 1's result passed on)
            for (int invert = 0; invert < 2; invert++)
                for (const int fn : kFunctions)
                    for (const int factor : kFactors) {
                        if (part) TexCombine(tmu, 1, 0, fn, factor, 0, invert);
                        else TexCombine(tmu, fn, factor, 1, 0, invert, 0);
                        Cell(n++, Vtx(0, 0));
                    }
            const FxU16* const px = ReadColor();
            n = 0;
            for (int invert = 0; invert < 2; invert++)
                for (const int fn : kFunctions) {
                    char what[48];
                    snprintf(what, sizeof(what), "TMU %d %s, inverted %d, function %x", tmu, part ? "alpha" : "colour",
                             invert, fn);
                    Cells(what, px, n, 12);
                    n += 12;
                }
        }
        TexCombine(0, 1, 0, 1, 0, 0, 0);
    }
}

// The products' rounding: every texel of 5 bits times every tenth iterated colour.
void Products() {
    if (!Open()) return;
    static FxU32 (*const kGrey)(int, int, int) = [](int, int x, int y) -> FxU32 { return FxU32(y * 16 + x); };
    Texture(0, 4, 0, GR_TEXFMT_INTENSITY_8, false, 0, kGrey);
    ColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_LOCAL, GR_COMBINE_LOCAL_ITERATED,
                 GR_COMBINE_OTHER_TEXTURE, 0);
    Clear(0);
    int n = 0;
    for (int c = 0; c <= 255; c += 15)
        for (int t = 0; t < 256; t += 3) {
            GrVertex v = Coloured(float(c), float(c), float(c), 255);
            v.tmuvtx[0].sow = float(t % 16) * 16 + 8, v.tmuvtx[0].tow = float(t / 16) * 16 + 8;
            Cell(n++, v);
        }
    const FxU16* const px = ReadColor();
    n = 0;
    for (int c = 0; c <= 255; c += 15) {
        char what[48];
        snprintf(what, sizeof(what), "iterated %d times texels 0, 3, 6...", c);
        Cells(what, px, n, 86);
        n += 86;
    }
}

// ---------------------------------------------------------------- 56 to 58: which pixels

void Map(const char* what, int x0, int y0, int w, int h) {
    const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, y0, h);
    P("%s:", what);
    for (int y = y0; y < y0 + h; y++) {
        FxU32 bits = 0;
        for (int x = 0; x < w; x++) bits |= At(px, x0 + x, y) ? 1u << x : 0;
        P(" %lx", static_cast<unsigned long>(bits));
    }
    P("\n");
}

void Edges() {
    if (!Open()) return;
    Constant(0xFFFFFFFF);
    // Triangles with corners at sixteenths of a pixel, 32x32, as rows of bits (the left pixel the lowest).
    Seed(5);
    for (int i = 0; i < 60; i++) {
        Clear(0);
        GrVertex v[3];
        const int step = i < 20 ? 16 : i < 40 ? 8 : 1;  // whole pixels, halves, sixteenths
        for (auto& c : v)
            c = Vtx(100 + float(Random(512 / step) * step) / 16, 100 + float(Random(512 / step) * step) / 16);
        Tri(v[0], v[1], v[2]);
        char what[128];
        snprintf(what, sizeof(what), "%g,%g %g,%g %g,%g", double(v[0].x - 100), double(v[0].y - 100),
                 double(v[1].x - 100), double(v[1].y - 100), double(v[2].x - 100), double(v[2].y - 100));
        Map(what, 100, 100, 32, 32);
    }
    // Thirty-seconds and less: where a corner is snapped to.
    for (int i = 0; i <= 32; i++) {
        Clear(0);
        const float f = float(i) / 32;
        Quad(100 + f, 100 + f, 4, 4, Vtx(0, 0));
        char what[48];
        snprintf(what, sizeof(what), "a 4x4 quad moved by %d/32", i);
        Map(what, 98, 98, 10, 10);
    }
    // Both windings, and a shared edge.
    for (int k = 0; k < 2; k++) {
        Clear(0);
        Call("grCullMode", k ? GR_CULL_POSITIVE : GR_CULL_NEGATIVE);
        Tri(Vtx(100, 100), Vtx(110, 100), Vtx(100, 110));
        Tri(Vtx(120, 100), Vtx(120, 110), Vtx(130, 100));
        Map(k ? "culling positive: clockwise, counterclockwise" : "culling negative", 100, 100, 32, 4);
    }
    // Off the screen, and far off it.
    Call("grCullMode", 0);
    static const float kFar[] = {-10, -1000, -2047, -4095, -10000, 700, 1023, 2048, 4096, 30000};
    for (const float f : kFar) {
        Clear(0);
        Tri(Vtx(f, 10), Vtx(320, 10), Vtx(320, 400));
        const FxU16* const px = ReadColor();
        P("a corner at x %g: %08x\n", double(f), Hash(px, kW * kH * 2));
    }
}

void LinesAndPoints() {
    if (!Open()) return;
    Constant(0xFFFFFFFF);
    Seed(9);
    for (int i = 0; i < 40; i++) {
        Clear(0);
        const int step = i < 20 ? 16 : 1;
        GrVertex a = Vtx(100 + float(Random(480 / step) * step) / 16, 100 + float(Random(480 / step) * step) / 16);
        GrVertex b = Vtx(100 + float(Random(480 / step) * step) / 16, 100 + float(Random(480 / step) * step) / 16);
        Call("grDrawLine", &a, &b);
        char what[96];
        snprintf(what, sizeof(what), "line %g,%g %g,%g", double(a.x - 100), double(a.y - 100), double(b.x - 100),
                 double(b.y - 100));
        Map(what, 100, 100, 32, 32);
    }
    for (int i = 0; i <= 16; i++) {
        Clear(0);
        GrVertex a = Vtx(102 + float(i) / 16, 102 + float(i) / 16);
        Call("grDrawPoint", &a);
        char what[48];
        snprintf(what, sizeof(what), "point at 2 %d/16", i);
        Map(what, 100, 100, 8, 8);
    }
    // Polygons (Glide 2), clockwise and counterclockwise.
    if (!Three()) {
        static GrVertex v[6];
        static const float kPlaces[6][2] = {{5, 0}, {20, 2}, {28, 15}, {18, 29}, {4, 27}, {0, 12}};
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < 6; i++) v[i] = Vtx(100 + kPlaces[k ? 5 - i : i][0], 100 + kPlaces[k ? 5 - i : i][1]);
            static const int kOrder[] = {0, 1, 2, 3, 4, 5};
            Clear(0), Call("grDrawPolygonVertexList", 6, v), Map("grDrawPolygonVertexList", 100, 100, 32, 32);
            Clear(0), Call("grDrawPolygon", 6, kOrder, v), Map("grDrawPolygon", 100, 100, 32, 32);
            Clear(0), Call("grDrawPlanarPolygonVertexList", 6, v),
                Map("grDrawPlanarPolygonVertexList", 100, 100, 32, 32);
            Clear(0), Call("grDrawPlanarPolygon", 6, kOrder, v), Map("grDrawPlanarPolygon", 100, 100, 32, 32);
        }
        Call("grClipWindow", 105, 105, 120, 120);
        Clear(0), Call("guDrawPolygonVertexListWithClip", 6, v),
            Map("guDrawPolygonVertexListWithClip", 100, 100, 32, 32);
        Clear(0), Call("guDrawTriangleWithClip", &v[0], &v[2], &v[4]), Map("guDrawTriangleWithClip", 100, 100, 32, 32);
    }
}

void Antialiased() {
    if (!Open()) return;
    Iterated();
    Call("grAlphaBlendFunction", GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ZERO, GR_BLEND_ZERO);
    auto rows = [](const char* what) {
        const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, 98, 26);
        P("%s\n", what);
        for (int y = 98; y < 124; y += 3) Words("  ", px + y * kW + 98, 28);
    };
    const GrVertex w = Coloured(255, 255, 255, 255);
    GrVertex a = w, b = w, c = w;
    a.x = 100.25f, a.y = 100.5f, b.x = 121.75f, b.y = 104, c.x = 107, c.y = 121.25f;
    for (int e = 0; e < 8; e++) {
        Clear(0);
        Call("grAADrawTriangle", &a, &b, &c, e & 1, e >> 1 & 1, e >> 2);
        char what[48];
        snprintf(what, sizeof(what), "grAADrawTriangle, edges %d%d%d", e & 1, e >> 1 & 1, e >> 2);
        rows(what);
    }
    if (Three()) return;
    Clear(0), Call("grAADrawLine", &a, &c), rows("grAADrawLine");
    Clear(0), Call("grAADrawPoint", &a), rows("grAADrawPoint");
    GrVertex v[3] = {a, b, c};
    static const int kOrder[] = {0, 1, 2};
    Clear(0), Call("grAADrawPolygonVertexList", 3, v), rows("grAADrawPolygonVertexList");
    Clear(0), Call("grAADrawPolygon", 3, kOrder, v), rows("grAADrawPolygon");
}

// ---------------------------------------------------------------- 60 to 62: depth

void DepthValues() {
    if (!Open()) return;
    Call("grDepthMask", FXTRUE);
    // Z: 1/z as the vertices give it, 0 to 65535, fractions, and out of range.
    static const float kZ[] = {0,      0.25f,   0.5f,     0.99f,     1,        1.5f,     2,
                               100.4f, 255.9f,  32767.5f, 32768,     65534.5f, 65535,    65535.5f,
                               65536,  70000,   1e6f,     -0.5f,     -1.0f,    -1000.0f, 131071,
                               1e9f,   4095.9f, 4096,     40000.75f, 10.0f,    10.0625f, 10.03f};
    Call("grDepthBufferMode", GR_DEPTHBUFFER_ZBUFFER);
    for (int bias = -200; bias <= 200; bias += 100) {
        Call("grDepthBiasLevel", bias);
        Clear(0, 0, 0x1234);
        int n = 0;
        for (const float z : kZ) {
            GrVertex v = Vtx(0, 0);
            v.ooz = z;
            Cell(n++, v);
        }
        char what[48];
        snprintf(what, sizeof(what), "Z, bias %d", bias);
        Cells(what, ReadDepthCells(n), 0, n);
    }
    // W: 1/w from 1 down.
    Call("grDepthBufferMode", GR_DEPTHBUFFER_WBUFFER);
    for (int bias = -200; bias <= 200; bias += 100) {
        Call("grDepthBiasLevel", bias);
        Clear(0, 0, 0x1234);
        int n = 0;
        float w = 0.4f;
        for (; n < 80; w *= 1.17f) {
            GrVertex v = Vtx(0, 0);
            v.oow = 1 / w;
            Cell(n++, v);
        }
        for (const float oow : {0.0f, -0.1f, 1e-9f, 2.0f, 100.0f}) {
            GrVertex v = Vtx(0, 0);
            v.oow = oow;
            Cell(n++, v);
        }
        char what[96];
        snprintf(what, sizeof(what), "W from 0.4, each 1.17 times the last, then 1/w 0, -.1, 1e-9, 2, 100; bias %d",
                 bias);
        Cells(what, ReadDepthCells(n), 0, n);
    }
    Call("grDepthBiasLevel", 0);
    // Slopes.
    for (int mode = 1; mode <= 2; mode++) {
        Call("grDepthBufferMode", mode);
        Clear(0, 0, 0x1234);
        GrVertex v[4];
        for (int i = 0; i < 4; i++)
            v[i] = Vtx(0, 0), v[i].ooz = i & 1 ? 60000.0f : 100.0f, v[i].oow = i & 1 ? 0.0001f : 1.0f;
        Quad4(0, 0, 200, 4, v);
        Words(mode == 1 ? "Z 100 to 60000 over 200 pixels" : "1/w 1 to .0001", ReadDepth() + kW, 201);
    }
    // Clears of the depth, and the mask.
    Call("grDepthBufferMode", 1);
    Clear(0, 0, 0xABCD), P("cleared to ABCD: %04x\n", ReadDepth()[0]);
    Call("grDepthMask", FXFALSE), Clear(0, 0, 0x1111), P("cleared to 1111 with the mask off: %04x\n", ReadDepth()[0]);
    Call("grDepthMask", FXTRUE), Call("grDepthBufferMode", 0), Clear(0, 0, 0x2222),
        P("with the depth buffer off: %04x\n", ReadDepth()[0]);
    Cell(0, Vtx(0, 0)), P("a pixel drawn with the depth buffer off and the mask on: %04x\n", ReadDepth()[0]);
    Call("grColorMask", 0, 0), Clear(0xFFFFFF, 0, 0x3333),
        P("cleared with the colour mask off: %04x, depth %04x\n", ReadColor()[kW * 4], ReadDepth()[kW * 4]);
}

void DepthTests() {
    if (!Open()) return;
    Constant(0xFFFFFFFF);
    for (int mode = 1; mode <= 4; mode++) {
        Clear(0, 0, 0x8000);
        int n = 0;
        for (int f = 0; f < 8; f++)
            for (int bias = -1; bias <= 1; bias++)
                for (const int d : {0x7FFF, 0x8000, 0x8001, 0, 0xFFFF}) {
                    Call("grDepthBufferMode", mode), Call("grDepthBufferFunction", f), Call("grDepthMask", FXTRUE);
                    Call("grDepthBiasLevel", mode > 2 ? 0x8000 + bias : bias);
                    GrVertex v = Vtx(0, 0);
                    v.ooz = float(d);
                    v.oow = 1.0f / 256.0f;  // (W 8000)
                    Cell(n++, v);
                }
        char what[80];
        snprintf(what, sizeof(what), "mode %d, over 8000 (function; bias -1, 0, 1; Z 7FFF, 8000, 8001, 0, FFFF)", mode);
        Cells(what, ReadCells(n), 0, n);
        Cells("  depth after", ReadDepthCells(n), 0, n);
    }
}

// ---------------------------------------------------------------- 63 to 66: alpha test, blending, keys, masks

void AlphaTests() {
    if (!Open()) return;
    Iterated();
    for (int f = 0; f < 9; f++) {
        Clear(0);
        int n = 0;
        for (const int ref : {0, 1, 127, 128, 254, 255})
            for (const float a : {0.0f, 0.9f, 1.0f, 126.9f, 127.0f, 127.5f, 128.0f, 128.4f, 254.0f, 254.9f, 255.0f,
                                  255.9f, 256.0f, -1.0f, 300.0f}) {
                Call("grAlphaTestFunction", f), Call("grAlphaTestReferenceValue", ref);
                Cell(n++, Coloured(255, 255, 255, a));
            }
        char what[96];
        snprintf(what, sizeof(what),
                 "function %d (references 0 1 127 128 254 255; alphas 0 .9 1 126.9 127 127.5 128 128.4 254...)", f);
        Cells(what, ReadCells(n), 0, n);
    }
}

void Blending() {
    for (int alphaBuffer = 0; alphaBuffer < 2; alphaBuffer++) {
        if (!Open(GR_RESOLUTION_640x480, 2, 1)) return;
        Iterated();
        if (alphaBuffer) Call("grColorMask", FXTRUE, FXTRUE);
        Call("grDitherMode", 0);
        static const float kSource[][4] = {
            {200, 100, 50, 160}, {255, 255, 255, 128}, {16, 240, 77, 0}, {90, 90, 90, 255}};
        for (const auto& s : kSource) {
            for (const FxU32 d : {0x00406080, 0x00FF8010}) {
                Call("grAlphaBlendFunction", 4, 0, 4, 0);
                Clear(d, 0x70);
                int n = 0;
                for (int sf = 0; sf < 16; sf++)
                    for (int df = 0; df < 16; df++) {
                        Call("grAlphaBlendFunction", sf, df, 4, 0);
                        Cell(n++, Coloured(s[0], s[1], s[2], s[3]));
                    }
                const FxU16* const px = ReadColor();
                P("alpha buffer %d, %g %g %g %g over %06lx (a source factor a line):\n", alphaBuffer, double(s[0]),
                  double(s[1]), double(s[2]), double(s[3]), static_cast<unsigned long>(d));
                for (int sf = 0; sf < 16; sf++) {
                    char what[16];
                    snprintf(what, sizeof(what), " %x", sf);
                    Cells(what, px, sf * 16, 16);
                }
                if (alphaBuffer) Cells(" the alpha buffer", ReadDepthCells(16), 0, 16);
            }
        }
        if (alphaBuffer) {
            // The destination's alpha, written with each factor.
            Clear(0, 0x70);
            int n = 0;
            for (int sf = 0; sf < 16; sf++)
                for (int df = 0; df < 16; df++) {
                    Call("grAlphaBlendFunction", 4, 0, sf, df);
                    Cell(n++, Coloured(255, 255, 255, 160));
                }
            for (int sf = 0; sf < 16; sf++) {
                char what[48];
                snprintf(what, sizeof(what), "alpha A0 over 70, source factor %x", sf);
                Cells(what, ReadDepth(), sf * 16, 16);
            }
            // What drawing with the alpha mask leaves, of each alpha.
            Call("grAlphaBlendFunction", 4, 0, 4, 0);
            for (int a = 0; a < 256; a += 5) Cell(a / 5, Coloured(0, 0, 0, float(a) + 0.5f));
            Cells("alphas 0.5, 5.5, ... in the alpha buffer", ReadDepthCells(52), 0, 52);
        }
        Close();
    }
}

// The blend's arithmetic: every eighth source and destination with SRC_ALPHA, ONE_MINUS_SRC_ALPHA, dithered or not.
void BlendRounding() {
    if (!Open()) return;
    for (int dither = 0; dither < 3; dither += 2) {
        Iterated();
        Call("grDitherMode", dither);
        for (const float a : {64.0f, 128.0f, 200.0f, 255.0f}) {
            Call("grAlphaBlendFunction", 4, 0, 4, 0);
            Clear(0);
            for (int n = 0; n < 32 * 32; n++)
                Cell(n, Coloured(float(n / 32 * 8), float(n / 32 * 8), float(n / 32 * 8), 255));
            Call("grAlphaBlendFunction", 1, 5, 4, 0);
            for (int n = 0; n < 32 * 32; n++)
                Cell(n, Coloured(float(n % 32 * 8), float(n % 32 * 8), float(n % 32 * 8), a));
            const FxU16* const px = ReadColor();
            P("dither %d, alpha %g: %08x\n", dither, double(a), Hash(px, kW * 28 * 2));
            for (int d = 0; d < 32; d += 5) {
                char what[48];
                snprintf(what, sizeof(what), "  over %d, sources 0, 8, 16...", d * 8);
                Cells(what, px, d * 32, 32);
            }
        }
    }
}

void Keys() {
    if (!Open()) return;
    // The key against the colour before the combine unit, in 8 bits.
    static FxU32 (*const kGrey)(int, int, int) = [](int, int x, int y) -> FxU32 { return FxU32(y * 16 + x); };
    Texture(0, 4, 0, GR_TEXFMT_INTENSITY_8, false, 0, kGrey);
    Call("grChromakeyMode", 1);
    for (const FxU32 key : {0x00808080u, 0x00000000u, 0x00FFFFFFu, 0x00818181u, 0x00848484u}) {
        Clear(0x00FF00);
        Call("grChromakeyValue", key);
        int n = 0;
        for (int t = 0; t < 256; t++) {
            Textured();
            GrVertex v = Vtx(0, 0);
            v.tmuvtx[0].sow = float(t % 16) * 16 + 8, v.tmuvtx[0].tow = float(t / 16) * 16 + 8;
            Cell(n++, v);
        }
        const FxU16* px = ReadColor();
        P("key %06lx, texels keyed:", static_cast<unsigned long>(key));
        for (int t = 0; t < 256; t++)
            if (CellAt(px, t) == 0x07E0) P(" %x", t);
        Clear(0x00FF00), n = 0;
        Iterated();
        for (int t = 0; t < 256; t++) Cell(n++, Coloured(float(t), float(t), float(t), 255));
        px = ReadColor();
        P("; iterated:");
        for (int t = 0; t < 256; t++)
            if (CellAt(px, t) == 0x07E0) P(" %x", t);
        P("\n");
    }
    // Which input it is held against, with each other and local.
    Call("grChromakeyValue", 0x00FF0000);
    Texture(0, 3, 0, GR_TEXFMT_RGB_565, false, 0, [](int, int, int) -> FxU32 { return 0xF800; });
    Clear(0x00FF00);
    int n = 0;
    for (int fn = 0; fn < 4; fn++)
        for (int local = 0; local < 2; local++)
            for (int other = 0; other < 3; other++)
                for (int red = 0; red < 2; red++) {  // the key's colour iterated, or constant
                    ColorCombine(fn, 8, local, other, 0);
                    Call("grConstantColorValue", red ? 0xFFFF0000 : 0xFF0000FF);
                    Cell(n++, Coloured(red ? 0.0f : 255.0f, 0, red ? 255.0f : 0, 255));
                }
    Cells("the key FF0000 (function, local, other; iterated, constant red)", ReadCells(n), 0, n);
}

void Masks() {
    // grColorMask, grRenderBuffer, clears with an alpha, colours in each format.
    for (int format = 0; format < 4; format++) {
        if (!Open(GR_RESOLUTION_640x480, 2, 1, format)) return;
        Clear(0x11223344);
        const unsigned cleared = ReadColor()[0];
        Constant(0x88446622);
        Cell(0, Vtx(0, 0));
        const unsigned constant = ReadColor()[0];
        Call("grChromakeyMode", 1);
        Call("grChromakeyValue", 0x88446622);
        Clear(0);
        ColorCombine(3, 8, 1, 2, 0);
        Cell(0, Vtx(0, 0));
        const unsigned keyed = ReadColor()[0];
        Call("grChromakeyMode", 0);
        P("colour format %d: cleared to 11223344 %04x, constant 88446622 %04x, keyed by itself %04x\n", format, cleared,
          constant, keyed);
        Close();
    }
    if (!Open()) return;
    for (int m = 0; m < 4; m++) {
        Call("grColorMask", 1, 0), Clear(0, 0, 0);
        Call("grColorMask", m & 1, m >> 1);
        Call("grAlphaTestFunction", GR_CMP_ALWAYS);
        Constant(0x60FFFFFF), Cell(0, Vtx(0, 0));
        P("colour mask %d %d: drawn %04x %04x", m & 1, m >> 1, ReadColor()[0], ReadDepth()[0]);
        Clear(0x808080, 0x50, 0x1234);
        P(", cleared %04x %04x\n", ReadColor()[0], ReadDepth()[0]);
    }
}

// ---------------------------------------------------------------- 67 to 69: fog

void Fog() {
    if (!Open()) return;
    FxU8 t[64];
    for (int i = 0; i < 64; i++) t[i] = FxU8(i * 4);
    const int iterated = Three() ? G3_FOG_WITH_ITERATED_ALPHA_EXT : GR_FOG_WITH_ITERATED_ALPHA;
    Call("grFogTable", t);
    Call("grFogColorValue", 0x00FF8020);
    Iterated();
    for (const int mode :
         {iterated, 2, 3, 2 | 0x100, 2 | 0x200, 2 | 0x300, iterated | 0x100, iterated | 0x200, 3 | 0x200}) {
        Call("grFogMode", mode);
        Clear(0);
        int n = 0;
        // W from 1 to 65535 and beyond.
        for (float w = 0.7f; n < 200; w *= 1.06f) {
            GrVertex v = Coloured(60, 120, 180, float(n));
            v.oow = 1 / w, v.ooz = float(n) * 300;
            Cell(n++, v);
        }
        char what[96];
        snprintf(what, sizeof(what), "mode %x, w from .7, each 1.06 times the last, alpha and Z rising", mode);
        Cells(what, ReadCells(n), 0, n);
    }
    // One entry at a time: what it covers, and how it runs into the next.
    Call("grFogMode", GR_FOG_WITH_TABLE);
    Call("grFogColorValue", 0x00FFFFFF);
    for (const int entry : {0, 1, 5, 20, 31, 40, 62, 63}) {
        memset(t, 0, sizeof(t));
        t[entry] = 200;
        Call("grFogTable", t);
        Clear(0);
        int n = 0;
        for (float w = 1.0f; n < 400; w *= 1.0282f) {
            GrVertex v = Coloured(0, 0, 0, 255);
            v.oow = 1 / w;
            Cell(n++, v);
        }
        char what[64];
        snprintf(what, sizeof(what), "entry %d alone at 200, w from 1, each 1.0282 times", entry);
        Cells(what, ReadCells(n), 0, n);
    }
    // Slopes over a hundred steps up and down.
    static const FxU8 kSteps[] = {0, 63, 64, 100, 164, 255, 128, 64, 0};
    for (int i = 0; i < 64; i++) t[i] = kSteps[i / 7 % 9];
    Call("grFogTable", t);
    Clear(0);
    int n = 0;
    for (float w = 1.0f; n < 400; w *= 1.0282f) {
        GrVertex v = Coloured(0, 0, 0, 255);
        v.oow = 1 / w;
        Cell(n++, v);
    }
    Cells("a table with steps", ReadCells(n), 0, n);
    // Fog of a slope across one triangle, each pixel's own w.
    for (int i = 0; i < 64; i++) t[i] = FxU8(i * 4);
    Call("grFogTable", t);
    Clear(0);
    GrVertex v[4];
    for (int i = 0; i < 4; i++) v[i] = Coloured(0, 0, 0, 255), v[i].oow = i & 1 ? 0.001f : 1.0f;
    Quad4(0, 0, 400, 4, v);
    Words("1/w 1 to .001 over 400 pixels", ReadColor() + kW, 401);
}

}  // namespace

const Section kChipSections[] = {{50, "colours and dithering", Dither, 60, 6},
                                 {51, "iterated colours", Gradients, 60, 6},
                                 {52, "the colour combine unit", ColorUnit, 120, 6},
                                 {53, "the alpha combine unit", AlphaUnit, 120, 6},
                                 {54, "the texture combine units", TextureUnit, 120, 6},
                                 {55, "products", Products, 60, 2},
                                 {56, "which pixels a triangle covers", Edges, 120, 6},
                                 {57, "lines, points and polygons", LinesAndPoints, 120, 6},
                                 {58, "antialiased drawing", Antialiased, 60, 6},
                                 {60, "depth values", DepthValues, 60, 6},
                                 {61, "depth tests", DepthTests, 60, 6},
                                 {63, "the alpha test", AlphaTests, 60, 6},
                                 {64, "blending", Blending, 120, 6},
                                 {65, "the blend's rounding", BlendRounding, 60, 2},
                                 {66, "chroma keys", Keys, 60, 6},
                                 {67, "masks and colour formats", Masks, 60, 6},
                                 {68, "fog", Fog, 60, 6},
                                 {0, nullptr, nullptr, 0, 0}};
