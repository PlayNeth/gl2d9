// Pixel row conversions: Voodoo texel and frame buffer formats to and from 32-bit ARGB
// (0xAARRGGBB), a row at a time, with SSE2 for the 16-bit RGB formats. Every channel is
// widened by repeating its top bits (5 bits: (v << 3) | (v >> 2)), as the hardware does.
// Free of Windows and of the rest of gl2d9, so that tests/pixels.cpp can check them natively
// against Scalar*.
#pragma once
#include <emmintrin.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gl2d9 {
namespace pix {

// ---------------------------------------------------------------- scalar (the reference)

inline uint32_t Scalar565(uint32_t v) {
    const uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    return 0xFF000000u | ((r << 3) | (r >> 2)) << 16 | ((g << 2) | (g >> 4)) << 8 | ((b << 3) | (b >> 2));
}
inline uint32_t Scalar1555(uint32_t v) {
    const uint32_t r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
    return (v & 0x8000 ? 0xFF000000u : 0) | ((r << 3) | (r >> 2)) << 16 | ((g << 3) | (g >> 2)) << 8 |
           ((b << 3) | (b >> 2));
}
inline uint32_t Scalar4444(uint32_t v) {
    return ((v >> 12) & 15) * 0x11000000u | ((v >> 8) & 15) * 0x110000u | ((v >> 4) & 15) * 0x1100u | (v & 15) * 0x11u;
}
inline uint16_t ScalarTo565(uint32_t c) {
    return uint16_t(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}
inline uint16_t ScalarTo555(uint32_t c) {
    return uint16_t(((c >> 9) & 0x7C00) | ((c >> 6) & 0x03E0) | ((c >> 3) & 0x001F));
}
inline uint32_t ScalarSwapRedBlue(uint32_t c) { return (c & 0xFF00FF00u) | (c >> 16 & 0xFF) | (c & 0xFF) << 16; }
inline uint32_t ScalarSwapBytes(uint32_t c) { return c << 24 | (c & 0xFF00) << 8 | (c >> 8 & 0xFF00) | c >> 24; }
// A depth of 0..1 (NaN: 0) as Glide's 16-bit value, the fraction dropped.
inline uint16_t ScalarDepth16(float z) {
    const float v = z * 65536.0f;
    return uint16_t(!(v > 0.0f) ? 0.0f : v < 65535.0f ? v : 65535.0f);
}

// ---------------------------------------------------------------- rows

// 16-bit RGB texels to ARGB, eight at a time.
namespace detail {
// Two registers of eight 16-bit lanes (G << 8 | B, A << 8 | R) interleaved into eight ARGB pixels.
inline void Store8(uint32_t* out, __m128i gb, __m128i ar) {
    _mm_storeu_si128(reinterpret_cast<__m128i*>(out), _mm_unpacklo_epi16(gb, ar));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 4), _mm_unpackhi_epi16(gb, ar));
}
inline __m128i Load(const void* p) { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }
inline void Store(void* p, __m128i v) { _mm_storeu_si128(static_cast<__m128i*>(p), v); }
// The low halves of eight 32-bit lanes (sign-extended for packs, which then keeps the bits).
inline __m128i PackLow(__m128i a, __m128i b) {
    return _mm_packs_epi32(_mm_srai_epi32(_mm_slli_epi32(a, 16), 16), _mm_srai_epi32(_mm_slli_epi32(b, 16), 16));
}
inline __m128i Widen5(__m128i x) { return _mm_or_si128(_mm_slli_epi16(x, 3), _mm_srli_epi16(x, 2)); }
}  // namespace detail

inline void Row565(const uint16_t* in, uint32_t* out, size_t n) {
    size_t i = 0;
    const __m128i m6 = _mm_set1_epi16(63), m5 = _mm_set1_epi16(31), a = _mm_set1_epi16(short(0xFF00));
    for (; i + 8 <= n; i += 8) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + i));
        const __m128i r = detail::Widen5(_mm_srli_epi16(v, 11));
        __m128i g = _mm_and_si128(_mm_srli_epi16(v, 5), m6);
        g = _mm_or_si128(_mm_slli_epi16(g, 2), _mm_srli_epi16(g, 4));
        const __m128i b = detail::Widen5(_mm_and_si128(v, m5));
        detail::Store8(out + i, _mm_or_si128(_mm_slli_epi16(g, 8), b), _mm_or_si128(a, r));
    }
    for (; i < n; i++) out[i] = Scalar565(in[i]);
}

