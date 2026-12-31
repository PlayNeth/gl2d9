// glidetest soak: what a long session does to a program's memory. Each case makes, uses and releases the
// same things over and over; after a quarter of its time (gl2d9's and Direct3D 9's own caches full by
// then), what the program has is noted at 12 points of the rest:
//   - the memory it has committed, the bytes in use on its heaps, and the address space gone (32 bits of
//     it: what runs out first);
//   - its handles, threads, and GDI and USER objects (Wine counts no GDI and USER ones);
//   - the objects alive on the Direct3D 9 devices (their references, through lossshim.dll).
// Something not given back grows with the rounds; a cache levels off. So the least of the last four points
// is held against the most of the first four: more than a little above it, and with the middle four
// between the two, is a leak. (As dd2d9's losstest soak.)
#include "glidetest.h"

#include <winternl.h>

#include <algorithm>
#include <vector>

namespace {

constexpr int kPoints = 12, kThird = kPoints / 3;

enum { kCommitted, kHeaps, kAddresses, kHandles, kThreads, kGdi, kUser, kLive, kMetrics };
struct Metric {
    const char* name;
    LONGLONG slack;  // growth from the first third to the last that is nobody's leak
};
// The KB of heap a round that makes a Direct3D 9 device may keep: Wine's own keeps some of each device
// released (1 KB with dd2d9's shaders and buffers).
constexpr LONGLONG kDeviceKb = 2;
// (A heap takes its memory a megabyte or so at a time.)
const Metric kMetric[kMetrics] = {{"committed KB", 1536}, {"heap KB in use", 64},   {"address space KB", 4096},
                                  {"handles", 6},         {"threads", 2},           {"GDI objects", 4},
                                  {"USER objects", 4},    {"Direct3D 9 objects", 8}};

struct Sample {
    LONGLONG v[kMetrics];
};

// The system's list of one kind (its size grown until it fits), or null.
const BYTE* SystemList(ULONG what, ULONG* size) {
    static const auto query = reinterpret_cast<LONG(WINAPI*)(ULONG, void*, ULONG, ULONG*)>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation")));
    static std::vector<BYTE> list(8 << 20);  // (kept: what is measured isn't changed by it)
    LONG status = -1;
    while (query && (status = query(what, list.data(), ULONG(list.size()), size)) == LONG(0xC0000004) &&
           list.size() < (256u << 20))
        list.resize(list.size() * 2);
    return status >= 0 ? list.data() : nullptr;
}

LONGLONG Threads() {
    ULONG size = 0;
    const BYTE* p = SystemList(5 /* SystemProcessInformation */, &size);
    while (p) {
        const auto* const e = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(p);
        if (DWORD_PTR(e->UniqueProcessId) == GetCurrentProcessId()) return LONGLONG(e->NumberOfThreads);
        p = e->NextEntryOffset ? p + e->NextEntryOffset : nullptr;
    }
    return 0;
}

// This process's handles, counted in the system's list of them: under Wine GetProcessHandleCount answers
// 0, and the process's entry the room its table has.
LONGLONG Handles() {
    struct Entry {  // SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX (32-bit)
        ULONG_PTR object, pid, handle;
        ULONG access;
        USHORT trace, type;
        ULONG attributes, reserved;
    };
    ULONG size = 0;
    const BYTE* const list = SystemList(64 /* SystemExtendedHandleInformation */, &size);
    if (!list) return 0;
    const ULONG_PTR n = *reinterpret_cast<const ULONG_PTR*>(list);
    const Entry* const e = reinterpret_cast<const Entry*>(list + 2 * sizeof(ULONG_PTR));
    LONGLONG mine = 0;
    for (ULONG_PTR i = 0; i < n; i++) mine += e[i].pid == GetCurrentProcessId();
    return mine;
}

LONGLONG HeapBytes() {
    HANDLE heaps[64];
    const DWORD n = std::min<DWORD>(GetProcessHeaps(64, heaps), 64);
    LONGLONG bytes = 0;
    for (DWORD i = 0; i < n; i++) {
        if (!HeapLock(heaps[i])) continue;
        PROCESS_HEAP_ENTRY e = {};
        while (HeapWalk(heaps[i], &e))
            if (e.wFlags & PROCESS_HEAP_ENTRY_BUSY) bytes += LONGLONG(e.cbData);
        HeapUnlock(heaps[i]);
    }
    return bytes;
}

Sample Take() {
    Sample s = {};
    MEMORY_BASIC_INFORMATION m;
    for (const BYTE* p = nullptr; VirtualQuery(p, &m, sizeof(m));) {
        if (m.State != MEM_FREE) s.v[kAddresses] += LONGLONG(m.RegionSize / 1024);
        if (m.State == MEM_COMMIT) s.v[kCommitted] += LONGLONG(m.RegionSize / 1024);
        const BYTE* const next = static_cast<const BYTE*>(m.BaseAddress) + m.RegionSize;
        if (next <= p) break;
        p = next;
    }
    s.v[kHeaps] = HeapBytes() / 1024;
    s.v[kHandles] = Handles();
    s.v[kThreads] = Threads();
    s.v[kGdi] = LONGLONG(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS));
    s.v[kUser] = LONGLONG(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS));
    s.v[kLive] = Live();
    return s;
}

