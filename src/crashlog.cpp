// The log's crashes and exits (dd2d9's): which module faulted, with its registers and stack, and
// who ended the process.
#include "configint.h"

#include <winternl.h>

#include <algorithm>
#include <cstddef>

namespace gl2d9 {

// The modules are taken from the loader's own list once per stack logged (TakeModules) and
// looked up by address in it: a stack has up to a megabyte of values, and GetModuleHandleExW
// for each took the loader lock each time. In the crash handler the loader lock is only tried:
// a thread that crashed holding it (or another one holding it) would hang the handler; the
// list is then read without it, as it is at that moment, each part only if it can be read.

// NtCurrentTeb, out of line: inlined, the compiler's bounds check takes its read of fs:[0x18]
// for one of address 0x18 and warns at every use.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
__attribute__((noinline)) static _TEB* CurrentTeb() { return NtCurrentTeb(); }
#pragma GCC diagnostic pop

namespace {

struct StackModule {
    ULONG_PTR base, headersEnd, end;
    ULONG_PTR code[8][2];  // its executable sections (start, end)
    int codeRanges;        // -1: more than 8, its headers read as needed (if they still can be)
    char name[48];
};

constexpr int kMaxModules = 512;
StackModule g_modules[kMaxModules];
int g_moduleCount;
SRWLOCK g_modulesLock = SRWLOCK_INIT;  // g_modules, for the whole of one stack's logging

using LdrLockFn = LONG(NTAPI*)(ULONG flags, ULONG* disposition, ULONG_PTR* cookie);
using LdrUnlockFn = LONG(NTAPI*)(ULONG flags, ULONG_PTR cookie);
LdrLockFn g_ldrLock;
LdrUnlockFn g_ldrUnlock;

void FindLoaderLock() {
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    g_ldrLock = Proc<LdrLockFn>(nt, "LdrLockLoaderLock");
    g_ldrUnlock = Proc<LdrUnlockFn>(nt, "LdrUnlockLoaderLock");
    if (!g_ldrLock || !g_ldrUnlock) g_ldrLock = nullptr, g_ldrUnlock = nullptr;
}

// Whether `n` bytes at `p` can be read, asked of the memory manager: without the loader lock
// the list can change as it's read (another thread loading or unloading a DLL), and a fault
// here would be gl2d9's own crash in place of the game's.
bool Readable(const void* p, size_t n) {
    constexpr DWORD kRead = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    auto a = reinterpret_cast<ULONG_PTR>(p);
    while (n) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(reinterpret_cast<const void*>(a), &mi, sizeof mi) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & kRead))
            return false;
        const ULONG_PTR end = reinterpret_cast<ULONG_PTR>(mi.BaseAddress) + mi.RegionSize;
        if (end <= a) return false;
        if (end - a >= n) return true;
        n -= end - a;
        a = end;
    }
    return true;
}

// A module's NT headers, its section table readable too (`check`: each part only if Readable),
// or null.
const IMAGE_NT_HEADERS* NtHeaders(const BYTE* base, bool check) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (check && !Readable(dos, sizeof *dos)) return nullptr;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x10000) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (check && !Readable(nt, sizeof *nt)) return nullptr;
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    if (check && !Readable(IMAGE_FIRST_SECTION(nt), nt->FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER)))
        return nullptr;
    return nt;
}