inline void Row1555(const uint16_t* in, uint32_t* out, size_t n) {
    size_t i = 0;
    const __m128i m5 = _mm_set1_epi16(31), aMask = _mm_set1_epi16(short(0xFF00));
    for (; i + 8 <= n; i += 8) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + i));
        const __m128i r = detail::Widen5(_mm_and_si128(_mm_srli_epi16(v, 10), m5));
        const __m128i g = detail::Widen5(_mm_and_si128(_mm_srli_epi16(v, 5), m5));
        const __m128i b = detail::Widen5(_mm_and_si128(v, m5));
        const __m128i a = _mm_and_si128(_mm_srai_epi16(v, 15), aMask);  // the top bit: 0xFF00 or 0
        detail::Store8(out + i, _mm_or_si128(_mm_slli_epi16(g, 8), b), _mm_or_si128(a, r));
    }
    for (; i < n; i++) out[i] = Scalar1555(in[i]);
}

inline void Row4444(const uint16_t* in, uint32_t* out, size_t n) {
    size_t i = 0;
    const __m128i m4 = _mm_set1_epi16(15);
    auto widen = [](__m128i x) { return _mm_or_si128(_mm_slli_epi16(x, 4), x); };
    for (; i + 8 <= n; i += 8) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + i));
        const __m128i a = widen(_mm_srli_epi16(v, 12));
        const __m128i r = widen(_mm_and_si128(_mm_srli_epi16(v, 8), m4));
        const __m128i g = widen(_mm_and_si128(_mm_srli_epi16(v, 4), m4));
        const __m128i b = widen(_mm_and_si128(v, m4));
        detail::Store8(out + i, _mm_or_si128(_mm_slli_epi16(g, 8), b), _mm_or_si128(_mm_slli_epi16(a, 8), r));
    }
    for (; i < n; i++) out[i] = Scalar4444(in[i]);
}

// 8-bit texels through a 256-entry table of ARGB (the format's colors, a palette, NCC).
inline void Row8(const uint8_t* in, const uint32_t* lut, uint32_t* out, size_t n) {
    for (size_t i = 0; i < n; i++) out[i] = lut[in[i]];
}
// 16-bit texels: an 8-bit color through the table, alpha the high byte (8332, AP88, AYIQ, AI88).
inline void Row8A8(const uint16_t* in, const uint32_t* lut, uint32_t* out, size_t n) {
    for (size_t i = 0; i < n; i++) out[i] = (lut[in[i] & 0xFF] & 0xFFFFFFu) | uint32_t(in[i] >> 8) << 24;
}

// ARGB to 16 bits, eight at a time: a channel's place given by the shift down and the mask.
namespace detail {
inline __m128i To16(__m128i c, int r, uint32_t rm, int g, uint32_t gm) {
    const __m128i v = _mm_or_si128(_mm_and_si128(_mm_srli_epi32(c, r), _mm_set1_epi32(int(rm))),
                                   _mm_and_si128(_mm_srli_epi32(c, g), _mm_set1_epi32(int(gm))));
    return _mm_or_si128(v, _mm_and_si128(_mm_srli_epi32(c, 3), _mm_set1_epi32(0x1F)));
}
}  // namespace detail
inline void RowTo565(const uint32_t* in, uint16_t* out, size_t n) {
    size_t i = 0;
    auto four = [&](size_t at) { return detail::To16(detail::Load(in + at), 8, 0xF800, 5, 0x07E0); };
    for (; i + 8 <= n; i += 8) detail::Store(out + i, detail::PackLow(four(i), four(i + 4)));
    for (; i < n; i++) out[i] = ScalarTo565(in[i]);
}
// The top bit `top` (0 or 0x8000).
inline void RowTo555(const uint32_t* in, uint16_t* out, size_t n, uint16_t top) {
    size_t i = 0;
    const __m128i t = _mm_set1_epi16(short(top));
    auto four = [&](size_t at) { return detail::To16(detail::Load(in + at), 9, 0x7C00, 6, 0x03E0); };
    for (; i + 8 <= n; i += 8) detail::Store(out + i, _mm_or_si128(detail::PackLow(four(i), four(i + 4)), t));
    for (; i < n; i++) out[i] = ScalarTo555(in[i]) | top;
}

// ---------------------------------------------------------------- channels moved, words joined and split
// (void*: the game's memory, which may lie at any address.)