// ---- the cases: a round of each

int g_round;
int g_errorLine;  // of the first call of the case that failed
void Ok(bool ok, int line = __builtin_LINE()) {
    if (!ok && !g_errorLine) g_errorLine = line;
}

void Frames() {
    // (The state's combinations go round: each has a shader of its own, kept.)
    Draw(kColours[g_round % 6]);
    Call("grAlphaTestFunction", g_round % 8), Call("grAlphaTestReferenceValue", 100);
    Call("grFogMode", g_round % 3);
    Iterated();
    for (int i = 0; i < 8; i++) Quad(float(i * 70), 300, 60, 60, Vtx(0, 0));
    Swap(0);
}

FxU32 RoundTexel(int, int x, int y) { return FxU32(x * y + g_round); }
void Textures() {
    static const int kFormats[] = {GR_TEXFMT_RGB_332, GR_TEXFMT_YIQ_422,   GR_TEXFMT_ALPHA_8,   GR_TEXFMT_P_8,
                                   GR_TEXFMT_RGB_565, GR_TEXFMT_ARGB_1555, GR_TEXFMT_ARGB_4444, GR_TEXFMT_AP_88};
    Base();
    Clear(0x202020);
    Textured();
    for (int i = 0; i < 12; i++) {
        const int log2 = Random(9), aspect = Random(7) - 3;
        Texture(0, log2, aspect, kFormats[Random(8)], Random(2) != 0, FxU32(Random(64)) * 0x2000, RoundTexel);
        GrVertex v[4];
        for (int c = 0; c < 4; c++) {
            v[c] = Vtx(0, 0);
            v[c].tmuvtx[0].sow = c & 1 ? 256.0f : 0.0f, v[c].tmuvtx[0].tow = c & 2 ? 256.0f : 0.0f;
        }
        Quad4(float(i % 4 * 100), float(i / 4 * 100), 90, 90, v);
    }
    Swap(0);
}

void Locks() {
    for (const int buffer : {GR_BUFFER_BACKBUFFER, GR_BUFFER_FRONTBUFFER, GR_BUFFER_AUXBUFFER})
        for (const int type : {GR_LFB_READ_ONLY, GR_LFB_WRITE_ONLY}) {
            static const int kModes[] = {GR_LFBWRITEMODE_565, GR_LFBWRITEMODE_1555, GR_LFBWRITEMODE_888,
                                         GR_LFBWRITEMODE_8888};
            const int mode = buffer == GR_BUFFER_AUXBUFFER ? GR_LFBWRITEMODE_ANY
                             : type == GR_LFB_READ_ONLY    ? 0
                                                           : kModes[g_round % 4];
            GrLfbInfo_t lock = {};
            lock.size = sizeof(lock);
            const bool got = Call("grLfbLock", type, buffer, mode, 0, FXFALSE, &lock) != 0;
            Ok(got);
            if (!got) continue;
            if (type == GR_LFB_WRITE_ONLY)
                for (int y = 0; y < 100; y++)
                    memset(static_cast<char*>(lock.lfbPtr) + FxU32(y) * lock.strideInBytes, g_round, 1000);
            Ok(Call("grLfbUnlock", type, buffer) != 0);
        }
    Frame(kColours[g_round % 6]);
}

void Opens() {
    Ok(OpenGame());
    for (int i = 0; i < 3; i++) Frame(kColours[i]);
    Close();
}

void Resolutions() {
    static const int kRes[] = {GR_RESOLUTION_640x480, GR_RESOLUTION_800x600, GR_RESOLUTION_512x384,
                               GR_RESOLUTION_1024x768};
    Close();
    Ok(OpenGame(kRes[g_round % 4]));
    for (int i = 0; i < 3; i++) Frame(kColours[i]);
}

