// cpus=: the game's threads on its processors, as shared/threads.cpp pins them, and undone where a
// program only looked for Glide.
//
// The game's affinity calls (GetProcessAffinityMask and the rest) aren't answered for it: they
// see the machine as it is (dd2d9 translates them; a Glide game of the time doesn't ask).
#include "common.h"

namespace gl2d9 {

namespace {

Processors g_given;       // the game's threads' (mask 0: cpus= not applied)
volatile LONG g_pinning;  // new threads pinned as they start (DllMain's DLL_THREAD_ATTACH)

// Set in the process's environment once any of gl2d9's DLLs opens a board: a game may load
// glide2x.dll and glide3x.dll both, and one freed mustn't undo cpus= under the other.
const wchar_t kGlideUsed[] = L"GL2D9_GLIDE_USED";

}  // namespace

// Returns whether threads are pinned (DllMain then hears of each new one).
bool ApplyCpus() {
    Processors p;
    if (g_config.cpus <= 0 || !ChooseProcessors(g_config.cpus, &p)) return false;
    if (p.mask == p.process) return false;  // (no more processors than that: nothing to pin)
    g_given = p;
    InterlockedExchange(&g_pinning, 1);
    GL_LOG("cpus: the game's threads run on %d processor(s) (mask 0x%lx), sound and Direct3D threads on any", p.count,
           static_cast<unsigned long>(p.mask));
    PinThreads(p.mask);
    return true;
}

// DllMain's DLL_THREAD_ATTACH: the thread starting, on its own.
void PinNewThread() {
    if (g_pinning) PinThisThread(g_given.mask);
}

// The processors are set as the DLL loads, before the game's own start-up (a game that times
// or calibrates on one core before it opens Glide stays on it). A program that only probes for
// Glide (loads the DLL, asks what hardware there is, then uses another renderer and frees it)
// gets its processors back: used means a board opened (grSstWinOpen).
void CpusGlideUsed() { SetEnvironmentVariableW(kGlideUsed, L"1"); }

void UndoCpusIfUnused() {
    if (!g_given.mask || GetEnvironmentVariableW(kGlideUsed, nullptr, 0)) return;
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
    UnpinThreads(g_given.process);
    g_given = {};
}

}  // namespace gl2d9
