// glideprobe, sections 80 to 99: what the texture units make of a texture.
#include "glideprobe.h"

namespace {

GrVertex Tex(float s, float t, float oow = 1.0f, int tmu = 0) {
    GrVertex v = Vtx(0, 0);
    v.oow = v.tmuvtx[0].oow = v.tmuvtx[1].oow = oow;
    v.tmuvtx[tmu].sow = s * oow, v.tmuvtx[tmu].tow = t * oow;
    return v;
}
FxU32 Index(int, int x, int y) { return FxU32(y * 16 + x); }

// ---------------------------------------------------------------- 80, 81: the formats

FxU32 g_palette[256];
void SetTables() {
    // A palette of colours far apart; the NCC tables with every part used.
    for (int i = 0; i < 256; i++)
        g_palette[i] = FxU32(255 - i) << 24 | FxU32(i) << 16 | FxU32(i * 3 & 0xFF) << 8 | FxU32(255 - i);
    static GuNccTable ncc[2];
    for (int k = 0; k < 2; k++) {
        FxU32* const p = ncc[k].packed_data;
        for (int i = 0; i < 4; i++)
            p[i] = FxU32(i * 64 + 48) << 24 | FxU32(i * 64 + 32) << 16 | FxU32(i * 64 + 16) << 8 | FxU32(i * 64);
        static const int kSteps[4][3] = {{-100, 20, 60}, {-30, -10, 5}, {40, 100, -120}, {90, -200, 255}};
        for (int i = 0; i < 8; i++) {
            const int* const s = kSteps[k ? 3 - i % 4 : i % 4];
            const int half = i < 4 ? 1 : 2;
            p[4 + i] = FxU32(s[0] / half & 0x1FF) << 18 | FxU32(s[1] / half & 0x1FF) << 9 | FxU32(s[2] / half & 0x1FF);
        }
        for (int i = 0; i < 16; i++) ncc[k].yRGB[i] = FxU8(i * 16);
        for (int i = 0; i < 4; i++)
            for (int c = 0; c < 3; c++)
                ncc[k].iRGB[i][c] = FxI16(kSteps[k ? 3 - i : i][c]),
                ncc[k].qRGB[i][c] = FxI16(kSteps[k ? 3 - i : i][c] / 2);
        if (Three()) Call("grTexDownloadTable", k, &ncc[k]);
        else Call("grTexDownloadTable", 0, k, &ncc[k]);
    }
    Palette(0, g_palette);
}

void Texels(const char* name, int format, bool alpha) {
    Clear(0);
    Textured();
    Call("grAlphaBlendFunction", alpha ? 1 : 4, 0, 4, 0);
    if (alpha) ColorCombine(0, 0, 0, 0, 1);  // (white, times the texel's alpha)
    for (int k = 0; k < 256; k++) Cell(k, Tex(float(k % 16) * 16 + 8, float(k / 16) * 16 + 8));
    char what[80];
    snprintf(what, sizeof(what), "%s (%x), %s of texels", name, format, alpha ? "alphas" : "colours");
    Cells(what, ReadCells(256), 0, 256);
}

void Formats() {
    if (!Open()) return;
    SetTables();
    static const char* const kNames[] = {
        "RGB_332",   "YIQ_422", "ALPHA_8",   "INTENSITY_8", "ALPHA_INTENSITY_44", "P_8",   "P_8_6666", "7", "ARGB_8332",
        "AYIQ_8422", "RGB_565", "ARGB_1555", "ARGB_4444",   "ALPHA_INTENSITY_88", "AP_88", "F"};
    for (int f = 0; f < 16; f++) {
        // Every byte; for 16 bits, values that use every bit.
        if (f == 7 || f == 15) continue;
        Texture(
            0, 4, 0, f, false, 0, f < 8 ? Index : [](int, int x, int y) -> FxU32 {
                return FxU32((y * 16 + x) * 0x0101 ^ x * 0x1230 ^ y * 0x0407);
            });
        for (int alpha = 0; alpha < 2; alpha++) Texels(kNames[f], f, alpha != 0);
        if (f == GR_TEXFMT_YIQ_422 || f == GR_TEXFMT_AYIQ_8422) {
            if (Three()) Call("grTexNCCTable", 1);
            else Call("grTexNCCTable", 0, 1);
            Texels("  with NCC table 1", f, false);
            if (Three()) Call("grTexNCCTable", 0);
            else Call("grTexNCCTable", 0, 0);
        }
    }
    // The palette written in part, and by the other TMU.
    if (!Three()) {
        Texture(0, 4, 0, GR_TEXFMT_P_8, false, 0, Index);
        FxU32 white[256];
        memset(white, 0xFF, sizeof(white));
        Call("grTexDownloadTablePartial", 0, GR_TEXTABLE_PALETTE, white, 10, 20),
            Texels("P_8, entries 10 to 20 white", 5, false);
        Palette(1, white), Texels("P_8, TMU 1's palette white", 5, false);
    } else {
        Texture(0, 4, 0, GR_TEXFMT_P_8, false, 0, Index);
        for (int a = 0; a < 2; a++) {
            Palette(0, g_palette, true);
            if (a) Texture(0, 4, 0, GR_TEXFMT_P_8, false, 0, Index);  // (its source set after the table)
            Texels(
                a ? "P_8 with a 6666 palette, the source set after" : "P_8 with a 6666 palette, the source set before",
                5, false);
            Texels("  its", 5, true);
            Palette(0, g_palette);
        }
    }
}

// ---------------------------------------------------------------- 82 to 85: where a texel is taken

// The texel shown is its column and row: ARGB_4444's red and green.
FxU32 Place(int, int x, int y) { return FxU32(0xF000 | (x & 15) << 8 | (y & 15) << 4); }

void Addresses() {
    if (!Open()) return;
    Textured();
    // s from -40 to 552 of 256, through each clamp mode, for sizes and aspects.
    static const char* const kModes[] = {"wrap", "clamp", "mirror"};
    for (int aspect = -3; aspect <= 3; aspect++)
        for (const int log2 : {4, 2, 0}) {
            Texture(0, log2, aspect, GR_TEXFMT_ARGB_4444, false, 0, Place);
            for (int mode = 0; mode < 3; mode++) {
                Call("grTexClampMode", 0, mode, mode);
                Clear(0);
                int n = 0;
                for (int c = -40; c < 552; c += 4) Cell(n++, Tex(float(c), 2)), Cell(160 + n - 1, Tex(2, float(c)));
                char what[80];
                snprintf(what, sizeof(what), "aspect %d, side %d, %s, s -40 to 552", aspect, 1 << log2, kModes[mode]);
                const FxU16* const px = ReadCells(320);
                Cells(what, px, 0, n);
                Cells("  t the same", px, 160, n);
            }
        }
}

void Sampling() {
    if (!Open()) return;
    Textured();
    Texture(0, 3, 0, GR_TEXFMT_INTENSITY_8, false, 0,
            [](int, int x, int y) -> FxU32 { return x == 3 && y == 3 ? 255 : 0; });
    // One bright texel, from every sixteenth of a texel (32 of 256 a texel), point sampled and bilinear.
    for (int filter = 0; filter < 2; filter++) {
        Call("grTexFilterMode", 0, filter, filter);
        Clear(0);
        int n = 0;
        for (int i = 0; i < 160; i++) Cell(n++, Tex(64 + float(i), 112));
        for (int i = 0; i < 160; i++) Cell(n++, Tex(112, 64 + float(i)));
        for (int i = 0; i < 160; i++) Cell(n++, Tex(95 + float(i) / 64, 112));  // (finer than the hardware's steps)
        Cells(filter ? "bilinear, s by 1/32 texel" : "point, s by 1/32 texel", ReadColor(), 0, 160);
        Cells("  t", ReadColor(), 160, 160);
        Cells("  s by 1/2048 texel", ReadColor(), 320, 160);
    }
    // Texels past each other: weights of two known texels.
    Texture(0, 3, 0, GR_TEXFMT_INTENSITY_8, false, 0, [](int, int x, int) -> FxU32 { return x & 1 ? 200 : 13; });
    Clear(0);
    for (int i = 0; i < 64; i++) Cell(i, Tex(16 + float(i), 112));
    Cells("bilinear between 13 and 200", ReadCells(64), 0, 64);
    // Magnified or minified: which filter, with the two different.
    for (int k = 0; k < 2; k++) {
        Call("grTexFilterMode", 0, k, !k);
        Clear(0);
        GrVertex v[4];
        static const float kSpan[] = {4,  8,  15, 16, 17, 24, 31,
                                      32, 33, 40, 48, 64, 90, 128};  // coordinates over 16 pixels: 32 a texel
        for (int i = 0; i < 14; i++) {
            for (int c = 0; c < 4; c++) v[c] = Tex(c & 1 ? 10 + kSpan[i] * 16 : 10, c & 2 ? 10 + kSpan[i] * 16 : 10);
            Quad4(float(i % 8 * 80), float(i / 8 * 20), 16, 16, v);
        }
        const FxU16* const px = ReadColor();
        for (int i = 0; i < 14; i++) {
            char what[80];
            snprintf(what, sizeof(what), "minified %s, %g of 32 a pixel",
                     k ? "bilinear, magnified point" : "point, magnified bilinear", double(kSpan[i]));
            Words(what, px + (i / 8 * 20 + 5) * kW + i % 8 * 80, 16);
        }
    }
}

// A texture seen at a slant: s/w and 1/w across a span.
void Perspective() {
    if (!Open()) return;
    Textured();
    Texture(0, 4, 0, GR_TEXFMT_ARGB_4444, false, 0, Place);
    static const float kFar[] = {1, 0.5f, 0.1f, 0.01f, 0.001f};
    for (const float end : kFar)
        for (int same = 0; same < 2; same++) {
            Clear(0);
            GrVertex v[4];
            for (int c = 0; c < 4; c++) {
                const float o = c & 1 ? end : 1.0f;
                v[c] = Tex(c & 1 ? 256.0f : 0, c & 2 ? 256.0f : 0, o);
                if (same) v[c].tmuvtx[0].oow = 1;  // (its own w: none)
            }
            Quad4(0, 0, 256, 64, v);
            char what[80];
            snprintf(what, sizeof(what), "1/w 1 to %g%s", double(end), same ? ", the TMU's 1" : "");
            Words(what, ReadColor(GR_BUFFER_BACKBUFFER, 33, 1) + 33 * kW, 256);
        }
    // Glide 2's hints left out: the TMU's w and s, t taken from which place.
    if (Three()) return;
    Texture(1, 4, 0, GR_TEXFMT_ARGB_4444, false, 0,
            [](int, int x, int y) -> FxU32 { return FxU32(0xF000 | x << 4 | y); });
    TexCombine(0, 7, 8, 1, 0, 0, 0);
    for (int hints = 0; hints < 32; hints++) {
        Call("grHints", GR_HINT_STWHINT, hints);
        Clear(0);
        GrVertex v[4];
        for (int c = 0; c < 4; c++) {
            v[c] = Vtx(0, 0);
            v[c].oow = c & 1 ? 0.5f : 1.0f;
            v[c].tmuvtx[0].oow = c & 1 ? 0.25f : 1.0f, v[c].tmuvtx[1].oow = c & 1 ? 0.125f : 1.0f;
            v[c].tmuvtx[0].sow = c & 1 ? 100.0f : 0, v[c].tmuvtx[0].tow = c & 2 ? 100.0f : 0;
            v[c].tmuvtx[1].sow = c & 1 ? 0 : 200.0f, v[c].tmuvtx[1].tow = c & 2 ? 0 : 60.0f;
        }
        Quad4(0, 0, 32, 16, v);
        char what[48];
        snprintf(what, sizeof(what), "both TMUs, STW hints %x", hints);
        Words(what, ReadColor(GR_BUFFER_BACKBUFFER, 7, 1) + 7 * kW, 32);
    }
}

// ---------------------------------------------------------------- 86 to 90: mipmaps

// Each level a grey of its own: 256's 15, 128's 14...
FxU32 Level(int log2, int, int) { return FxU32(0xF000 | (log2 + 4) * 0x111); }

// Quads whose texels a pixel go up by an eighth of a level.
void Scales(const char* what, int n = 72, float from = -1) {
    Clear(0);
    for (int i = 0; i < n; i++) {
        const float texels = Exp2(from + float(i) / 8);
        GrVertex v[4];
        for (int c = 0; c < 4; c++) v[c] = Tex(c & 1 ? texels * 8 : 0, c & 2 ? texels * 8 : 0);
        Quad4(float(i % 72 * 8), float(i / 72 * 8), 8, 8, v);
    }
    const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, 0, 8);
    FxU16 row[72];
    for (int i = 0; i < n; i++) row[i] = At(px, i * 8 + 3, 3);
    Words(what, row, n);
}

