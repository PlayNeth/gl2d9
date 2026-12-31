// See lfb.h. The memory a lock gives is gl2d9's own, the same for reading and writing (as
// the Voodoo's one address range): a read lock fills it with the buffer as 16-bit pixels, a
// write lock with the buffer in the write mode's format and keeps a copy; at the write
// unlock the pixels that differ from the copy are the ones written. A read lock and a write lock in a
// 32-bit mode held together have memory each (the rows are laid out differently: shared, the read lock's
// 16-bit fill wrote over the game's 32-bit pixels, and the other way round).
// A limit of this: a pixel written with the value it already had is not seen. Without the
// pixel pipeline that changes nothing; with it, that pixel is not blended, fogged or given the
// constant depth, as the Voodoo would.
#include "lfb.h"

#include <algorithm>

#include "lfbformat.h"
#include "pixconv.h"
#include "render.h"

namespace gl2d9 {

namespace {

// The frame buffer rows a lock gives (gc->fbStride): the Voodoo's 1024 pixels, and 2048 for
// the wider modes of Glide 3 (1280 and up), whose rows 1024 can't hold: written at a 2048-byte
// stride, each 1600-pixel row ran into the next one (NFS Porsche Unleashed's loading screens
// at 1600x1200 came out in pieces).
int StridePixels() { return g_board.screenW > 1024 ? 2048 : 1024; }

struct LfbState {
    struct {
        FxU8* at = nullptr;  // rows of StridePixels(), of 2 or of 4 bytes each
        size_t size = 0;
    } mem[2];                               // the second for two locks that can't share the first
    int readMem = 0, writeMem = 0;          // which of them a lock has
    int readBuffer = -1, writeBuffer = -1;  // locked buffers (-1: none)
    GrOriginLocation_t readOrigin = GR_ORIGIN_UPPER_LEFT, writeOrigin = GR_ORIGIN_UPPER_LEFT;
    GrLfbWriteMode_t writeMode = GR_LFBWRITEMODE_565;
    bool pipeline = false;
    std::vector<FxU8> snapshot;  // the write lock's memory as filled
    std::vector<FxU32> pixels;   // scratch: pixels to write,
    std::vector<FxU16> aux;      // the aux buffer's,
    std::vector<FxU8> mask;      // and which of them
};
LfbState g_l;

// Memory for the frame, large enough for 32-bit pixels, kept from lock to lock.
FxU8* Memory(int which) {
    auto& m = g_l.mem[which];
    const size_t need = size_t(StridePixels()) * 4 * size_t(std::max(g_board.screenH, 1) + 1);
    if (m.at && m.size >= need) return m.at;
    if (m.at) VirtualFree(m.at, 0, MEM_RELEASE);
    m.at = static_cast<FxU8*>(VirtualAlloc(nullptr, need, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    m.size = m.at ? need : 0;
    return m.at;
}
FxU8* WriteMem() { return g_l.mem[g_l.writeMem].at; }

int Lanes() { return int((St().r.lfbMode & SST_LFB_RGBALANES) >> SST_LFB_RGBALANES_SHIFT); }

FxU32 ConstantAlpha() { return St().lfbConstantAlpha & 0xFF; }

bool IsColorBuffer(int buffer) { return buffer == GR_BUFFER_FRONTBUFFER || buffer == GR_BUFFER_BACKBUFFER; }

// The pixel i of a row of `bytes`-byte pixels (2 or 4).
inline FxU32 Pixel(const FxU8* row, int i, int bytes) {
    if (bytes == 2) {
        FxU16 v;
        memcpy(&v, row + size_t(i) * 2, 2);
        return v;
    }
    FxU32 v;
    memcpy(&v, row + size_t(i) * 4, 4);
    return v;
}

// The write lock's changes to its buffer.
void Commit() {
    FxU8* const mem = WriteMem();
    if (g_l.writeBuffer < 0 || !mem || g_l.snapshot.empty()) return;
    const int W = g_board.screenW, H = g_board.screenH;
    const int bytes = PixelBytes(g_l.writeMode);
    const size_t stride = size_t(StridePixels()) * bytes;
    // The rectangle of changed pixels.
    int x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (int y = 0; y < H; y++) {
        const FxU8* a = mem + size_t(y) * stride;
        const FxU8* b = g_l.snapshot.data() + size_t(y) * stride;
        if (memcmp(a, b, size_t(W) * bytes) == 0) continue;
        int first = 0, last = W - 1;
        while (Pixel(a, first, bytes) == Pixel(b, first, bytes)) first++;
        while (Pixel(a, last, bytes) == Pixel(b, last, bytes)) last--;
        x0 = std::min(x0, first), x1 = std::max(x1, last);
        y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    GL_TRACE("lfb commit: buffer %d, changed %d,%d-%d,%d", g_l.writeBuffer, x0, y0, x1, y1);
    if (x1 < 0) return;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    const bool color = IsColorBuffer(g_l.writeBuffer);
    const bool depth = !color || HasDepth(g_l.writeMode);
    g_l.pixels.resize(color ? size_t(w) * h : 0);
    g_l.aux.resize(depth ? size_t(w) * h : 0);
    g_l.mask.resize(size_t(w) * h);
    const int lanes = Lanes();
    const bool flip = g_l.writeOrigin == GR_ORIGIN_LOWER_LEFT;
    for (int j = 0; j < h; j++) {
        const size_t at = size_t(y0 + j) * stride + size_t(x0) * bytes;
        // A lower-left origin: the memory's first row is the screen's bottom one.
        const size_t k = size_t(flip ? h - 1 - j : j) * w;
        // (Pixels that didn't change are converted too: the mask leaves them out.)
        if (color)
            RowToArgb(g_l.writeMode, lanes, ConstantAlpha(), mem + at, &g_l.pixels[k], depth ? &g_l.aux[k] : nullptr,
                      size_t(w));
        else memcpy(&g_l.aux[k], mem + at, size_t(w) * 2);
        pix::RowDiffers(mem + at, g_l.snapshot.data() + at, bytes, &g_l.mask[k], size_t(w));
    }
    const int sy = flip ? H - 1 - y1 : y0;
    RenderWritePixels(g_l.writeBuffer, x0, sy, w, h, color ? g_l.pixels.data() : nullptr,
                      depth ? g_l.aux.data() : nullptr, g_l.mask.data(), g_l.pipeline);
    // Written now: compared from here on with what the memory holds (else a later commit, at
    // a read, a region call, the swap or the unlock, wrote the same pixels again, over what
    // was drawn meanwhile, and blended or stippled them twice).
    for (int y = y0; y <= y1; y++)
        memcpy(g_l.snapshot.data() + size_t(y) * stride + size_t(x0) * bytes,
               mem + size_t(y) * stride + size_t(x0) * bytes, size_t(w) * bytes);
}

// The write lock's memory filled from its buffer, and the copy it is compared with.
void FillForWrite() {
    const int W = g_board.screenW, H = g_board.screenH;
    const int bytes = PixelBytes(g_l.writeMode);
    const size_t stride = size_t(StridePixels()) * bytes;
    FxU8* const mem = WriteMem();
    const bool flip = g_l.writeOrigin == GR_ORIGIN_LOWER_LEFT;
    const bool color = IsColorBuffer(g_l.writeBuffer);
    // (The depth first: reading the alpha buffer reads a color buffer too, and either's pixels last
    // only until the next read.)
    const FxU16* aux = !color || HasDepth(g_l.writeMode) ? RenderReadAux() : nullptr;
    const FxU32* argb = color ? RenderReadBuffer(g_l.writeBuffer) : nullptr;
    const int lanes = Lanes();
    for (int y = 0; y < H; y++) {
        const size_t from = size_t(flip ? H - 1 - y : y) * W;
        FxU8* row = mem + size_t(y) * stride;
        if (argb) {
            RowFromArgb(g_l.writeMode, lanes, argb + from, aux ? aux + from : nullptr, row, size_t(W));
        } else if (!color && aux) {
            memcpy(row, aux + from, size_t(W) * 2);
        } else {
            memset(row, 0, size_t(W) * bytes);
        }
    }
    g_l.snapshot.assign(mem, mem + stride * H);
}

}  // namespace

FxBool LfbLock(GrLock_t type, GrBuffer_t buffer, GrLfbWriteMode_t writeMode, GrOriginLocation_t origin,
               FxBool pixelPipeline, GrLfbInfo_t* info) {
    if (!g_board.open || !info || !RenderReady()) return FXFALSE;
    type &= ~GR_LFB_NOIDLE;
    // 3dfx's grLfbLock takes every origin but upper-left, GR_ORIGIN_ANY too, as lower-left
    // (it sets the Y origin bit for any nonzero value).
    origin = origin == GR_ORIGIN_UPPER_LEFT ? GR_ORIGIN_UPPER_LEFT : GR_ORIGIN_LOWER_LEFT;
    if (type == GR_LFB_READ_ONLY) {
        if (g_l.readBuffer >= 0) return FXFALSE;
        if (!IsColorBuffer(buffer) && buffer != GR_BUFFER_AUXBUFFER) return FXFALSE;
        // Beside a write lock of 16-bit pixels: the same memory.
        const bool shared = g_l.writeBuffer >= 0 && PixelBytes(g_l.writeMode) == 2;
        const int which = g_l.writeBuffer < 0 ? 0 : shared ? g_l.writeMem : 1 - g_l.writeMem;
        if (!Memory(which)) return FXFALSE;
        // What a write lock changed so far is in the buffer first.
        Commit();
        const int W = g_board.screenW, H = g_board.screenH;
        const size_t stride = size_t(StridePixels()) * 2;
        FxU16* m = reinterpret_cast<FxU16*>(g_l.mem[which].at);
        const FxU32* argb = IsColorBuffer(buffer) ? RenderReadBuffer(buffer) : nullptr;
        const FxU16* aux = IsColorBuffer(buffer) ? nullptr : RenderReadAux();
        for (int y = 0; y < H; y++) {
            const size_t from = size_t(origin == GR_ORIGIN_LOWER_LEFT ? H - 1 - y : y) * W;
            FxU16* row = m + size_t(y) * StridePixels();
            if (argb) pix::RowTo565(argb + from, row, size_t(W));
            else if (aux) memcpy(row, aux + from, size_t(W) * 2);
            else memset(row, 0, size_t(W) * 2);
        }
        // (The read fill becomes what the write lock compares with.)
        if (shared) g_l.snapshot.assign(g_l.mem[which].at, g_l.mem[which].at + stride * H);
        g_l.readMem = which;
        g_l.readBuffer = buffer;
        g_l.readOrigin = origin;
        info->strideInBytes = StridePixels() * 2;
        info->origin = origin;
        info->lfbPtr = g_l.mem[which].at;
        St().r.lfbMode = (St().r.lfbMode & ~SST_LFB_YORIGIN) | (origin ? SST_LFB_YORIGIN : 0);
        return FXTRUE;
    }
    if (type != GR_LFB_WRITE_ONLY || g_l.writeBuffer >= 0) return FXFALSE;
    if (writeMode == GR_LFBWRITEMODE_ANY)
        writeMode = buffer == GR_BUFFER_AUXBUFFER ? GR_LFBWRITEMODE_ZA16 : GR_LFBWRITEMODE_565;
    switch (writeMode) {
    case GR_LFBWRITEMODE_565:
    case GR_LFBWRITEMODE_555:
    case GR_LFBWRITEMODE_1555:
    case GR_LFBWRITEMODE_888:
    case GR_LFBWRITEMODE_8888:
    case GR_LFBWRITEMODE_565_DEPTH:
    case GR_LFBWRITEMODE_555_DEPTH:
    case GR_LFBWRITEMODE_1555_DEPTH:
    case GR_LFBWRITEMODE_ZA16: break;
    default: return FXFALSE;
    }
    if (IsColorBuffer(buffer) ? writeMode == GR_LFBWRITEMODE_ZA16
                              : (buffer != GR_BUFFER_AUXBUFFER || writeMode != GR_LFBWRITEMODE_ZA16))
        return FXFALSE;
    // Beside a read lock 16-bit pixels share its memory.
    const bool shared = g_l.readBuffer >= 0 && PixelBytes(writeMode) == 2;
    const int which = g_l.readBuffer < 0 ? 0 : shared ? g_l.readMem : 1 - g_l.readMem;
    if (!Memory(which)) return FXFALSE;
    g_l.writeMem = which;
    g_l.writeBuffer = buffer;
    g_l.writeMode = writeMode;
    g_l.writeOrigin = origin;
    g_l.pipeline = pixelPipeline != FXFALSE;
    try {
        if (shared) {
            // The memory already holds the 16-bit pixels the game may be changing in place (as one
            // address range). Compared with what it holds now.
            const size_t n = size_t(StridePixels()) * 2 * g_board.screenH;
            g_l.snapshot.assign(WriteMem(), WriteMem() + n);
        } else {
            FillForWrite();
        }
    } catch (...) {
        g_l.writeBuffer = -1;  // (not locked: the call fails, CallFailed, and the next can lock)
        throw;
    }
    FxU32 m = St().r.lfbMode & ~(SST_LFB_FORMAT | SST_LFB_YORIGIN | SST_LFB_ENPIXPIPE);
    m |= FxU32(writeMode) << SST_LFB_FORMAT_SHIFT;
    if (origin) m |= SST_LFB_YORIGIN;
    if (pixelPipeline) m |= SST_LFB_ENPIXPIPE;
    St().r.lfbMode = m;
    info->strideInBytes = FxU32(StridePixels() * PixelBytes(writeMode));
    info->origin = origin;
    info->lfbPtr = WriteMem();
    info->writeMode = writeMode;
    return FXTRUE;
}

FxBool LfbUnlock(GrLock_t type, GrBuffer_t buffer) {
    type &= ~GR_LFB_NOIDLE;
    if (type == GR_LFB_READ_ONLY) {
        if (g_l.readBuffer < 0 || g_l.readBuffer != buffer) return FXFALSE;
        g_l.readBuffer = -1;
        return FXTRUE;
    }
    if (type != GR_LFB_WRITE_ONLY || g_l.writeBuffer < 0 || g_l.writeBuffer != buffer) return FXFALSE;
    // Unlocked whatever happens: a commit that fails (memory run out, CallFailed) loses this
    // lock's writes, but left locked, every later write lock was refused (the game unlocks once).
    struct Unlock {
        ~Unlock() {
            g_l.writeBuffer = -1;
            g_l.snapshot.clear();
        }
    } unlock;
    Commit();
    return FXTRUE;
}

void LfbBeforeSwap() {
    if (g_l.writeBuffer < 0) return;
    // Still locked over the swap: its changes shown, and compared from here on with what
    // the memory holds now (the buffers moved: the memory still holds the old one's).
    Commit();  // (which brings the copy up to date)
}

void LfbReset() {
    g_l.readBuffer = g_l.writeBuffer = -1;
    g_l.snapshot.clear();
}

void LfbWriteColorFormat(GrColorFormat_t format) {
    St().r.lfbMode = (St().r.lfbMode & ~SST_LFB_RGBALANES) | ((FxU32(format) & 3) << SST_LFB_RGBALANES_SHIFT);
}

FxBool LfbReadRegion(GrBuffer_t src, FxU32 x, FxU32 y, FxU32 w, FxU32 h, FxU32 dstStride, void* dst) {
    if (!g_board.open || !dst || !RenderReady()) return FXFALSE;
    const FxU32 W = FxU32(g_board.screenW), H = FxU32(g_board.screenH);
    if (x >= W || y >= H) return FXFALSE;
    w = std::min(w, W - x);
    h = std::min(h, H - y);
    Commit();
    const FxU32* argb = IsColorBuffer(src) ? RenderReadBuffer(src) : nullptr;
    const FxU16* aux = IsColorBuffer(src) ? nullptr : RenderReadAux();
    if (!argb && !aux) return FXFALSE;
    for (FxU32 j = 0; j < h; j++) {
        FxU16* row = reinterpret_cast<FxU16*>(static_cast<FxU8*>(dst) + size_t(j) * dstStride);
        const size_t from = size_t(y + j) * W + x;
        if (argb) pix::RowTo565(argb + from, row, w);
        else memcpy(row, aux + from, size_t(w) * 2);
    }
    return FXTRUE;
}

FxBool LfbWriteRegion(GrBuffer_t dst, FxU32 x, FxU32 y, GrLfbSrcFmt_t format, FxU32 w, FxU32 h, FxBool pixelPipeline,
                      FxI32 srcStride, const void* src) {
    if (!g_board.open || !src || !RenderReady()) return FXFALSE;
    const bool color = IsColorBuffer(dst);
    if (!color && dst != GR_BUFFER_AUXBUFFER) return FXFALSE;
    if (!color && format != GR_LFBWRITEMODE_ZA16) return FXFALSE;
    std::vector<FxU16> unpacked;
    if (format == GR_LFB_SRC_FMT_RLE16) {
        // guEncodeRLE16's runs (count << 16 | 565 color, the image as one row), unpacked to
        // 565. (3dfx's own grLfbWriteRegion fails these: "needs to be implemented".)
        if (!color || w > 4096 || h > 4096) return FXFALSE;  // (w * h as given, before the clip)
        unpacked.assign(size_t(w) * h, 0);
        const FxU32* run = static_cast<const FxU32*>(src);
        for (size_t at = 0; at < unpacked.size(); run++) {
            const size_t n = std::min<size_t>(*run >> 16, unpacked.size() - at);
            if (!n) break;  // (a zero count: the data ends)
            std::fill_n(unpacked.begin() + ptrdiff_t(at), n, FxU16(*run));
            at += n;
        }
        src = unpacked.data();
        srcStride = FxI32(w * 2);
        format = GR_LFBWRITEMODE_565;
    }
    // The source formats a colour buffer takes (3dfx's refuses the others: written, they
    // came out black).
    if (color) {
        switch (format) {
        case GR_LFBWRITEMODE_565:
        case GR_LFBWRITEMODE_555:
        case GR_LFBWRITEMODE_1555:
        case GR_LFBWRITEMODE_888:
        case GR_LFBWRITEMODE_8888:
        case GR_LFBWRITEMODE_565_DEPTH:
        case GR_LFBWRITEMODE_555_DEPTH:
        case GR_LFBWRITEMODE_1555_DEPTH: break;
        default: return FXFALSE;
        }
    }
    const FxU32 W = FxU32(g_board.screenW), H = FxU32(g_board.screenH);
    if (x >= W || y >= H || !w || !h) return FXTRUE;
    const FxU32 cw = std::min(w, W - x), ch = std::min(h, H - y);
    const int lanes = Lanes();
    const bool depth = !color || HasDepth(int(format));
    Commit();
    g_l.pixels.resize(color ? size_t(cw) * ch : 0);
    g_l.aux.resize(depth ? size_t(cw) * ch : 0);
    for (FxU32 j = 0; j < ch; j++) {
        const FxU8* row = static_cast<const FxU8*>(src) + ptrdiff_t(j) * srcStride;
        const size_t k = size_t(j) * cw;
        if (color)
            RowToArgb(int(format), lanes, ConstantAlpha(), row, &g_l.pixels[k], depth ? &g_l.aux[k] : nullptr, cw);
        else memcpy(&g_l.aux[k], row, size_t(cw) * 2);
    }
    RenderWritePixels(dst, int(x), int(y), int(cw), int(ch), color ? g_l.pixels.data() : nullptr,
                      depth ? g_l.aux.data() : nullptr, nullptr, pixelPipeline != FXFALSE);
    return FXTRUE;
}

}  // namespace gl2d9
