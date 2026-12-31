// The renderer's textures: decoded from the emulated texture memory as the TMUs point at it,
// cached, and held to a budget.
#include "renderint.h"

#include <algorithm>

#include "texmem.h"

namespace gl2d9 {

bool KeptTexture::Make(int w, int h, int levels) {
    auto make = [&](D3DPOOL pool, IDirect3DTexture9** t) {
        if (SUCCEEDED(g_r.dev->CreateTexture(w, h, levels, 0, D3DFMT_A8R8G8B8, pool, t, nullptr))) return true;
        *t = nullptr;
        return false;
    };
    if (!make(g_r.ex ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, &tex)) return false;
    if (g_r.ex && !make(D3DPOOL_SYSTEMMEM, &written)) Release();
    return tex != nullptr;
}

bool KeptTexture::Send() const { return !written || SUCCEEDED(g_r.dev->UpdateTexture(written, tex)); }

void KeptTexture::Release() {
    gl2d9::Release(tex);
    gl2d9::Release(written);
}

void ReleaseTextures() {
    for (auto& e : g_r.textures) e.second.tex.Release();
    g_r.textures.clear();
    for (auto& s : g_r.spares) s.tex.Release();
    g_r.spares.clear();
    g_r.textureBytes = 0;
}

namespace {

constexpr size_t kMaxSpares = 64;

void DropTexture(std::unordered_map<TexKey, TexEntry, TexKeyHash>::iterator it) {
    TexEntry& e = it->second;
    if (e.tex) {
        if (g_r.spares.size() < kMaxSpares) {
            g_r.spares.push_back({e.tex, e.w, e.h, e.levels, e.bytes});  // (still counted)
            g_r.textures.erase(it);
            return;
        }
        e.tex.Release();
    }
    g_r.textureBytes -= std::min(g_r.textureBytes, e.bytes);
    g_r.textures.erase(it);
}

}  // namespace

void DropSpares() {
    for (SpareTex& sp : g_r.spares) {
        sp.tex.Release();
        g_r.textureBytes -= std::min(g_r.textureBytes, sp.bytes);
    }
    g_r.spares.clear();
}

void TrimTextures(unsigned maxAge, size_t budget) {
    for (auto it = g_r.textures.begin(); it != g_r.textures.end();) {
        auto next = std::next(it);
        if (g_r.frame - it->second.lastUse > maxAge) DropTexture(it);
        it = next;
    }
    if (g_r.textureBytes <= budget) return;
    // Over budget still: the spares first (nothing uses them), then the least recently used,
    // down to three quarters of it. Once a frame at most: textures all in use this frame
    // can't go, and trying again for each new one sorted them all each time (a stutter
    // growing with the cache: Unreal's light maps, new at new addresses).
    if (g_r.trimFrame == g_r.frame) return;
    g_r.trimFrame = g_r.frame;
    DropSpares();
    if (g_r.textureBytes <= budget / 4 * 3) return;
    GL_STUB("texture budget reached: least recently used textures dropped");
    std::vector<std::pair<unsigned, TexKey>> byAge;
    byAge.reserve(g_r.textures.size());
    for (auto& e : g_r.textures) byAge.push_back({e.second.lastUse, e.first});
    std::sort(byAge.begin(), byAge.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& a : byAge) {
        if (g_r.textureBytes <= budget / 4 * 3 || a.first == g_r.frame) break;
        auto it = g_r.textures.find(a.second);
        if (it != g_r.textures.end()) DropTexture(it);
    }
}

// A texture as a TMU's registers point at it, decoded from the texture memory when new or
// written since.
IDirect3DTexture9* BindTexture(int tmu) {
    TexDesc d;
    const TmuRegs& tr = St().r.tmu[tmu];
    if (!DescribeTexture(tmu, tr, &d)) return nullptr;
    TexKey key = {tmu, d.format, d.lodMin, d.lodMax, d.aspect, {d.base, ~0u, ~0u, ~0u}, d.tsplit, d.odd, d.tableHash};
    if (d.multibase) memcpy(key.base, d.bases, sizeof(key.base));
    const unsigned gen = SpanGeneration(tmu, d.spanStart, d.spanEnd);
    auto found = g_r.textures.find(key);
    if (found == g_r.textures.end()) {
        if (g_r.textureBytes > kTextureBudget) TrimTextures(~0u, kTextureBudget);
        found = g_r.textures.emplace(key, TexEntry{}).first;
    }
    TexEntry& e = found->second;
    e.lastUse = g_r.frame;
    if (e.current && e.gen == gen) return e.tex.tex;
    // Written since (a 4 KB page of it, maybe only by a texture beside it): decoded again
    // only if its own bytes changed.
    const TexMemory& mem = g_texMem[tmu];
    const FxU32 end = std::min<FxU32>(d.spanEnd, FxU32(mem.bytes.size()));
    const FxU8* src = mem.bytes.data() + d.spanStart;
    const size_t srcLen = end > d.spanStart ? end - d.spanStart : 0;
    if (e.current && e.spanStart == d.spanStart && e.source.size() == srcLen &&
        memcmp(e.source.data(), src, srcLen) == 0) {
        e.gen = gen;
        return e.tex.tex;
    }
    const int levels = d.lodMax - d.lodMin + 1;
    if (!e.tex) {
        for (size_t i = 0; i < g_r.spares.size(); i++) {
            const SpareTex& sp = g_r.spares[i];
            if (sp.w == d.width && sp.h == d.height && sp.levels == levels) {
                e.tex = sp.tex;
                g_r.textureBytes -= std::min(g_r.textureBytes, sp.bytes);  // (counted again below)
                g_r.spares[i] = g_r.spares.back();
                g_r.spares.pop_back();
                break;
            }
        }
        if (!e.tex && !e.tex.Make(d.width, d.height, levels)) return nullptr;
        e.w = d.width, e.h = d.height, e.levels = levels;
        e.bytes = size_t(d.width) * d.height * 4 * 4 / 3 * 2;  // the mipmaps, twice (in system memory too)
        g_r.textureBytes += e.bytes;
    }
    // What it was decoded from, kept once it is (a decode cut short by a failed allocation,
    // CallFailed, or not brought to the GPU, is done again at the next use rather than taken as
    // current).
    auto decoded = [&] {
        e.source.assign(src, src + srcLen);
        e.spanStart = d.spanStart;
        e.gen = gen;
        e.current = e.tex.Send();
        return e.tex.tex;
    };
    e.current = false;
    IDirect3DTexture9* const to = e.tex.Written();
    if (!d.tsplit) {  // decoded straight into the texture
        for (int i = 0; i < levels; i++) {
            D3DLOCKED_RECT lr;
            if (FAILED(to->LockRect(i, &lr, nullptr, 0))) continue;
            DecodeLevel(d, d.lodMin + i, static_cast<FxU32*>(lr.pBits), lr.Pitch / 4);
            to->UnlockRect(i);
        }
        return decoded();
    }
    // Split (two-TMU trilinear): the TMU's memory holds the levels of one parity only, and the
    // others were never written there. For a level it lacks the Voodoo takes the next smaller
    // one (MAME's lodmask), and so does the shader (SPLIT_LEVELS): only the smallest, which has none
    // below it in the range, is needed, the one above shrunk. (A lone level of the other parity: the
    // next smaller one decoded, as the Voodoo reads it.)
    auto held = [&](int lod) { return ((lod & 1) != 0) == d.odd; };
    for (int i = 0; i < levels; i++) {
        const int lod = d.lodMin + i;
        if (!held(lod) && i + 1 < levels) continue;
        D3DLOCKED_RECT lr;
        if (FAILED(to->LockRect(i, &lr, nullptr, 0))) continue;
        FxU32* const out = static_cast<FxU32*>(lr.pBits);
        if (held(lod)) {
            DecodeLevel(d, lod, out, lr.Pitch / 4);
        } else {  // (each texel the nearest one of the level taken)
            const int from = i > 0 ? lod - 1 : std::min(lod + 1, int(GR_LOD_1));
            int w, h, sw, sh;
            LevelSize(lod, d.aspect, &w, &h);
            LevelSize(from, d.aspect, &sw, &sh);
            std::vector<FxU32> px(size_t(sw) * sh);
            DecodeLevel(d, from, px.data(), sw);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    out[size_t(y) * (lr.Pitch / 4) + x] = px[size_t(y * sh / h) * sw + x * sw / w];
        }
        to->UnlockRect(i);
    }
    return decoded();
}

void RenderTexturesChanged() {
    RenderFlush();
    g_r.batchState = false;
}

void RenderRecover() {
    g_r.batch.clear();
    g_r.stipRows.clear();
    g_r.batchState = false;
    if (!g_r.dev) return;
    DropSpares();
    g_r.trimFrame = ~0u;  // (enforced now, whatever the frame)
    TrimTextures(60, kTextureBudget / 2);
}

}  // namespace gl2d9