void Mipmaps() {
    if (!Open()) return;
    Textured();
    Texture(0, 8, 0, GR_TEXFMT_ARGB_4444, true, 0, Level);
    for (int mode = 0; mode < 3; mode++)
        for (int blend = 0; blend < 2; blend++) {
            Call("grTexMipMapMode", 0, mode, blend);
            char what[96];
            snprintf(what, sizeof(what), "mip mode %d, blend %d, texels a pixel from 1/2, each 2^(1/8) times", mode,
                     blend);
            Scales(what);
        }
    Call("grTexMipMapMode", 0, GR_MIPMAP_NEAREST, FXFALSE);
    for (float bias = -8; bias <= 7.75f; bias += bias >= -2 && bias < 2 ? 0.25f : 1.0f) {
        Call("grTexLodBiasValue", 0, bias);
        char what[48];
        snprintf(what, sizeof(what), "bias %g", double(bias));
        Scales(what);
    }
    Call("grTexLodBiasValue", 0, 0.0f);
    // Stretched one way: which of the two directions counts.
    Clear(0);
    for (int i = 0; i < 64; i++) {
        GrVertex v[4];
        for (int c = 0; c < 4; c++) v[c] = Tex(c & 1 ? Exp2(float(i % 8)) * 8 : 0, c & 2 ? Exp2(float(i / 8)) * 8 : 0);
        Quad4(float(i % 8 * 8), float(i / 8 * 8), 8, 8, v);
    }
    for (int r = 0; r < 8; r++) {
        FxU16 row[8];
        const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, r * 8 + 3, 1);
        for (int i = 0; i < 8; i++) row[i] = At(px, i * 8 + 3, r * 8 + 3);
        char what[64];
        snprintf(what, sizeof(what), "t %d texels a pixel, s 1, 2, 4 ... 128", 1 << r);
        Words(what, row, 8);
    }
    // Turned by 45 degrees, and a triangle with a slant, where the level is chosen by triangle or pixel.
    Clear(0);
    for (int i = 0; i < 40; i++) {
        const float t = Exp2(float(i) / 8) * 8;
        GrVertex v[4] = {Tex(0, t), Tex(t, 2 * t), Tex(t, 0), Tex(2 * t, t)};
        Quad4(float(i * 8), 0, 8, 8, v);
    }
    FxU16 row[40];
    const FxU16* const turned = ReadColor(GR_BUFFER_BACKBUFFER, 0, 8);
    for (int i = 0; i < 40; i++) row[i] = At(turned, i * 8 + 3, 3);
    Words("turned 45 degrees", row, 40);
    Clear(0);
    GrVertex v[4];
    for (int c = 0; c < 4; c++) v[c] = Tex(c & 1 ? 25600.0f : 0, c & 2 ? 256.0f : 0, c & 1 ? 0.01f : 1.0f);
    Quad4(0, 0, 400, 64, v);
    Words("a slant, 1/w 1 to .01", ReadColor() + 31 * kW, 400);
    // The dither of NEAREST_DITHER, and of blending, over the pixels.
    Call("grTexMipMapMode", 0, GR_MIPMAP_NEAREST_DITHER, FXFALSE);
    if (!Three()) Call("grHints", GR_HINT_ALLOW_MIPMAP_DITHER, 1);
    else Call("grEnable", GR_ALLOW_MIPMAP_DITHER);
    for (const float l : {0.0f, 0.25f, 0.5f, 0.75f}) {
        Clear(0);
        for (int c = 0; c < 4; c++) v[c] = Tex(c & 1 ? Exp2(l) * 32 : 0, c & 2 ? Exp2(l) * 32 : 0);
        Quad4(0, 0, 32, 32, v);
        P("dithered at level %g:\n", double(l));
        const FxU16* const px = ReadColor();
        for (int y = 8; y < 13; y++) Words("  ", px + y * kW + 8, 8);
    }
}