// Each 32-bit pixel's red and blue swapped (in and out may be the same).
inline void RowSwapRedBlue(const void* in, void* out, size_t n) {
    const auto* s = static_cast<const uint8_t*>(in);
    auto* d = static_cast<uint8_t*>(out);
    size_t i = 0;
    const __m128i keep = _mm_set1_epi32(int(0xFF00FF00u)), low = _mm_set1_epi32(0xFF);
    for (; i + 4 <= n; i += 4) {
        const __m128i v = detail::Load(s + i * 4);
        const __m128i moved =
            _mm_or_si128(_mm_and_si128(_mm_srli_epi32(v, 16), low), _mm_slli_epi32(_mm_and_si128(v, low), 16));
        detail::Store(d + i * 4, _mm_or_si128(_mm_and_si128(v, keep), moved));
    }
    for (uint32_t v; i < n; i++) {
        memcpy(&v, s + i * 4, 4);
        v = ScalarSwapRedBlue(v);
        memcpy(d + i * 4, &v, 4);
    }
}
// Each 32-bit pixel's bytes in the opposite order.
inline void RowSwapBytes(const void* in, void* out, size_t n) {
    const auto* s = static_cast<const uint8_t*>(in);
    auto* d = static_cast<uint8_t*>(out);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128i v = detail::Load(s + i * 4);
        v = _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));  // the bytes of each half, then the halves
        v = _mm_shufflehi_epi16(_mm_shufflelo_epi16(v, _MM_SHUFFLE(2, 3, 0, 1)), _MM_SHUFFLE(2, 3, 0, 1));
        detail::Store(d + i * 4, v);
    }
    for (uint32_t v; i < n; i++) {
        memcpy(&v, s + i * 4, 4);
        v = ScalarSwapBytes(v);
        memcpy(d + i * 4, &v, 4);
    }
}
// Each 32-bit pixel rotated left by `bits` (1 to 31).
inline void RowRotate(const void* in, void* out, size_t n, int bits) {
    const auto* s = static_cast<const uint8_t*>(in);
    auto* d = static_cast<uint8_t*>(out);
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m128i v = detail::Load(s + i * 4);
        detail::Store(d + i * 4, _mm_or_si128(_mm_slli_epi32(v, bits), _mm_srli_epi32(v, 32 - bits)));
    }
    for (uint32_t v; i < n; i++) {
        memcpy(&v, s + i * 4, 4);
        v = v << bits | v >> (32 - bits);
        memcpy(d + i * 4, &v, 4);
    }
}
// 16-bit pixels rotated left by `bits` (1 to 15), in place.
inline void RowRotate16(uint16_t* p, size_t n, int bits) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m128i v = detail::Load(p + i);
        detail::Store(p + i, _mm_or_si128(_mm_slli_epi16(v, bits), _mm_srli_epi16(v, 16 - bits)));
    }
    for (; i < n; i++) p[i] = uint16_t(p[i] << bits | p[i] >> (16 - bits));
}
// The alpha of ARGB pixels made `alpha` (0..255).
inline void RowSetAlpha(uint32_t* p, size_t n, uint32_t alpha) {
    size_t i = 0;
    const uint32_t a = alpha << 24;
    const __m128i rgb = _mm_set1_epi32(0xFFFFFF), av = _mm_set1_epi32(int(a));
    for (; i + 4 <= n; i += 4) detail::Store(p + i, _mm_or_si128(_mm_and_si128(detail::Load(p + i), rgb), av));
    for (; i < n; i++) p[i] = (p[i] & 0xFFFFFF) | a;
}
// 32-bit words split into their halves (high: may be null), and joined again (high null: 0).
inline void RowSplit(const void* in, uint16_t* low, uint16_t* high, size_t n) {
    const auto* s = static_cast<const uint8_t*>(in);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m128i a = detail::Load(s + i * 4), b = detail::Load(s + i * 4 + 16);
        detail::Store(low + i, detail::PackLow(a, b));
        if (high) detail::Store(high + i, _mm_packs_epi32(_mm_srai_epi32(a, 16), _mm_srai_epi32(b, 16)));
    }
    for (uint32_t v; i < n; i++) {
        memcpy(&v, s + i * 4, 4);
        low[i] = uint16_t(v);
        if (high) high[i] = uint16_t(v >> 16);
    }
}
inline void RowJoin(const uint16_t* low, const uint16_t* high, void* out, size_t n) {
    auto* d = static_cast<uint8_t*>(out);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m128i l = detail::Load(low + i), h = high ? detail::Load(high + i) : _mm_setzero_si128();
        detail::Store(d + i * 4, _mm_unpacklo_epi16(l, h));
        detail::Store(d + i * 4 + 16, _mm_unpackhi_epi16(l, h));
    }
    for (; i < n; i++) {
        const uint32_t v = low[i] | uint32_t(high ? high[i] : 0) << 16;
        memcpy(d + i * 4, &v, 4);
    }
}