// `check`: the loader lock isn't held, each part read only if Readable.
void AddModule(const BYTE* base, const UNICODE_STRING& path, bool check) {
    const IMAGE_NT_HEADERS* nt = NtHeaders(base, check);
    if (!nt) return;
    StackModule& m = g_modules[g_moduleCount];
    m.base = reinterpret_cast<ULONG_PTR>(base);
    m.headersEnd = m.base + nt->OptionalHeader.SizeOfHeaders;
    m.end = m.base + nt->OptionalHeader.SizeOfImage;
    m.codeRanges = 0;
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        if (m.codeRanges == 8) {
            m.codeRanges = -1;
            break;
        }
        m.code[m.codeRanges][0] = m.base + sec->VirtualAddress;
        m.code[m.codeRanges][1] = m.base + sec->VirtualAddress + sec->Misc.VirtualSize;
        m.codeRanges++;
    }
    // Its file name, without the folder.
    const int chars = path.Buffer && (!check || Readable(path.Buffer, path.Length)) ? path.Length / 2 : 0;
    int start = chars;
    while (start > 0 && path.Buffer[start - 1] != L'\\' && path.Buffer[start - 1] != L'/') start--;
    const int n = chars > start ? WideCharToMultiByte(CP_ACP, 0, path.Buffer + start, chars - start, m.name,
                                                      sizeof(m.name) - 1, nullptr, nullptr)
                                : 0;
    int len = n > 0 ? n : 0;
    // (A name too long for it, or not in the code page: its first characters, plainly.)
    if (!len)
        for (int i = start; i < chars && len < int(sizeof(m.name)) - 1; i++)
            m.name[len++] = path.Buffer[i] < 0x80 ? char(path.Buffer[i]) : '?';
    m.name[len] = 0;
    if (!len) snprintf(m.name, sizeof(m.name), "%p", static_cast<const void*>(base));
    g_moduleCount++;
}

// The loaded modules, sorted by address. `tryLock`: in the crash handler (see above).
void TakeModules(bool tryLock) {
    ULONG disposition = 0;
    ULONG_PTR cookie = 0;
    bool locked = false;
    if (g_ldrLock) locked = g_ldrLock(tryLock ? 2 : 0, &disposition, &cookie) >= 0 && disposition == 1;
    g_moduleCount = 0;
    const PEB* peb = CurrentTeb()->ProcessEnvironmentBlock;
    const LIST_ENTRY* head = peb && peb->Ldr ? &peb->Ldr->InMemoryOrderModuleList : nullptr;
    // (Bounded: unlocked, a list changing meanwhile could loop.)
    const bool check = !locked;
    if (head && check && !Readable(head, sizeof *head)) head = nullptr;
    int steps = 0;
    for (const LIST_ENTRY* e = head ? head->Flink : nullptr;
         e && e != head && g_moduleCount < kMaxModules && steps < 4 * kMaxModules; e = e->Flink, steps++) {
        // (CONTAINING_RECORD without its member access through a null pointer.)
        const auto* d = reinterpret_cast<const LDR_DATA_TABLE_ENTRY*>(
            reinterpret_cast<const BYTE*>(e) - offsetof(LDR_DATA_TABLE_ENTRY, InMemoryOrderLinks));
        if (check && !Readable(d, sizeof *d)) break;
        if (d->DllBase) AddModule(static_cast<const BYTE*>(d->DllBase), d->FullDllName, check);
    }
    if (locked) g_ldrUnlock(0, cookie);
    for (int i = 1; i < g_moduleCount; i++)
        for (int j = i; j > 0 && g_modules[j - 1].base > g_modules[j].base; j--)
            std::swap(g_modules[j], g_modules[j - 1]);
}

// The module whose image (past its headers) holds `a`.
const StackModule* FindModule(ULONG_PTR a) {
    int lo = 0, hi = g_moduleCount - 1, at = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (g_modules[mid].base <= a) {
            at = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    if (at < 0) return nullptr;
    const StackModule& m = g_modules[at];
    return a >= m.headersEnd && a < m.end ? &m : nullptr;
}

// The module loaded at `base` (an HMODULE).
const StackModule* ModuleBased(const void* base) {
    for (int i = 0; i < g_moduleCount; i++)
        if (g_modules[i].base == reinterpret_cast<ULONG_PTR>(base)) return &g_modules[i];
    return nullptr;
}

// Whether `a`, in `m`, looks like a return address: in an executable section, right after a
// call instruction (E8 rel32, or FF /2 in its register, [reg], disp8, disp32 and SIB forms).
// Old values on a stack (text, offsets into data) fail it.
bool LooksReturned(const StackModule& m, ULONG_PTR a) {
    bool code = false;
    if (m.codeRanges >= 0) {
        for (int i = 0; i < m.codeRanges && !code; i++) code = a >= m.code[i][0] + 8 && a < m.code[i][1];
    } else if (const IMAGE_NT_HEADERS* nt = NtHeaders(reinterpret_cast<const BYTE*>(m.base), true)) {
        // (Read again, after the snapshot: the module may have been unloaded since.)
        const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections && !code; i++, sec++)
            code = (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) && a >= m.base + sec->VirtualAddress + 8 &&
                   a < m.base + sec->VirtualAddress + sec->Misc.VirtualSize;
    }
    if (!code) return false;
    const auto* p = reinterpret_cast<const BYTE*>(a);
    if (p[-5] == 0xE8) return true;
    for (int len = 2; len <= 7; len++)
        if (p[-len] == 0xFF && ((p[-len + 1] >> 3) & 7) == 2) return true;
    return false;
}