void LevelRanges() {
    if (!Open()) return;
    Textured();
    Call("grTexMipMapMode", 0, GR_MIPMAP_NEAREST, FXFALSE);
    static FxU16 data[90000];
    int n = 0;
    for (int l = 8; l >= 0; l--)
        for (int i = 0; i < 1 << 2 * l; i++) data[n++] = FxU16(Level(l, 0, 0));
    GrTexInfo whole = TexInfo(0, 8, 0, GR_TEXFMT_ARGB_4444, data);
    Call("grTexDownloadMipMap", 0, 0, GR_MIPMAPLEVELMASK_BOTH, &whole);
    // Its source given fewer levels than there are.
    for (int large = 8; large >= 0; large -= 2)
        for (int small = large; small >= 0; small -= 3) {
            GrTexInfo i = TexInfo(small, large, 0, GR_TEXFMT_ARGB_4444, data);
            Call("grTexSource", 0,
                 large < 8 ? Call("grTexCalcMemRequired", Lod(large + 1), Lod(8), Aspect(0), GR_TEXFMT_ARGB_4444) : 0,
                 3, &i);
            char what[64];
            snprintf(what, sizeof(what), "levels %d to %d", 1 << large, 1 << small);
            Scales(what, 72, large - 8.0f - 1);
        }
    // Even and odd levels in a memory each, one TMU or two.
    for (int mask = 1; mask <= 2; mask++) {
        Call("grTexDownloadMipMap", 0, 0, mask, &whole);
        Call("grTexSource", 0, 0, mask, &whole);
        char what[48];
        snprintf(what, sizeof(what), "mask %d alone", mask);
        Scales(what);
        Call("grTexFilterMode", 0, 1, 1);
        Scales("  bilinear");
        Call("grTexFilterMode", 0, 0, 0);
    }
    // Trilinear with both TMUs, as Glide's guide has it.
    Call("grTexDownloadMipMap", 0, 0, GR_MIPMAPLEVELMASK_ODD, &whole),
        Call("grTexSource", 0, 0, GR_MIPMAPLEVELMASK_ODD, &whole);
    Call("grTexDownloadMipMap", 1, 0, GR_MIPMAPLEVELMASK_EVEN, &whole),
        Call("grTexSource", 1, 0, GR_MIPMAPLEVELMASK_EVEN, &whole);
    for (int t = 0; t < 2; t++) Call("grTexMipMapMode", t, GR_MIPMAP_NEAREST, FXTRUE);
    TexCombine(1, 1, 0, 1, 0, 0, 0);
    for (const int factor : {5, 0xD}) {
        TexCombine(0, 7, factor, 7, factor, 0, 0);
        Clear(0);
        for (int i = 0; i < 72; i++) {
            const float texels = Exp2(-1 + float(i) / 8);
            GrVertex v[4];
            for (int c = 0; c < 4; c++) {
                v[c] = Tex(c & 1 ? texels * 8 : 0, c & 2 ? texels * 8 : 0);
                v[c].tmuvtx[1] = v[c].tmuvtx[0];
            }
            Quad4(float(i * 8), 0, 8, 8, v);
        }
        FxU16 row[72];
        const FxU16* const px = ReadColor(GR_BUFFER_BACKBUFFER, 0, 8);
        for (int i = 0; i < 72; i++) row[i] = At(px, i * 8 + 3, 3);
        char what[64];
        snprintf(what, sizeof(what), "trilinear over two TMUs, factor %x", factor);
        Words(what, row, 72);
    }
}