// ---------------------------------------------------------------- depth, and what changed

// Depths of 0..1 to Glide's 16-bit values (ScalarDepth16).
inline void RowDepth16(const float* in, uint16_t* out, size_t n) {
    size_t i = 0;
    const __m128 k = _mm_set1_ps(65536.0f), most = _mm_set1_ps(65535.0f), zero = _mm_setzero_ps();
    auto four = [&](size_t at) {  // (max gives its second operand for a NaN)
        return _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_loadu_ps(in + at), k), zero), most));
    };
    for (; i + 8 <= n; i += 8) detail::Store(out + i, detail::PackLow(four(i), four(i + 4)));
    for (; i < n; i++) out[i] = ScalarDepth16(in[i]);
}

// Which of four pixels have a byte in the mask that isn't 0: all of the pixel's 32 bits, or none.
inline __m128i Written4(const uint8_t* mask) {
    uint32_t m4;
    memcpy(&m4, mask, 4);
    const __m128i zero = _mm_setzero_si128();
    const __m128i m = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(m4)), zero), zero);
    return _mm_cmpgt_epi32(m, zero);
}

// How many bytes of a mask of 0s and 1s are 1.
inline size_t CountMask(const uint8_t* mask, size_t n) {
    size_t i = 0;
    __m128i sum = _mm_setzero_si128();
    for (; i + 16 <= n; i += 16) sum = _mm_add_epi64(sum, _mm_sad_epu8(detail::Load(mask + i), _mm_setzero_si128()));
    size_t count = size_t(_mm_cvtsi128_si32(sum)) + size_t(_mm_cvtsi128_si32(_mm_srli_si128(sum, 8)));
    for (; i < n; i++) count += mask[i];
    return count;
}

// The alphas of ARGB pixels.
inline void RowAlpha(const uint32_t* in, uint16_t* out, size_t n) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
        detail::Store(out + i, _mm_packs_epi32(_mm_srli_epi32(detail::Load(in + i), 24),
                                               _mm_srli_epi32(detail::Load(in + i + 4), 24)));
    for (; i < n; i++) out[i] = uint16_t(in[i] >> 24);
}

// The red, green and blue of each of n ARGB pixels put into `out`'s, whose alpha stays; with a mask, only
// of those whose byte isn't 0.
inline void RowPutRgb(const uint32_t* in, const uint8_t* mask, uint32_t* out, size_t n) {
    size_t i = 0;
    const __m128i rgb = _mm_set1_epi32(0xFFFFFF);
    for (; i + 4 <= n; i += 4) {
        const __m128i put = mask ? _mm_and_si128(rgb, Written4(mask + i)) : rgb;  // the bits of `out` that change
        detail::Store(out + i, _mm_or_si128(_mm_andnot_si128(put, detail::Load(out + i)),
                                            _mm_and_si128(put, detail::Load(in + i))));
    }
    for (; i < n; i++)
        if (!mask || mask[i]) out[i] = (out[i] & 0xFF000000u) | (in[i] & 0xFFFFFFu);
}

// For each of n pixels of `bytes` bytes (2 or 4), 1 in `mask` where a and b differ, else 0.
inline void RowDiffers(const void* a, const void* b, int bytes, uint8_t* mask, size_t n) {
    const auto* p = static_cast<const uint8_t*>(a);
    const auto* q = static_cast<const uint8_t*>(b);
    size_t i = 0;
    const __m128i one = _mm_set1_epi8(1);
    if (bytes == 2) {
        auto same = [&](size_t at) { return _mm_cmpeq_epi16(detail::Load(p + at), detail::Load(q + at)); };
        for (; i + 16 <= n; i += 16)
            detail::Store(mask + i, _mm_andnot_si128(_mm_packs_epi16(same(i * 2), same(i * 2 + 16)), one));
    } else {
        auto same = [&](size_t at) { return _mm_cmpeq_epi32(detail::Load(p + at), detail::Load(q + at)); };
        for (; i + 16 <= n; i += 16) {
            const __m128i lo = _mm_packs_epi32(same(i * 4), same(i * 4 + 16));
            const __m128i hi = _mm_packs_epi32(same(i * 4 + 32), same(i * 4 + 48));
            detail::Store(mask + i, _mm_andnot_si128(_mm_packs_epi16(lo, hi), one));
        }
    }
    for (; i < n; i++) mask[i] = memcmp(p + i * bytes, q + i * bytes, size_t(bytes)) != 0;
}

}  // namespace pix
}  // namespace gl2d9