void Sizes() {
    static const int kSizes[4][2] = {{300, 200}, {640, 480}, {900, 500}, {500, 600}};
    SetWindowPos(g_window, nullptr, 10, 10, kSizes[g_round % 4][0], kSizes[g_round % 4][1],
                 SWP_NOZORDER | SWP_NOACTIVATE);
    Pump();
    for (int i = 0; i < 2; i++) Frame(kColours[i]);
}

void Lost() {
    Lose(0);
    Lose(1);
    Frame(kColours[0]);
    Lose(2);
    const auto back = [] { return g_ex ? Count().devicesMade : Count().resets; };
    for (const double start = Now(); !back() && Now() - start < 5;) Pump(), Frame(kColours[1]), Sleep(1);
    Ok(back() == 1);
    Frame(kColours[2]);
}

// A case's rounds for `seconds`, then its verdict.
// (`varies`: KB its caches go up and down by, random textures'.)
void Soak(const char* name, void (*round)(), bool open, bool devices, int varies, int seconds) {
    g_errorLine = g_round = 0;
    Seed(1);
    if (open && !OpenGame()) {
        Check(false, "soak: %s: Glide opened", name);
        return;
    }
    static Sample s[kPoints];
    int rounds[kPoints] = {};
    const double start = Now();
    // (Resolutions and sizes go round in fours: each point is after a fourth.)
    for (int p = 0; p < kPoints; p++) {
        const double until = start + seconds * 0.25 + seconds * 0.75 * (p + 1) / kPoints;
        const int least = g_round + (p ? 4 : 16);
        while (Now() < until || g_round < least || g_round % 4) {
            Pump();
            round();
            g_round++;
        }
        s[p] = Take();
        rounds[p] = g_round;
    }
    Close();
    Check(!g_errorLine, "soak: %s: %d rounds, every call answered (line %d)", name, g_round, g_errorLine);
    for (int m = 0; m < kMetrics; m++) {
        if ((m == kHandles || m == kThreads) && !s[0].v[m]) {
            P("SKIP soak: %s: %s: the system doesn't say\n", name, kMetric[m].name);
            continue;
        }
        LONGLONG least[3], most[3];
        for (int t = 0; t < 3; t++) {
            least[t] = most[t] = s[t * kThird].v[m];
            for (int i = 1; i < kThird; i++) {
                least[t] = std::min(least[t], s[t * kThird + i].v[m]);
                most[t] = std::max(most[t], s[t * kThird + i].v[m]);
            }
        }
        const LONGLONG kept =
            m != kCommitted && m != kHeaps ? 0 : varies + (devices ? kDeviceKb * (rounds[kPoints - 1] - rounds[0]) : 0);
        const bool leak = least[2] > most[0] + kMetric[m].slack + kept && most[1] > most[0] && most[2] > most[1];
        char points[kPoints * 21 + 1] = "";
        size_t used = 0;
        for (const Sample& p : s) used += size_t(snprintf(points + used, sizeof(points) - used, " %ld", long(p.v[m])));
        Check(!leak, "soak: %s: %s from round %d to %d:%s", name, kMetric[m].name, rounds[0], rounds[kPoints - 1],
              points);
    }
}

}  // namespace

void RunSoak(int seconds, const char* only) {
    g_window = MakeWindow();
    // (Glide opened first: it loads the Direct3D 9 gl2d9 uses.)
    if (!Check(OpenGame(), "soak: Glide opened")) return;
    Frame(0);
    const bool shim = Shim();
    Close();
    if (!shim)
        P("SKIP soak: lossshim.dll isn't the d3d9.dll in use: no lost devices, no count of Direct3D 9's objects\n");
    static const struct {
        const char* name;
        void (*round)();
        bool open, devices, shim,
            locks;  // runs with Glide open; makes a device a round; needs lossshim.dll; 2.1 has none
    } kCases[] = {{"frames", Frames, true, false, false, false},
                  {"textures", Textures, true, false, false, false},
                  {"locks", Locks, true, false, false, true},
                  {"Glide opened and closed", Opens, false, true, false, false},
                  {"resolutions", Resolutions, true, true, false, false},
                  {"sizes", Sizes, true, false, false, false},
                  {"lost devices", Lost, true, true, true, false}};
    for (const auto& c : kCases)
        if (!strncmp(c.name, only, strlen(only)) && (shim || !c.shim) && !(c.locks && g_glide == 21))
            Soak(c.name, c.round, c.open, c.devices, c.round == Textures ? 8192 : 0, seconds);
    DestroyWindow(g_window);
}
