// cpus= (dd2d9's): the processors the game's threads run on.
//
// A machine of the time had one processor, but the game had it to itself: the sound was mixed
// in the kernel and the picture drawn by the card. Today the sound mixer, Direct3D 9 (DXVK's
// or wined3d's threads, the display driver's) and a recorder's capture are threads of the
// game's process too, and pinned with the game they take its one processor from it and from
// each other (sound that crackles, frames that wait). So each thread is pinned, not the
// process: one that starts in one of those modules is left on any processor, every other
// (the game's own, and Windows' that call it back: winmm's timers and wave callbacks) runs on
// cpus= processors. A thread that starts somewhere not recognised is pinned.
//
// The game's affinity calls (GetProcessAffinityMask and the rest) aren't answered for it: they
// see the machine as it is (dd2d9 translates them; a Glide game of the time doesn't ask).
#include "common.h"

#include <tlhelp32.h>

#include <algorithm>
#include <cwchar>
#include <vector>

namespace gl2d9 {

namespace {

DWORD_PTR g_affinity;     // the game's threads' processors (0: cpus= not applied)
DWORD_PTR g_processMask;  // the process's own, which the threads go back to (UndoCpusIfUnused)
volatile LONG g_pinning;  // new threads pinned as they start (DllMain's DLL_THREAD_ATTACH)

// Set in the process's environment once any of gl2d9's DLLs opens a board: a game may load
// glide2x.dll and glide3x.dll both, and one freed mustn't undo cpus= under the other.
const wchar_t kGlideUsed[] = L"GL2D9_GLIDE_USED";

// (ddraw.dll: a DirectDraw wrapper's own threads, dd2d9's presenter or DDrawCompat's; Windows'
// own ddraw.dll starts none.)
const wchar_t* const kHelperModules[] = {L"d3d9.dll",          L"wined3d.dll",   L"winevulkan.dll", L"dxgi.dll",
                                         L"vulkan-1.dll",      L"opengl32.dll",  L"dsound.dll",     L"mmdevapi.dll",
                                         L"audioses.dll",      L"winepulse.drv", L"winealsa.drv",   L"wineoss.drv",
                                         L"winecoreaudio.drv", L"ddraw.dll"};
// Display drivers' user-mode parts and recorders' capture hooks, by how their names begin.
const wchar_t* const kHelperPrefixes[] = {L"nvd3dum", L"nvwgf2um", L"nvoglv",       L"atiumd", L"aticfx",
                                          L"atidxx",  L"amdxx",    L"amdxc",        L"atio",   L"igdumd",
                                          L"igd10",   L"ig9icd",   L"graphics-hook"};

// A thread starting at `start` is one of the helpers' (see above). Asked of the module each
// time, not remembered: a thread starts seldom, and an address means another module once
// the first is unloaded.
bool HelperThread(const void* start) {
    HMODULE m = nullptr;
    constexpr DWORD kFlags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(kFlags, static_cast<LPCWSTR>(start), &m) || !m)
        return false;  // not in a module: the game's
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(m, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    bool helper = false;
    for (const wchar_t* h : kHelperModules) helper |= !_wcsicmp(name, h);
    for (const wchar_t* h : kHelperPrefixes) helper |= !_wcsnicmp(name, h, wcslen(h));
    if (!helper) return false;
    // The log names each module once (by where it is loaded: twice at worst).
    static HMODULE logged[16];
    static SRWLOCK lock = SRWLOCK_INIT;
    bool first = true;
    AcquireSRWLockExclusive(&lock);
    for (HMODULE l : logged) first &= l != m;
    if (first) {
        static size_t next;
        logged[next++ % 16] = m;
    }
    ReleaseSRWLockExclusive(&lock);
    if (first) GL_LOG("cpus: %ls's threads run on any processor", name);
    return true;
}

// The thread on the game's processors, unless it is a helper's.
void PinThread(HANDLE thread, DWORD id) {
    using NtQueryInformationThreadFn = LONG(NTAPI*)(HANDLE, int infoClass, void* info, ULONG size, ULONG* returned);
    static const auto query = reinterpret_cast<NtQueryInformationThreadFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
    void* start = nullptr;  // ThreadQuerySetWin32StartAddress (unknown: pinned)
    const bool known = query && query(thread, 9, &start, sizeof(start), nullptr) >= 0 && start;
    const bool helper = known && HelperThread(start);
    if (!helper) SetThreadAffinityMask(thread, g_affinity);
    GL_TRACE("cpus: thread %04lx starts at %p: %s", id, start, helper ? "left on any processor" : "on the game's");
}

// Every thread of the process there is now: `mask`, or (0) pinned as PinThread decides.
void SetEveryThread(DWORD_PTR mask) {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te = {};
    te.dwSize = sizeof(te);
    for (BOOL more = Thread32First(snap, &te); more; more = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
        if (const HANDLE t = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION, FALSE, te.th32ThreadID)) {
            if (mask) SetThreadAffinityMask(t, mask);
            else PinThread(t, te.th32ThreadID);
            CloseHandle(t);
        }
    }
    CloseHandle(snap);
}

}  // namespace

