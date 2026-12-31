// The CPU pixel conversions (src/pixconv.h, src/lfbformat.cpp) checked natively, against one-pixel
// versions written out plainly: every 16-bit value, 32-bit values at random, every length up to 40,
// rows at odd addresses, and nothing written past a row's end. tools/san_pixels.sh builds and runs
// it with the sanitizers.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#include "swappacer.h"
#include "lfbformat.h"
#include "pixconv.h"

using namespace gl2d9;

namespace {

int g_failed;

void Check(bool ok, const char* what, int a = 0, int b = 0) {
    if (ok || g_failed++ > 20) return;
    printf("FAIL %s (%d, %d)\n", what, a, b);
}

uint32_t Random() {
    static uint32_t s = 0x12345678;
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return s;
}

const int kModes[] = {GR_LFBWRITEMODE_565,       GR_LFBWRITEMODE_555,       GR_LFBWRITEMODE_1555,
                      GR_LFBWRITEMODE_888,       GR_LFBWRITEMODE_8888,      GR_LFBWRITEMODE_565_DEPTH,
                      GR_LFBWRITEMODE_555_DEPTH, GR_LFBWRITEMODE_1555_DEPTH};

bool Five(int mode) {
    return mode == GR_LFBWRITEMODE_555 || mode == GR_LFBWRITEMODE_555_DEPTH || mode == GR_LFBWRITEMODE_1555 ||
           mode == GR_LFBWRITEMODE_1555_DEPTH;
}
bool OwnAlpha(int mode) {
    return mode == GR_LFBWRITEMODE_1555 || mode == GR_LFBWRITEMODE_1555_DEPTH || mode == GR_LFBWRITEMODE_8888;
}

uint32_t Widen(uint32_t v, int bits) { return v << (8 - bits) | v >> (2 * bits - 8); }

// One pixel of a format as ARGB: its channels by their places, one after the other.
uint32_t ToArgb(int mode, int lanes, uint32_t constantAlpha, uint32_t v) {
    uint32_t a, r, g, b;
    if (mode == GR_LFBWRITEMODE_888 || mode == GR_LFBWRITEMODE_8888) {
        const uint32_t c[4] = {v >> 24, v >> 16 & 0xFF, v >> 8 & 0xFF, v & 0xFF};               // highest first
        static const int kAt[4][4] = {{0, 1, 2, 3}, {0, 3, 2, 1}, {3, 0, 1, 2}, {3, 2, 1, 0}};  // a, r, g, b
        a = c[kAt[lanes][0]], r = c[kAt[lanes][1]], g = c[kAt[lanes][2]], b = c[kAt[lanes][3]];
    } else {
        v &= 0xFFFF;
        if (Five(mode)) {
            const int down = lanes >= 2 ? 1 : 0;  // 5551
            a = (lanes >= 2 ? v & 1 : v >> 15) ? 0xFF : 0;
            r = Widen(v >> (10 + down) & 31, 5), g = Widen(v >> (5 + down) & 31, 5), b = Widen(v >> down & 31, 5);
        } else {
            a = 0, r = Widen(v >> 11, 5), g = Widen(v >> 5 & 63, 6), b = Widen(v & 31, 5);
        }
        if (lanes & 1) std::swap(r, b);
    }
    if (!OwnAlpha(mode)) a = constantAlpha;
    return a << 24 | r << 16 | g << 8 | b;
}

uint32_t FromArgb(int mode, int lanes, uint32_t c, uint32_t depth) {
    uint32_t a = c >> 24, r = c >> 16 & 0xFF, g = c >> 8 & 0xFF, b = c & 0xFF;
    if (mode == GR_LFBWRITEMODE_888 || mode == GR_LFBWRITEMODE_8888) {
        switch (lanes) {
        case 1: return a << 24 | b << 16 | g << 8 | r;
        case 2: return r << 24 | g << 16 | b << 8 | a;
        case 3: return b << 24 | g << 16 | r << 8 | a;
        default: return c;
        }
    }
    if (lanes & 1) std::swap(r, b);
    uint32_t v;
    if (Five(mode)) {
        const uint32_t top = OwnAlpha(mode);  // (written as opaque)
        v = (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        v = lanes >= 2 ? v << 1 | top : v | top << 15;
    } else {
        v = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
    }
    return HasDepth(mode) ? v | depth << 16 : v;
}

// Every format, order of the channels and length, at an odd address.
void Formats() {
    for (int mode : kModes)
        for (int lanes = 0; lanes < 4; lanes++) {
            const int bytes = PixelBytes(mode);
            auto length = [&](size_t n, bool counting) {
                std::vector<uint8_t> row(n * bytes + 3, 0xA5), back(n * bytes + 3, 0xA5);
                std::vector<uint32_t> argb(n + 1, 0xDEADBEEF);
                std::vector<uint16_t> depth(n + 1, 0xBEEF);
                for (size_t i = 0; i < n; i++) {
                    const uint32_t v = counting ? uint32_t(i) | (Random() & 0xFFFF0000u) : Random();
                    memcpy(&row[1 + i * bytes], &v, size_t(bytes));
                }
                RowToArgb(mode, lanes, 0x5A, &row[1], argb.data(), depth.data(), n);
                for (size_t i = 0; i < n; i++) {
                    uint32_t v = 0;
                    memcpy(&v, &row[1 + i * bytes], size_t(bytes));
                    Check(argb[i] == ToArgb(mode, lanes, 0x5A, v), "to ARGB", mode, lanes);
                    if (HasDepth(mode)) Check(depth[i] == v >> 16, "depth", mode, lanes);
                }
                Check(argb[n] == 0xDEADBEEF && depth[n] == 0xBEEF, "past the end", mode, lanes);
                for (size_t i = 0; i < n; i++) argb[i] = Random();
                for (int with = 0; with < 2; with++) {
                    RowFromArgb(mode, lanes, argb.data(), with ? depth.data() : nullptr, &back[1], n);
                    for (size_t i = 0; i < n; i++) {
                        uint32_t v = 0;
                        memcpy(&v, &back[1 + i * bytes], size_t(bytes));
                        Check(v == FromArgb(mode, lanes, argb[i], with ? depth[i] : 0), "from ARGB", mode, lanes);
                    }
                }
                Check(back[0] == 0xA5 && back[n * bytes + 1] == 0xA5, "back past the end", mode, lanes);
            };
            for (size_t n = 0; n <= 40; n++) length(n, false);
            length(0x10000, true);
            length(1000, false);
        }
}

void Texels() {
    std::vector<uint16_t> in(0x10000);
    for (size_t i = 0; i < in.size(); i++) in[i] = uint16_t(i);
    std::vector<uint32_t> out(in.size());
    pix::Row565(in.data(), out.data(), in.size());
    for (size_t i = 0; i < in.size(); i++) Check(out[i] == pix::Scalar565(in[i]), "565", int(i));
    pix::Row1555(in.data(), out.data(), in.size());
    for (size_t i = 0; i < in.size(); i++) Check(out[i] == pix::Scalar1555(in[i]), "1555", int(i));
    pix::Row4444(in.data(), out.data(), in.size());
    for (size_t i = 0; i < in.size(); i++) Check(out[i] == pix::Scalar4444(in[i]), "4444", int(i));
}

void Depths() {
    // Each value as the shader writes it (its middle) comes back as itself.
    std::vector<float> z(0x10000);
    std::vector<uint16_t> out(z.size() + 1, 0xBEEF);
    for (size_t i = 0; i < z.size(); i++) z[i] = (float(i) + 0.5f) / 65536.0f;
    pix::RowDepth16(z.data(), out.data(), z.size());
    for (size_t i = 0; i < z.size(); i++) Check(out[i] == i, "depth read back", int(i), out[i]);
    const float odd[] = {-1.0f, -0.0f, 0.0f, 1.0f,  2.0f,  1e30f, -1e30f, std::numeric_limits<float>::quiet_NaN(),
                         0.5f,  1.0f,  9.0f, -9.0f, 1e-9f, 0.25f, 0.75f,  std::numeric_limits<float>::infinity()};
    for (size_t n = 0; n <= 16; n++) {
        std::fill(out.begin(), out.end(), 0xBEEF);
        pix::RowDepth16(odd, out.data(), n);
        for (size_t i = 0; i < n; i++) Check(out[i] == pix::ScalarDepth16(odd[i]), "odd depth", int(i), out[i]);
        Check(out[n] == 0xBEEF, "depth past the end", int(n));
    }
}

void Differences() {
    for (int bytes = 2; bytes <= 4; bytes += 2)
        for (size_t n = 0; n <= 70; n++) {
            std::vector<uint8_t> a(n * bytes + 1), b, mask(n + 1, 7);
            for (uint8_t& v : a) v = uint8_t(Random());
            b = a;
            std::vector<uint8_t> want(n);
            for (size_t i = 0; i < n; i++)
                if (Random() & 1) {
                    b[1 + i * bytes + Random() % uint32_t(bytes)] ^= uint8_t(1u << (Random() & 7));
                    want[i] = 1;
                }
            pix::RowDiffers(a.data() + 1, b.data() + 1, bytes, mask.data(), n);
            Check(n == 0 || memcmp(mask.data(), want.data(), n) == 0, "differences", bytes, int(n));
            Check(mask[n] == 7, "mask past the end", bytes, int(n));
        }
}

void PutRgb() {
    for (size_t n = 0; n <= 40; n++)
        for (int masked = 0; masked < 2; masked++) {
            std::vector<uint32_t> in(n + 1), out(n + 1), want;
            std::vector<uint8_t> mask(n + 1);
            for (size_t i = 0; i <= n; i++)
                in[i] = Random(), out[i] = Random(), mask[i] = uint8_t(Random() & 1 ? Random() | 1 : 0);
            want = out;
            for (size_t i = 0; i < n; i++)
                if (!masked || mask[i]) want[i] = (out[i] & 0xFF000000u) | (in[i] & 0xFFFFFFu);
            pix::RowPutRgb(in.data(), masked ? mask.data() : nullptr, out.data(), n);
            Check(out == want, "colours put", masked, int(n));
        }
}

void AlphasAndMasks() {
    for (size_t n = 0; n <= 70; n++) {
        std::vector<uint32_t> in(n + 1);
        std::vector<uint16_t> out(n + 1, 0xBEEF);
        std::vector<uint8_t> mask(n + 1, 1);
        size_t ones = 0;
        for (size_t i = 0; i < n; i++) in[i] = Random(), mask[i] = Random() & 1, ones += mask[i];
        pix::RowAlpha(in.data(), out.data(), n);
        for (size_t i = 0; i < n; i++) Check(out[i] == in[i] >> 24, "alphas", int(i), out[i]);
        Check(out[n] == 0xBEEF, "alphas past the end", int(n));
        Check(pix::CountMask(mask.data(), n) == ones, "mask counted", int(n));
    }
}

// SwapPacer against a display that takes one queued frame a refresh and has a present wait once
// `depth` are queued, a game drawing `rate` frames a refresh with a long one now and then: the game
// keeps its own rate, and hardly a refresh is without a new frame.
void Pacing() {
    auto between = [](int64_t lo, int64_t hi) { return lo + int64_t(Random() % uint32_t(hi - lo + 1)); };
    for (int64_t period : {16667, 11765, 6944})  // (60, 85 and 144 Hz, in microseconds)
        for (int off : {-2, 2})                  // (the period told, thousandths off)
            for (int depth : {1, 3})
                for (int tenths : {7, 15, 30, 200}) {
                    const int64_t told = period + period * off / 1000, frame = period * 10 / tenths;
                    SwapPacer pacer;
                    int64_t t = 0, shown = 0, from = 0, missed = 0, frames = 0;
                    int noticed = -1;
                    for (int i = 0; i < 40000; i++) {
                        t += between(frame * 8 / 10, frame * 12 / 10) + (i % 2000 == 1999 ? between(5000, 30000) : 0);
                        frames++;
                        if (!pacer.Due(t)) continue;
                        const int64_t asked = t;
                        t += between(50, 300);
                        const int64_t late = t > shown + period ? (t - shown - 1) / period : 0;
                        shown += period * (late + 1);
                        t = std::max(t, shown - depth * period);
                        missed += late;
                        if (pacer.Presented(asked, t, told)) noticed = i, from = t, missed = frames = 0;
                    }
                    if (tenths < 10) {  // (slower than the display: its presents never wait)
                        Check(noticed < 0, "a slow game's swaps left alone", int(period), tenths);
                        continue;
                    }
                    Check(noticed >= 0 && noticed < 60, "waiting presents noticed", int(period), tenths);
                    Check(frames * frame * 100 > (t - from) * 90, "the game's own rate", int(period), tenths);
                    Check(missed * period * 100 < (t - from) * 2, "refreshes without a new frame", int(period), tenths);
                }
}

}  // namespace

int main() {
    Formats();
    Texels();
    Depths();
    Differences();
    PutRgb();
    AlphasAndMasks();
    Pacing();
    printf(g_failed ? "%d checks failed\n" : "all pixel conversions right, and the pacing\n", g_failed);
    return g_failed != 0;
}