// The module `value` returns into, if it looks like a return address, else null. (A value read
// off the stack once: under a second read it may have changed.)
const StackModule* ReturnTo(ULONG_PTR value) {
    const StackModule* m = FindModule(value);
    return m && LooksReturned(*m, value) ? m : nullptr;
}

// Appends "module+0x1234" (`at` in `m`, or the bare address), with ", " before all but the
// first, and `suffix`. False when the line is full.
bool Append(char* line, size_t size, size_t& used, int& count, const StackModule* m, ULONG_PTR at,
            const char* suffix = "") {
    const int w =
        m ? snprintf(line + used, size - used, "%s%s+0x%lx%s", count ? ", " : "", m->name,
                     static_cast<unsigned long>(at - m->base), suffix)
          : snprintf(line + used, size - used, "%s%p%s", count ? ", " : "", reinterpret_cast<void*>(at), suffix);
    if (w < 0 || size_t(w) >= size - used) {
        line[used] = 0;
        return false;
    }
    used += size_t(w);
    count++;
    return true;
}

// " @esp+0x10" / " @esp-0x10": where `p` is from `esp`.
const char* FromEsp(char* out, size_t size, const ULONG_PTR* p, ULONG_PTR esp) {
    const ULONG_PTR a = reinterpret_cast<ULONG_PTR>(p);
    snprintf(out, size, " @esp%c0x%lx", a < esp ? '-' : '+', static_cast<unsigned long>(a < esp ? esp - a : a - esp));
    return out;
}