// cpus= processors out of those the process may run on: one logical processor per physical
// core (two hyperthreads of one core would be about one core's worth), the first core last
// (it takes most of the system's interrupts) when there are cores to spare. Returns whether
// threads are pinned (DllMain then hears of each new one).
bool ApplyCpus() {
    if (g_config.cpus <= 0) return false;
    DWORD_PTR process = 0, system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &process, &system)) return false;
    std::vector<DWORD_PTR> cores;  // each core's first logical processor the process may use
    DWORD len = 0;
    GetLogicalProcessorInformation(nullptr, &len);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
    len = DWORD(info.size() * sizeof(info[0]));
    if (GetLogicalProcessorInformation(info.data(), &len)) {
        for (DWORD i = 0; i < len / sizeof(info[0]); i++) {
            if (info[i].Relationship != RelationProcessorCore) continue;
            const DWORD_PTR usable = info[i].ProcessorMask & process;
            if (usable) cores.push_back(usable & (~usable + 1));  // its lowest bit
        }
    }
    if (cores.empty())  // no topology: the logical processors themselves
        for (unsigned bit = 0; bit < sizeof(DWORD_PTR) * 8; bit++)
            if (process & (DWORD_PTR(1) << bit)) cores.push_back(DWORD_PTR(1) << bit);
    if (int(cores.size()) > g_config.cpus) std::rotate(cores.begin(), cores.begin() + 1, cores.end());  // core 0 last
    DWORD_PTR mask = 0;
    int count = 0;
    for (DWORD_PTR c : cores) {
        if (count >= g_config.cpus) break;
        mask |= c;
        count++;
    }
    if (!mask || mask == process) return false;  // (no more processors than that: nothing to pin)
    g_affinity = mask;
    g_processMask = process;
    InterlockedExchange(&g_pinning, 1);
    GL_LOG("cpus: the game's threads run on %d processor(s) (mask 0x%lx), sound and Direct3D threads on any", count,
           static_cast<unsigned long>(mask));
    SetEveryThread(0);
    return true;
}

// DllMain's DLL_THREAD_ATTACH: the thread starting, on its own.
void PinNewThread() {
    if (g_pinning) PinThread(GetCurrentThread(), GetCurrentThreadId());
}

// The processors are set as the DLL loads, before the game's own start-up (a game that times
// or calibrates on one core before it opens Glide stays on it). A program that only probes for
// Glide (loads the DLL, asks what hardware there is, then uses another renderer and frees it)
// gets its processors back: used means a board opened (grSstWinOpen).
void CpusGlideUsed() { SetEnvironmentVariableW(kGlideUsed, L"1"); }

void UndoCpusIfUnused() {
    if (!g_affinity || GetEnvironmentVariableW(kGlideUsed, nullptr, 0)) return;
    InterlockedExchange(&g_pinning, 0);
    // (Another of gl2d9's DLLs still loaded keeps pinning: the threads are left as they are. A
    // Glide DLL of another name beside this one is gl2d9's too: 3dfx's didn't load together.)
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&UndoCpusIfUnused), &self);
    for (const wchar_t* other : {L"glide.dll", L"glide2x.dll", L"glide3x.dll"}) {
        const HMODULE m = GetModuleHandleW(other);
        if (m && m != self) return;
    }
    SetEveryThread(g_processMask);
    g_affinity = 0;
}

}  // namespace gl2d9