// Partial and single-level downloads, and a base address a level (multibase).
void Downloads() {
    if (!Open()) return;
    Textured();
    static FxU16 data[256 * 256];
    for (int l = 8; l >= 0; l--) {
        for (int i = 0; i < 1 << 2 * l; i++) data[i] = FxU16(Level(l, 0, 0));
        Call("grTexDownloadMipMapLevel", 0, 0x40000, Lod(l), Lod(8), Aspect(0), GR_TEXFMT_ARGB_4444, 3, data);
    }
    GrTexInfo i = TexInfo(0, 8, 0, GR_TEXFMT_ARGB_4444, data);
    Call("grTexSource", 0, 0x40000, 3, &i);
    Call("grTexMipMapMode", 0, GR_MIPMAP_NEAREST, FXFALSE);
    Scales("a level at a time");
    for (int k = 0; k < 256 * 256; k++) data[k] = 0xFF00;
    Call("grTexDownloadMipMapLevelPartial", 0, 0x40000, Lod(4), Lod(8), Aspect(0), GR_TEXFMT_ARGB_4444, 3, data, 3, 6);
    Call("grTexMipMapMode", 0, GR_MIPMAP_DISABLE, FXFALSE);
    i = TexInfo(4, 4, 0, GR_TEXFMT_ARGB_4444, data);
    const FxU32 at = 0x40000 + Call("grTexCalcMemRequired", Lod(5), Lod(8), Aspect(0), GR_TEXFMT_ARGB_4444);
    P("the 16 texels level at %lx\n", static_cast<unsigned long>(at));
    Call("grTexSource", 0, at, 3, &i);
    Clear(0);
    for (int y = 0; y < 16; y++) Cell(y, Tex(100, float(y * 16 + 8)));
    Cells("rows 3 to 6 of it written alone", ReadCells(16), 0, 16);
    // The levels' own addresses.
    Call("grTexMultibase", 0, FXTRUE);
    static const int kFrom[] = {8, 7, 6, 5};
    for (int r = 0; r < 4; r++) {
        for (int l = kFrom[r]; l >= (r == 3 ? 0 : kFrom[r]); l--) {
            for (int k = 0; k < 1 << 2 * l; k++) data[k] = FxU16(0xF000 | ((l + 4) * 0x111 ^ 0x00F));
            GrTexInfo one = TexInfo(l, l, 0, GR_TEXFMT_ARGB_4444, data);
            FxU32 offset = 0;
            for (int above = kFrom[r]; above > l; above--)
                offset += Call("grTexCalcMemRequired", Lod(above), Lod(above), Aspect(0), GR_TEXFMT_ARGB_4444);
            Call("grTexDownloadMipMap", 0, 0x80000 + r * 0x40000 + offset, 3, &one);
        }
    }
    i = TexInfo(0, 8, 0, GR_TEXFMT_ARGB_4444, data);
    Call("grTexSource", 0, 0x80000, 3, &i);
    for (int r = 0; r < 4; r++) Call("grTexMultibaseAddress", 0, Three() ? 3 - r : r, 0x80000 + r * 0x40000, 3, &i);
    Call("grTexMipMapMode", 0, GR_MIPMAP_NEAREST, FXFALSE);
    Scales("a base address each");
    Call("grTexMultibase", 0, FXFALSE);
    // Past the end of the texture memory, and a square that crosses its 2 MB line.
    const FxU32 end = Call("grTexMaxAddress", 0);
    P("the last address %lx\n", static_cast<unsigned long>(end));
    Call("grTexMipMapMode", 0, GR_MIPMAP_DISABLE, FXFALSE);
    for (const FxU32 a : {0x1F0000u, 0x200000u, 0x1FFF00u}) {
        Texture(0, 8, 0, GR_TEXFMT_ARGB_4444, false, a, Place);
        Clear(0);
        for (int k = 0; k < 64; k++) Cell(k, Tex(float(k * 4 + 2), float(k * 4 + 2)));
        char what[48];
        snprintf(what, sizeof(what), "256x256 at %lx", static_cast<unsigned long>(a));
        Cells(what, ReadCells(64), 0, 64);
    }
}