// The stack holding `sp`, [low, top): the thread's own by its limits when `sp` is in it, else
// the committed region around `sp`. False when `sp` is in neither.
bool StackAround(const ULONG_PTR* sp, const ULONG_PTR*& low, const ULONG_PTR*& top) {
    const NT_TIB* tib = reinterpret_cast<const NT_TIB*>(CurrentTeb());
    low = static_cast<const ULONG_PTR*>(tib->StackLimit);
    top = static_cast<const ULONG_PTR*>(tib->StackBase);
    if (sp >= low && sp < top) return true;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(sp, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return false;
    low = static_cast<const ULONG_PTR*>(mbi.BaseAddress);
    top = reinterpret_cast<const ULONG_PTR*>(static_cast<const char*>(mbi.BaseAddress) + mbi.RegionSize);
    return true;
}

// Logs the return addresses from `sp` up, innermost first: up to 24, those of `skip` left out,
// and an address again right after itself (a loop's) only once. `amd`, when given, is set if
// AMD's hook DLL is among them. Returns whether one of the game's or gl2d9's is.
bool LogReturns(const ULONG_PTR* sp, const char* label, const StackModule* skip, bool* amd) {
    const ULONG_PTR* low;
    const ULONG_PTR* top;
    if (!StackAround(sp, low, top)) {
        Log(1, "  %s: none (the stack pointer is in no stack)", label);
        return false;
    }
    const StackModule* exe = ModuleBased(GetModuleHandleW(nullptr));
    const StackModule* self = FindModule(reinterpret_cast<ULONG_PTR>(&LogReturns));
    char line[24 * 64];
    size_t used = 0;
    int count = 0;
    bool own = false;
    ULONG_PTR last = 0;
    for (const ULONG_PTR* p = sp; p < top && count < 24; p++) {
        const ULONG_PTR value = *p;
        const StackModule* m = ReturnTo(value);
        if (!m || m == skip || value == last) continue;
        last = value;
        if (!Append(line, sizeof(line), used, count, m, value)) break;
        if (m == exe || m == self) own = true;
        if (amd && !_stricmp(m->name, "amdihk32.dll")) *amd = true;
    }
    Log(1, "  %s: %s", label, count ? line : "none");
    return own;
}

// The crash's stack (see CrashLogger), with the modules taken (g_modulesLock held). `frames`:
// the crash handler's own frames begin below it.
void LogCrashStack(const EXCEPTION_RECORD* er, const CONTEXT* c, const ULONG_PTR* frames) {
    Log(1, "  registers: eip %08lx esp %08lx ebp %08lx eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx",
        c->Eip, c->Esp, c->Ebp, c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
    const auto* sp = reinterpret_cast<const ULONG_PTR*>(c->Esp);
    const StackModule* faulted = FindModule(reinterpret_cast<ULONG_PTR>(er->ExceptionAddress));
    bool amd = faulted && !_stricmp(faulted->name, "amdihk32.dll");
    const bool own = LogReturns(sp, "stack (return addresses, innermost first)", nullptr, &amd);
    const StackModule* exe = ModuleBased(GetModuleHandleW(nullptr));
    const StackModule* self = FindModule(reinterpret_cast<ULONG_PTR>(&LogCrashStack));
    // A crash in another module (a driver's) whose own calls filled that line before any of
    // the game's or gl2d9's: what called into it, past them. The module is the faulting
    // address's, or for a jump to nowhere, the innermost one on the stack.
    const ULONG_PTR* low;
    const ULONG_PTR* top;
    const bool inStack = StackAround(sp, low, top);
    const StackModule* crashed = faulted;
    for (const ULONG_PTR* p = sp; !crashed && inStack && p < top && p < sp + 512; p++) crashed = ReturnTo(*p);
    if (!own && crashed && crashed != exe && crashed != self) {
        char label[96];
        snprintf(label, sizeof(label), "stack outside %s (return addresses, innermost first)", crashed->name);
        LogReturns(sp, label, crashed, &amd);
    }
    // The thread's whole stack by its own limits, not ESP's (after a return through a broken
    // stack ESP is anywhere): the calls into the game and gl2d9 found on it, outermost first,
    // each with its place from ESP. The live chain, then older leftovers, down to this handler's
    // own frames (below `frames`: they change as they are read).
    const NT_TIB* tib = reinterpret_cast<const NT_TIB*>(CurrentTeb());
    const auto* base = static_cast<const ULONG_PTR*>(tib->StackBase);
    const auto* limit = static_cast<const ULONG_PTR*>(tib->StackLimit);
    Log(1, "  thread stack %p-%p", static_cast<const void*>(limit), static_cast<const void*>(base));
    char line[16 * 80];
    char where[24];
    size_t used = 0;
    int count = 0, lines = 0;
    for (const ULONG_PTR* p = base - 1; p >= limit && p > frames && lines < 8; p--) {
        const ULONG_PTR value = *p;
        const StackModule* m = ReturnTo(value);
        if (!m || (m != exe && m != self)) continue;
        if (!Append(line, sizeof(line), used, count, m, value, FromEsp(where, sizeof(where), p, c->Esp))) break;
        if (count == 16) {
            Log(1, "  whole stack, the game's and gl2d9's, outermost first (%d): %s", ++lines, line);
            used = 0;
            count = 0;
        }
    }
    if (count) Log(1, "  whole stack, the game's and gl2d9's, outermost first (%d): %s", ++lines, line);
    // The exception handler chain (FS:[0]), from the crash's own (those of this handler's frames,
    // below `frames`, left out). A record below ESP would be stale, its handler putting ESP back
    // where nothing lives any more.
    used = 0;
    count = 0;
    const auto* rec = static_cast<const EXCEPTION_REGISTRATION_RECORD*>(tib->ExceptionList);
    for (int i = 0; i < 64 && rec && reinterpret_cast<const ULONG_PTR*>(rec) < frames &&
                    reinterpret_cast<const ULONG_PTR*>(rec) >= limit;
         i++)
        rec = rec->Next;
    for (int i = 0; i < 12 && rec && reinterpret_cast<ULONG_PTR>(rec) != ~ULONG_PTR(0); i++) {
        const auto* r = reinterpret_cast<const ULONG_PTR*>(rec);
        if (r < limit || r + 2 > base) {
            Append(line, sizeof(line), used, count, nullptr, reinterpret_cast<ULONG_PTR>(rec), " (off the stack)");
            break;
        }
        const ULONG_PTR handler = reinterpret_cast<ULONG_PTR>(rec->Handler);
        if (!Append(line, sizeof(line), used, count, FindModule(handler), handler,
                    FromEsp(where, sizeof(where), r, c->Esp)))
            break;
        rec = rec->Next;
    }
    Log(1, "  exception handlers, innermost first: %s", count ? line : "none");
    if (amd)
        Log(1,
            "  AMD's hook DLL (amdihk32.dll, from Radeon Software) is in this crash: update the graphics "
            "driver (a newer one fixed Mega Man X5's under dd2d9)");
}

// The game or a mod ending the process (log=1 and above): who, with which code. ExitProcess is
// also told of by DllMain's detach (LogFlush); TerminateProcess of the process itself runs no
// detach. Patched in the imports of the game's exe and of the DLLs in its folder.
using ExitProcessFn = void(WINAPI*)(UINT);
using TerminateProcessFn = BOOL(WINAPI*)(HANDLE, UINT);
ExitProcessFn g_exitProcess;
TerminateProcessFn g_terminateProcess;

// "<call> from module+0x1234", then the calls that led there (from `frame` up): the modules
// taken once for both.
void LogExit(const char* call, const void* from, const void* frame) {
    if (!g_logFile) return;
    AcquireSRWLockExclusive(&g_modulesLock);
    TakeModules(false);
    const StackModule* m = FindModule(reinterpret_cast<ULONG_PTR>(from));
    if (m)
        Log(1, "%s from %s+0x%lx", call, m->name,
            static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(from) - m->base));
    else Log(1, "%s from %p", call, from);
    LogReturns(static_cast<const ULONG_PTR*>(frame), "stack (return addresses, innermost first)", nullptr, nullptr);
    ReleaseSRWLockExclusive(&g_modulesLock);
}

void WINAPI HookExitProcess(UINT code) {
    char call[32];
    snprintf(call, sizeof(call), "ExitProcess(0x%x)", code);
    LogExit(call, __builtin_return_address(0), __builtin_frame_address(0));
    g_exitProcess(code);
}

BOOL WINAPI HookTerminateProcess(HANDLE process, UINT code) {
    if (GetProcessId(process) == GetCurrentProcessId()) {
        char call[48];
        snprintf(call, sizeof(call), "TerminateProcess(this process, 0x%x)", code);
        LogExit(call, __builtin_return_address(0), __builtin_frame_address(0));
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
    if (!g_logFile) return;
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
    std::vector<HMODULE> game;
    AcquireSRWLockExclusive(&g_modulesLock);
    TakeModules(false);
    for (int i = 0; i < g_moduleCount; i++) game.push_back(reinterpret_cast<HMODULE>(g_modules[i].base));
    ReleaseSRWLockExclusive(&g_modulesLock);
    for (HMODULE m : game) {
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

// Logs crashes: which module faulted, the registers and the stack (LogCrashStack). Exceptions
// are seen before any handler runs, so one that the program then handles is logged too; the
// number logged is limited.
static LONG CALLBACK CrashLogger(EXCEPTION_POINTERS* ep) {
    static LONG logged;
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    const char* what = nullptr;
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: what = "access violation"; break;
    case EXCEPTION_IN_PAGE_ERROR: what = "in-page error"; break;
    case EXCEPTION_ILLEGAL_INSTRUCTION: what = "illegal instruction"; break;
    case EXCEPTION_PRIV_INSTRUCTION: what = "privileged instruction"; break;
    case EXCEPTION_INT_DIVIDE_BY_ZERO: what = "integer division by zero"; break;
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: what = "array bounds exceeded"; break;
    // Visual C++'s throw: a game's own error handling (Unreal engine games throw one for a
    // "critical error" and then show their error box), usually caught. Counted apart, so
    // a game that throws them routinely can't use up the crashes' log lines.
    case 0xE06D7363: what = "C++ exception"; break;
    case EXCEPTION_STACK_OVERFLOW: {
        // Little stack left: one fixed line, no formatting (a crash that logged nothing at all
        // was NFS High Stakes' endless window-procedure loop). Once.
        static LONG once;
        if (g_logFile && InterlockedExchange(&once, 1) == 0) {
            fputs("stack overflow - if the game crashed now, a call went round in a loop (a window procedure?)\n",
                  g_logFile);
            fflush(g_logFile);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    default: return EXCEPTION_CONTINUE_SEARCH;  // not a crash
    }
    if (!g_logFile) return EXCEPTION_CONTINUE_SEARCH;
    // The same exception seen again (Wine calls the handlers once more for an unhandled one, as
    // its last chance): logged once.
    static const void* lastAt;
    static ULONG_PTR lastData;
    const ULONG_PTR data =
        ep->ExceptionRecord->NumberParameters >= 2 ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
    if (ep->ExceptionRecord->ExceptionAddress == lastAt && data == lastData && code != 0xE06D7363)
        return EXCEPTION_CONTINUE_SEARCH;
    lastAt = ep->ExceptionRecord->ExceptionAddress;
    lastData = data;
    static LONG loggedThrows;
    if (InterlockedIncrement(code == 0xE06D7363 ? &loggedThrows : &logged) > 5) return EXCEPTION_CONTINUE_SEARCH;
    // Only tried: a crash while this thread logs a stack (or another thread does) gets its
    // first line alone, rather than a hang.
    const bool modules = TryAcquireSRWLockExclusive(&g_modulesLock);
    if (modules) TakeModules(true);
    char at[96];
    const ULONG_PTR fault = reinterpret_cast<ULONG_PTR>(ep->ExceptionRecord->ExceptionAddress);
    const StackModule* m = modules ? FindModule(fault) : nullptr;
    if (m) snprintf(at, sizeof(at), "%s+0x%lx", m->name, static_cast<unsigned long>(fault - m->base));
    else snprintf(at, sizeof(at), "%p", reinterpret_cast<void*>(fault));
    char detail[64] = "";
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        const ULONG_PTR kind = ep->ExceptionRecord->ExceptionInformation[0];
        snprintf(detail, sizeof(detail), " %s 0x%08lx",
                 kind == 0   ? "reading"
                 : kind == 8 ? "executing"
                             : "writing",
                 static_cast<unsigned long>(ep->ExceptionRecord->ExceptionInformation[1]));
    }
    Log(1, "exception 0x%08lx (%s%s) at %s - if the game crashed now, this is where", code, what, detail, at);
#if defined(_M_IX86) || defined(__i386__)
    // (A C++ throw, a game's own error handling: the calls that led to it only.)
    if (modules && code == 0xE06D7363)
        LogReturns(reinterpret_cast<const ULONG_PTR*>(ep->ContextRecord->Esp),
                   "stack (return addresses, innermost first)", nullptr, nullptr);
    else if (modules)
        LogCrashStack(ep->ExceptionRecord, ep->ContextRecord,
                      static_cast<const ULONG_PTR*>(__builtin_frame_address(0)));
#endif
    if (modules) ReleaseSRWLockExclusive(&g_modulesLock);
    return EXCEPTION_CONTINUE_SEARCH;
}

static PVOID g_crashHandler;  // CrashLogger's registration

void CrashLoggerInstall() {
    FindLoaderLock();
    g_crashHandler = AddVectoredExceptionHandler(0, CrashLogger);  // 0: after the handlers registered first
}

void CrashLoggerRemove() {
    if (g_crashHandler) RemoveVectoredExceptionHandler(g_crashHandler);
    g_crashHandler = nullptr;
}

}  // namespace gl2d9
