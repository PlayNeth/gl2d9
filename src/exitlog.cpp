// The game or a mod ending the process (log=1 and above): who, with which code. ExitProcess is
// also told of by DllMain's detach (LogFlush); TerminateProcess of the process itself runs no
// detach. Patched in the imports of the game's exe and of the DLLs in its folder.
#include "common.h"

#include <cstdio>

namespace gl2d9 {

namespace {

using ExitProcessFn = void(WINAPI*)(UINT);
using TerminateProcessFn = BOOL(WINAPI*)(HANDLE, UINT);
ExitProcessFn g_exitProcess;
TerminateProcessFn g_terminateProcess;

void WINAPI HookExitProcess(UINT code) {
    char call[32];
    snprintf(call, sizeof(call), "ExitProcess(0x%x)", code);
    LogCaller(call, __builtin_return_address(0), __builtin_frame_address(0));
    g_exitProcess(code);
}

BOOL WINAPI HookTerminateProcess(HANDLE process, UINT code) {
    if (GetProcessId(process) == GetCurrentProcessId()) {
        char call[48];
        snprintf(call, sizeof(call), "TerminateProcess(this process, 0x%x)", code);
        LogCaller(call, __builtin_return_address(0), __builtin_frame_address(0));
    }
    return g_terminateProcess(process, code);
}

struct PatchedSlot {
    void** slot;
    void* real;
    void* hook;
};
std::vector<PatchedSlot>* g_patched;  // (put back as gl2d9 is unloaded: PutBackExitImports)

bool WriteSlot(void** slot, void* value) {
    DWORD old;
    // Executable too: some linkers put the import table in the code section.
    if (!VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);  // (one aligned store: a call meanwhile sees one or the other)
    VirtualProtect(slot, sizeof *slot, old, &old);
    return true;
}

// The import slots of `m` holding one of `n` real functions (kernel32's exports, as the loader
// bound them) set to its hook. A slot holding something else (another DLL's hook, such as
// dd2d9's) is left: its owner logs the call.
void PatchImports(HMODULE m, void* const* real, void* const* hook, int n) {
    const auto* base = reinterpret_cast<const BYTE*>(m);
    const IMAGE_NT_HEADERS* nt = NtHeaders(base, true);
    if (!nt) return;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return;
    for (const auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
         Readable(d, sizeof *d) && d->Name; d++) {
        for (auto* slot = reinterpret_cast<void**>(const_cast<BYTE*>(base) + d->FirstThunk);
             Readable(slot, sizeof *slot) && *slot; slot++) {
            for (int i = 0; i < n; i++) {
                if (*slot != real[i] || !WriteSlot(slot, hook[i])) continue;
                if (!g_patched) g_patched = new std::vector<PatchedSlot>;
                g_patched->push_back({slot, real[i], hook[i]});
                break;
            }
        }
    }
}

}  // namespace

// The exit hooks (log=1 and above) in the game's modules: its exe and the DLLs in its folder
// (and below). Called as gl2d9 loads and as a board opens (the game's DLLs loaded since).
void PatchExitImports() {
    if (!LogIsOpen()) return;
    const HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    if (!g_exitProcess) {
        g_exitProcess = Proc<ExitProcessFn>(k32, "ExitProcess");
        g_terminateProcess = Proc<TerminateProcessFn>(k32, "TerminateProcess");
        if (!g_exitProcess || !g_terminateProcess) {
            g_exitProcess = nullptr;
            return;
        }
    }
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&PatchExitImports), &self);
    const std::wstring dir = DirOf(ModulePath(nullptr));
    for (HMODULE m : LoadedModules()) {
        if (m == self) continue;
        const std::wstring path = ModulePath(m);
        if (path.size() < dir.size() || _wcsnicmp(path.c_str(), dir.c_str(), dir.size()) != 0) continue;
        void* const real[] = {reinterpret_cast<void*>(g_exitProcess), reinterpret_cast<void*>(g_terminateProcess)};
        void* const hook[] = {reinterpret_cast<void*>(HookExitProcess), reinterpret_cast<void*>(HookTerminateProcess)};
        PatchImports(m, real, hook, 2);
    }
}

// gl2d9 unloaded while the process goes on: the slots it patched given back their functions
// (those still holding its hooks: a module unloaded since, or patched over, is left).
void PutBackExitImports() {
    if (!g_patched) return;
    for (const PatchedSlot& p : *g_patched)
        if (Readable(p.slot, sizeof *p.slot) && *p.slot == p.hook) WriteSlot(p.slot, p.real);
    delete g_patched;
    g_patched = nullptr;
}

}  // namespace gl2d9