// ---------------------------------------------------------------- 91: detail textures

void Detail() {
    if (!Open()) return;
    Textured();
    Texture(0, 8, 0, GR_TEXFMT_ARGB_4444, true, 0, [](int, int, int) -> FxU32 { return 0xF222; });
    Texture(1, 8, 0, GR_TEXFMT_ARGB_4444, true, 0, [](int, int, int) -> FxU32 { return 0xFDDD; });
    for (int t = 0; t < 2; t++) Call("grTexMipMapMode", t, GR_MIPMAP_NEAREST, FXFALSE);
    TexCombine(1, 1, 0, 1, 0, 0, 0);
    for (const int factor : {4, 0xC, 5, 0xD}) {
        TexCombine(0, 7, factor, 7, factor, 0, 0);
        for (int scale = 0; scale < 8; scale += scale ? 3 : 1)
            for (const int bias : {-8, 0, 8, 24, 31})
                for (const float most : {0.5f, 1.0f}) {
                    Call("grTexDetailControl", 0, bias, scale, most);
                    char what[80];
                    snprintf(what, sizeof(what), "factor %x, bias %d, scale %d, most %g", factor, bias, scale,
                             double(most));
                    Scales(what);
                }
    }
}

}  // namespace

const Section kTextureSections[] = {{80, "texture formats", Formats, 60, 6},
                                    {82, "clamping, wrapping and mirroring", Addresses, 120, 6},
                                    {83, "sampling", Sampling, 60, 6},
                                    {84, "perspective, and the STW hints", Perspective, 60, 6},
                                    {86, "mipmap levels", Mipmaps, 60, 6},
                                    {87, "ranges of levels, and split ones", LevelRanges, 60, 6},
                                    {88, "downloads and base addresses", Downloads, 60, 6},
                                    {91, "detail textures", Detail, 60, 6},
                                    {0, nullptr, nullptr, 0, 0}};
