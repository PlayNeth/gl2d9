// Logging and configuration.
#include "common.h"

#include <dwmapi.h>
#include <share.h>
#include <winternl.h>

#include <algorithm>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

namespace gl2d9 {

Config g_config;
CRITICAL_SECTION g_lock;

static FILE* g_logFile = nullptr;
static CRITICAL_SECTION g_logLock;
int g_logLevel = 0;  // effective level (0 when no file could be opened)

// Paths are handled as UTF-16 throughout: the ANSI APIs mangle folder names
// with characters outside the current code page (accents, CJK, ...).
static const size_t kPathMax = 32768;
static std::wstring g_dllPath;                 // where this DLL was loaded from
static std::wstring g_logPath;                 // log file actually opened
static std::vector<std::wstring> g_iniLoaded;  // config files that were read
static std::vector<std::wstring> g_iniErrors;  // unknown keys / bad values
static PVOID g_crashHandler;                   // CrashLogger registration
static LONG CALLBACK CrashLogger(EXCEPTION_POINTERS* ep);
namespace {
void FindLoaderLock();  // (the crashes' part, below)
}

static std::wstring ModulePath(HMODULE m) {
    std::wstring s(kPathMax, L'\0');
    DWORD n = GetModuleFileNameW(m, &s[0], DWORD(s.size()));
    s.resize(n < s.size() ? n : 0);
    return s;
}

static std::wstring DirOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}

static std::wstring BaseName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

static std::wstring Env(const wchar_t* name) {
    DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n <= 1) return std::wstring();
    std::wstring v(n, L'\0');
    n = GetEnvironmentVariableW(name, &v[0], n);
    v.resize(n);
    return v;
}

static std::wstring FromUtf8(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

static std::string Utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

static void DebugMsg(const std::wstring& msg) {
    // Shown by Wine with WINEDEBUG=warn+seh (Wine 9) or +debugstr, and by DebugView on Windows,
    // even when no log file can be written.
    OutputDebugStringW((L"gl2d9: " + msg + L"\n").c_str());
}

// ---------------------------------------------------------------- config parsing

static std::string Lower(std::string s) {
    for (char& c : s) c = char(tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

static bool ParseBool(const std::string& v, int* out) {
    if (v == "1" || v == "true" || v == "yes" || v == "on") {
        *out = 1;
        return true;
    }
    if (v == "0" || v == "false" || v == "no" || v == "off") {
        *out = 0;
        return true;
    }
    return false;
}

static void Apply(const std::string& key, const std::string& rawVal, const std::wstring& where) {
    const std::string v = Lower(rawVal);
    bool ok = true;
    auto number = [&](int lo, int hi, int* field) {
        char* end = nullptr;
        const long x = strtol(v.c_str(), &end, 10);
        if (end == v.c_str() || *end || x < lo || x > hi) ok = false;
        else *field = int(x);
    };
    if (key == "display") {
        if (v == "switch") g_config.display = kDisplaySwitch;
        else if (v == "window" || v == "windowed") g_config.display = kDisplayWindow;
        else if (v == "borderless") g_config.display = kDisplayBorderless;
        else ok = false;
    } else if (key == "stretch") {
        if (v == "aspect" || v == "0") g_config.stretch = 0;
        else if (v == "fill" || v == "1") g_config.stretch = 1;
        else if (v == "integer" || v == "2") g_config.stretch = 2;
        else ok = false;
    } else if (key == "filter") {
        if (v == "point" || v == "nearest" || v == "0") g_config.filter = 0;
        else if (v == "linear" || v == "bilinear" || v == "1") g_config.filter = 1;
        else if (v == "sharp" || v == "bilinear-sharp" || v == "sharp-bilinear" || v == "2") g_config.filter = 2;
        else ok = false;
    } else if (key == "d3d9") {
        if (v == "system") g_config.systemD3D9 = true;
        else if (v == "game" || v == "local") g_config.systemD3D9 = false;
        else ok = false;
    } else if (key == "vsync") {
        int b;
        if (v == "auto" || v == "game") g_config.vsync = kVSyncAuto;
        else if (ParseBool(v, &b)) g_config.vsync = b ? kVSyncOn : kVSyncOff;
        else ok = false;
    } else if (key == "scale" || key == "resolutionscale") {
        number(1, 8, &g_config.scale);
    } else if (key == "tmumemory" || key == "texmemory") {
        if (v == "auto") g_config.tmuMB = 0;
        else number(1, 32, &g_config.tmuMB);
    } else if (key == "fbmemory") {
        number(1, 16, &g_config.fbMB);
    } else if (key == "tmus") {
        number(1, 2, &g_config.tmus);
    } else if (key == "screenshotkey") {
        // Gone in 1.1.0 (recorders and overlays capture the picture now): accepted and
        // ignored, so old ini files load without an error.
    } else if (key == "fpslimit" || key == "fps") {
        char* end = nullptr;
        const long x = v == "off" ? 0 : strtol(v.c_str(), &end, 10);
        if (end && (end == v.c_str() || *end)) ok = false;
        else if (x < 0 || x > 1000) ok = false;
        else g_config.fpsLimit = int(x);
    } else if (key == "cpus") {
        int b;
        char* end = nullptr;
        // (on/true: one processor, the default; off/all/0: all of them)
        const long x = v == "off" || v == "all" ? 0 : ParseBool(v, &b) ? b : strtol(v.c_str(), &end, 10);
        if (end && (end == v.c_str() || *end)) ok = false;
        else if (x < 0 || x > 64) ok = false;
        else g_config.cpus = int(x);
    } else if (key == "texfilter") {
        if (v == "game" || v == "off" || v == "0") g_config.texLinear = false;
        else if (v == "linear" || v == "bilinear" || v == "on" || v == "1") g_config.texLinear = true;
        else ok = false;
    } else if (key == "anisotropy" || key == "af") {
        int b;
        char* end = nullptr;
        const long x = ParseBool(v, &b) && !b ? 0 : strtol(v.c_str(), &end, 10);
        if (end && (end == v.c_str() || *end)) ok = false;
        else if (x < 0 || x == 1 || x > 16) ok = false;  // (0 off, 2 to 16)
        else g_config.anisotropy = int(x);
    } else if (key == "overlaybias") {
        int b;
        char* end = nullptr;
        const long x = ParseBool(v, &b) ? b : strtol(v.c_str(), &end, 10);
        if (end && (end == v.c_str() || *end)) ok = false;
        else if (x < 0 || x > 4096) ok = false;
        else g_config.overlayBias = int(x);
    } else if (key == "voodoolook") {
        int b;
        if (ParseBool(v, &b)) g_config.voodooLook = b != 0;
        else ok = false;
    } else if (key == "filterresolutions") {
        int b;
        if (ParseBool(v, &b)) g_config.filterResolutions = b != 0;
        else ok = false;
    } else if (key == "shadercache") {
        int b;
        if (ParseBool(v, &b)) g_config.shaderCache = b != 0;
        else ok = false;
    } else if (key == "dpiaware") {
        int b;
        if (ParseBool(v, &b)) g_config.dpiAware = b != 0;
        else ok = false;
    } else if (key == "log") {
        int b;
        if (v == "2" || v == "trace") g_config.log = 2;
        else if (ParseBool(v, &b)) g_config.log = b;
        else ok = false;
    } else if (key == "logfile") {
        g_config.logFile = FromUtf8(Trim(rawVal));
    } else {
        ok = false;
    }
    if (!ok) g_iniErrors.push_back(where + L": ignored " + FromUtf8(key + "=" + rawVal));
}

// Reads one ini file. Keys outside any section, in [gl2d9] and in [default]
// apply to every game; a [<game>.exe] section applies to that executable only.
// gameSections: this pass reads the game's own sections only, else only the general ones
// (LoadConfig reads every file for the general ones first, so a game's section overrides
// them wherever they are).
static bool LoadIni(const std::wstring& path, const std::string& exeName, bool gameSections) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    std::string data;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.append(buf, n);
    fclose(f);
    if (data.size() >= 3 && data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);  // UTF-8 BOM

    bool active = !gameSections;  // keys before any section: general
    size_t pos = 0, lineNo = 0;
    while (pos < data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string line = Trim(data.substr(pos, eol - pos));
        pos = eol + 1;
        lineNo++;
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            std::string name = Lower(Trim(line.substr(1, line.find(']') - 1)));
            active = gameSections ? name == exeName : name == "gl2d9" || name == "default";
            continue;
        }
        if (!active) continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            g_iniErrors.push_back(BaseName(path) + L":" + std::to_wstring(lineNo) + L": ignored " + FromUtf8(line));
            continue;
        }
        std::string val = Trim(line.substr(eq + 1));
        // "key=value ; comment" (a space or tab before the ;), "key= ; comment" (no value).
        for (size_t i = 0; i < val.size(); i++)
            if (val[i] == ';' && (i == 0 || val[i - 1] == ' ' || val[i - 1] == '\t')) {
                val = Trim(val.substr(0, i));
                break;
            }
        Apply(Lower(Trim(line.substr(0, eq))), val, BaseName(path) + L":" + std::to_wstring(lineNo));
    }
    return true;
}

namespace {
bool CanWrite(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}
}  // namespace

std::wstring ShaderCachePath() {
    if (!g_config.shaderCache) return std::wstring();
    const std::wstring local = DirOf(g_dllPath) + L"gl2d9.shaders";
    if (CanWrite(local)) return local;
    std::wstring dir = Env(L"LOCALAPPDATA");
    if (dir.empty()) return std::wstring();
    dir += L"\\gl2d9";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring name = BaseName(ModulePath(nullptr));
    const size_t dot = name.rfind(L'.');
    if (dot != std::wstring::npos) name.resize(dot);
    const std::wstring other = dir + L"\\" + name + L".shaders";
    return CanWrite(other) ? other : std::wstring();
}

void LoadConfig(HMODULE self) {
    g_dllPath = ModulePath(self);
    const std::wstring exe = ModulePath(nullptr);
    const std::string exeName = Lower(Utf8(BaseName(exe)));

    // Lowest to highest priority.
    std::vector<std::wstring> files;
    std::wstring win(MAX_PATH + 1, L'\0');
    UINT n = GetWindowsDirectoryW(&win[0], UINT(win.size()));
    if (n && n < win.size()) files.push_back(win.substr(0, n) + L"\\gl2d9.ini");
    const std::wstring dllIni = DirOf(g_dllPath) + L"gl2d9.ini", exeIni = DirOf(exe) + L"gl2d9.ini";
    if (_wcsicmp(dllIni.c_str(), exeIni.c_str()) != 0) files.push_back(dllIni);
    files.push_back(exeIni);
    std::wstring envIni = Env(L"GL2D9_INI");
    if (!envIni.empty()) files.push_back(envIni);
    for (const auto& f : files)
        if (LoadIni(f, exeName, false)) g_iniLoaded.push_back(f);
    for (const auto& f : g_iniLoaded) LoadIni(f, exeName, true);

    // GL2D9_LOG=0/1/2 sets the level; any other value is a log file path (and enables logging).
    std::wstring envLog = Env(L"GL2D9_LOG");
    if (!envLog.empty()) {
        if (envLog == L"0" || envLog == L"1" || envLog == L"2") {
            g_config.log = envLog[0] - L'0';
        } else {
            g_config.log = g_config.log ? g_config.log : 1;
            g_config.logFile = envLog;
        }
    }
}

// The logs of other copies (<stem>-<process id>.log) beside `stem`'s: the newest kKeep kept, the
// rest deleted, `own` aside. One that's open (a copy still running) isn't deleted: Windows
// refuses it. Without this, a game that starts copies of itself left one more beside it every
// time. In one pass: the newest seen so far kept, the one each newer file puts out of them
// deleted.
static void TrimCopyLogs(const std::wstring& stem, const std::wstring& own) {
    constexpr int kKeep = 4;
    struct Kept {
        FILETIME written;
        std::wstring path;
    } kept[kKeep];
    int count = 0;
    const std::wstring dir = DirOf(stem);
    const std::wstring name = stem.substr(dir.size()) + L"-";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((stem + L"-*.log").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        // Only <stem>-<digits>.log: not a file of the game's that happens to match.
        const wchar_t* f = fd.cFileName;
        const size_t len = wcslen(f);
        if (len <= name.size() + 4 || _wcsnicmp(f, name.c_str(), name.size()) != 0 ||
            _wcsicmp(f + len - 4, L".log") != 0 || (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        size_t i = name.size();
        while (i < len - 4 && f[i] >= L'0' && f[i] <= L'9') i++;
        if (i != len - 4) continue;
        std::wstring path = dir + f;
        if (_wcsicmp(path.c_str(), own.c_str()) == 0) continue;
        if (count < kKeep) {
            kept[count++] = {fd.ftLastWriteTime, std::move(path)};
            continue;
        }
        int oldest = 0;
        for (int k = 1; k < kKeep; k++)
            if (CompareFileTime(&kept[k].written, &kept[oldest].written) < 0) oldest = k;
        if (CompareFileTime(&fd.ftLastWriteTime, &kept[oldest].written) <= 0) {
            DeleteFileW(path.c_str());  // older than all kept
        } else {
            DeleteFileW(kept[oldest].path.c_str());  // put out by a newer one
            kept[oldest] = {fd.ftLastWriteTime, std::move(path)};
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void LogInit() {
    InitializeCriticalSection(&g_logLock);
    std::wstring found = g_iniLoaded.empty() ? L"no gl2d9.ini found" : L"config: " + g_iniLoaded.back();
    if (!g_config.log) {
        DebugMsg(L"loaded from " + g_dllPath + L" (log off; " + found + L")");
        return;
    }
    const std::wstring exeDir = DirOf(ModulePath(nullptr));
    std::vector<std::wstring> candidates;
    if (!g_config.logFile.empty()) {
        std::wstring lf = g_config.logFile;
        bool absolute = lf.size() > 1 && (lf[1] == L':' || lf[0] == L'\\' || lf[0] == L'/');
        candidates.push_back(absolute ? lf : exeDir + lf);
    }
    candidates.push_back(exeDir + L"gl2d9.log");
    std::wstring cwd(kPathMax, L'\0');
    DWORD n = GetCurrentDirectoryW(DWORD(cwd.size()), &cwd[0]);
    if (n && n < cwd.size()) {
        cwd.resize(n);
        if (cwd.back() != L'\\') cwd += L'\\';
        candidates.push_back(cwd + L"gl2d9.log");
    }
    std::wstring tmp(MAX_PATH + 1, L'\0');
    n = GetTempPathW(DWORD(tmp.size()), &tmp[0]);
    if (n && n < tmp.size()) candidates.push_back(tmp.substr(0, n) + L"gl2d9.log");

    // Others kept from writing it while it's open: a game that starts another copy of itself
    // while the first runs had both writing over each other's lines from the start of one file
    // (and a game that loads two of gl2d9's DLLs, glide2x.dll and glide3x.dll, the same). The
    // second gets gl2d9-<process id>.log beside it.
    for (const auto& c : candidates) {
        g_logFile = _wfsopen(c.c_str(), L"w", _SH_DENYWR);
        if (g_logFile) {
            g_logPath = c;
            break;
        }
        if (c.size() > 4 && GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) {
            const std::wstring own =
                c.substr(0, c.size() - 4) + L"-" + std::to_wstring(GetCurrentProcessId()) + L".log";
            g_logFile = _wfsopen(own.c_str(), L"w", _SH_DENYWR);
            if (g_logFile) {
                g_logPath = own;
                TrimCopyLogs(c.substr(0, c.size() - 4), own);
                break;
            }
        }
        DebugMsg(L"cannot write log file " + c);
    }
    if (!g_logFile) {
        DebugMsg(L"loaded from " + g_dllPath + L", no writable log location");
        return;
    }
    // Buffered: trace logging writes thousands of lines a second (a syscall per
    // line is slow under Wine). Info lines are flushed immediately, trace lines
    // at most every 100 ms.
    setvbuf(g_logFile, nullptr, _IOFBF, 1 << 16);
    g_logLevel = g_config.log;
    DebugMsg(L"loaded from " + g_dllPath + L", logging to " + g_logPath);

    static const char* kDisplay[] = {"switch", "window", "borderless"};
    static const char* kStretch[] = {"aspect", "fill", "integer"};
    static const char* kVSync[] = {"auto", "on", "off"};
    static const char* kFilter[] = {"point", "linear", "sharp"};
    static const char* kVersion[] = {"glide.dll (Glide 2.1)", "glide2x.dll (Glide 2.x)", "glide3x.dll (Glide 3.x)"};
    Log(1, "gl2d9 " GL2D9_VERSION ", as %s", kVersion[g_version]);
    Log(1, "process: %s", Utf8(ModulePath(nullptr)).c_str());
    Log(1, "module:  %s", Utf8(g_dllPath).c_str());
    if (g_iniLoaded.empty()) Log(1, "config:  none found");
    for (const auto& f : g_iniLoaded) Log(1, "config:  %s", Utf8(f).c_str());
    for (const auto& e : g_iniErrors) Log(1, "config:  %s", Utf8(e).c_str());
    Log(1,
        "settings: display=%s stretch=%s filter=%s vsync=%s scale=%d d3d9=%s tmus=%d tmumemory=%d (0 = auto) "
        "fbmemory=%d "
        "shadercache=%d overlaybias=%d voodoolook=%d fpslimit=%d cpus=%d dpiaware=%d texfilter=%s anisotropy=%d log=%d",
        kDisplay[g_config.display], kStretch[g_config.stretch], kFilter[g_config.filter], kVSync[g_config.vsync],
        g_config.scale, g_config.systemD3D9 ? "system" : "game", g_config.tmus, g_config.tmuMB, g_config.fbMB,
        int(g_config.shaderCache), g_config.overlayBias, int(g_config.voodooLook), g_config.fpsLimit, g_config.cpus,
        int(g_config.dpiAware), g_config.texLinear ? "linear" : "game", g_config.anisotropy, g_config.log);
    FindLoaderLock();
    g_crashHandler = AddVectoredExceptionHandler(0, CrashLogger);  // 0: after the handlers registered first
    PatchExitImports();
}

void CrashLoggerRemove() {
    if (g_crashHandler) RemoveVectoredExceptionHandler(g_crashHandler);
    g_crashHandler = nullptr;
}

// ---------------------------------------------------------------- crashes and exits (dd2d9's)
//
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
    if (!nt) return;
    g_ldrLock = reinterpret_cast<LdrLockFn>(reinterpret_cast<void*>(GetProcAddress(nt, "LdrLockLoaderLock")));
    g_ldrUnlock = reinterpret_cast<LdrUnlockFn>(reinterpret_cast<void*>(GetProcAddress(nt, "LdrUnlockLoaderLock")));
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
        g_exitProcess = reinterpret_cast<ExitProcessFn>(reinterpret_cast<void*>(GetProcAddress(k32, "ExitProcess")));
        g_terminateProcess =
            reinterpret_cast<TerminateProcessFn>(reinterpret_cast<void*>(GetProcAddress(k32, "TerminateProcess")));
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

void Log(int level, const char* fmt, ...) {
    if (!g_logFile) return;
    EnterCriticalSection(&g_logLock);
    fprintf(g_logFile, "[%8lu %04lx] ", GetTickCount(), GetCurrentThreadId());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_logFile, fmt, ap);
    va_end(ap);
    fputc('\n', g_logFile);
    static DWORD last;
    DWORD now = GetTickCount();
    if (level <= 1 || now - last >= 100) {
        fflush(g_logFile);
        last = now;
    }
    LeaveCriticalSection(&g_logLock);
}

void LogCallFailed(const char* where) {
    const char* what = "an exception";
    if (std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) { what = x.what(); } catch (...) {
        }
    }
    // The first five logged, then every hundredth (a game out of memory fails call after call).
    static LONG failures;
    const LONG n = InterlockedIncrement(&failures);
    if (n <= 5 || n % 100 == 0) GL_LOG("%s failed: %s (%ld so far): what it did dropped", where, what, n);
}

// At process exit the other threads are gone, and one may have died holding the
// log lock: only flush if it is free, so exit can't hang.
void LogFlush(bool processExit) {
    if (!g_logFile) return;
    if (processExit) {
        if (!TryEnterCriticalSection(&g_logLock)) return;
    } else {
        EnterCriticalSection(&g_logLock);
    }
    // (A crash, or TerminateProcess, ends the process without this line.)
    if (processExit) fprintf(g_logFile, "[%8lu %04lx] the process exits\n", GetTickCount(), GetCurrentThreadId());
    fflush(g_logFile);
    if (!processExit) {  // unloaded while the process goes on: a later load opens the file again
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    LeaveCriticalSection(&g_logLock);
}

// ---------------------------------------------------------------- fpslimit= (dd2d9's)

namespace {
// Sleeps until QueryPerformanceCounter reaches `target`: a high-resolution waitable timer
// (Windows 10 1803 and later) for all but the last half millisecond, which is spun; without
// one, Sleep for all but the last ~1.5 ms. (Spinning the last 2 ms on Sleep(0) cost the game
// its only core with cpus=1.)
void SleepUntilQpc(int64_t target) {
    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    // One high-resolution timer per thread, closed with the thread. Without one (Windows
    // before 10 1803): Sleep, with the system's timer at 1 ms (asked once: at the default
    // 15.6 ms a Sleep(15) took 31 ms, and fpslimit=60 gave an erratic 32-64 fps).
    struct ThreadTimer {
        HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        ~ThreadTimer() {
            if (h) CloseHandle(h);
        }
    };
    thread_local ThreadTimer threadTimer;
    HANDLE timer = threadTimer.h;
    // (winmm.dll loaded only then: linked, it was loaded into every game.)
    static LONG periodSet;
    auto finePeriod = [] {
        if (InterlockedExchange(&periodSet, 1)) return;
        if (HMODULE mm = LoadLibraryW(L"winmm.dll"))
            if (auto begin = reinterpret_cast<UINT(WINAPI*)(UINT)>(
                    reinterpret_cast<void*>(GetProcAddress(mm, "timeBeginPeriod"))))
                begin(1);
    };
    if (!timer) finePeriod();
    for (;;) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const int64_t left = target - now.QuadPart;
        if (left <= 0) return;
        const double ms = double(left) * 1000.0 / double(freq.QuadPart);
        if (timer && ms > 0.6) {
            LARGE_INTEGER due;
            due.QuadPart = -int64_t((ms - 0.5) * 10000.0);  // relative, in 100 ns
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer, INFINITE);
                continue;
            }
            // (Refused: Sleep from here on, not a busy wait for the rest.)
            timer = nullptr;
            finePeriod();
        }
        if (!timer && ms > 2.0) Sleep(DWORD(ms - 1.5));
        // The last half millisecond: the processor offered to the process's other threads
        // meanwhile (with cpus=1 they share the game's one: its sound, a renderer's thread).
        else if (!SwitchToThread()) YieldProcessor();
    }
}
}  // namespace

// fpslimit=N: frames spaced 1/N s apart. A frame later than a whole period starts the
// count again (no burst of frames to catch up).
void LimitFrame() {
    if (g_config.fpsLimit <= 0) return;
    static int64_t next;
    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    const int64_t period = freq.QuadPart / g_config.fpsLimit;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!next || now.QuadPart > next + period) next = now.QuadPart;
    SleepUntilQpc(next);
    next += period;
}

bool OnWine() {
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return wine;
}

namespace {
// The display's refresh rate, asked again every few seconds (the game may switch modes).
// Called by the thread that swaps.
DWORD DisplayHz() {
    static DWORD hz, hzAt;
    const DWORD tick = GetTickCount();
    if (!hzAt || tick - hzAt > 5000) {
        DEVMODEW dm = {};
        dm.dmSize = sizeof(dm);
        hz = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1
                 ? dm.dmDisplayFrequency
                 : 60;
        hzAt = tick | 1;
    }
    return hz;
}
}  // namespace

// vsync=auto and grBufferSwap(N), N 2 or more: frames N refreshes apart. The swap waits for
// one refresh (D3DPRESENT_INTERVAL_ONE); the rest is waited here, from the display's rate
// (asked again every few seconds: the game may switch modes). A frame later than that starts
// the count again.
void LimitSwapInterval(int interval) {
    static int64_t next;
    static LARGE_INTEGER freq;
    if (interval < 2) {
        next = 0;
        return;
    }
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    const DWORD hz = DisplayHz();
    const int64_t period = freq.QuadPart * interval / hz;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    // (Less a tenth of a refresh: the swap's own wait for the refresh lines it up.)
    if (!next || now.QuadPart > next + period) next = now.QuadPart;
    SleepUntilQpc(next - freq.QuadPart / (10 * int64_t(hz)));
    next += period;
}

// ---------------------------------------------------------------- vsync under the compositor
// (dd2d9's, 1.5.0.) A windowed frame is shown at the desktop compositor's next pass whenever
// it is presented, so the pacing that matters is one frame a refresh, which gl2d9 keeps
// itself (PaceSwap): Direct3D 9's own windowed vsync makes Present wait for a vblank, and
// Intel's driver spins the CPU for it (with dd2d9, N.I.C.E. 2 on a UHD 620: Present 7-8 ms a
// frame, the game's own work slowed from 3-5 to 7-10 ms on the shared power budget, a frame
// now and then a refresh late; presented at once and paced, all 600 frames of 10 s on time).
// Here it is the game's own thread that Present held. Not under Wine, whose compositor isn't
// Windows' (Present's vsync as before), nor without one.
namespace {
using DwmTimingFn = HRESULT(WINAPI*)(HWND, DWM_TIMING_INFO*);
using DwmEnabledFn = HRESULT(WINAPI*)(BOOL*);
struct Dwm {
    DwmTimingFn timing = nullptr;
    DwmEnabledFn enabled = nullptr;
};
const Dwm& DwmFunctions() {
    static const Dwm dwm = [] {
        Dwm r;
        if (g_config.vsync == kVSyncOff) return r;
        if (OnWine()) return r;
        wchar_t path[MAX_PATH];
        const UINT n = GetSystemDirectoryW(path, MAX_PATH);
        if (!n || n >= MAX_PATH - 12) return r;
        lstrcatW(path, L"\\dwmapi.dll");
        const HMODULE m = LoadLibraryW(path);
        if (!m) return r;
        r.enabled =
            reinterpret_cast<DwmEnabledFn>(reinterpret_cast<void*>(GetProcAddress(m, "DwmIsCompositionEnabled")));
        r.timing =
            reinterpret_cast<DwmTimingFn>(reinterpret_cast<void*>(GetProcAddress(m, "DwmGetCompositionTimingInfo")));
        if (!r.enabled || !r.timing) r = Dwm();
        return r;
    }();
    return dwm;
}

// The compositor's clock: QueryPerformanceCounter's value at the last vblank, and the refresh
// period in its units. False with vsync=off, under Wine, while composition is off, or when
// the compositor won't tell.
bool CompositorClock(int64_t* vblank, int64_t* period) {
    const Dwm& dwm = DwmFunctions();
    if (!dwm.timing) return false;
    DWM_TIMING_INFO t = {};
    t.cbSize = sizeof(t);
    // (nullptr: the whole desktop's timing, as Windows 8.1 and later require; fails while
    // composition is off)
    if (FAILED(dwm.timing(nullptr, &t)) || !t.qpcRefreshPeriod || !t.qpcVBlank) return false;
    *vblank = int64_t(t.qpcVBlank);
    *period = int64_t(t.qpcRefreshPeriod);
    return true;
}
}  // namespace

bool CompositorPaced() {
    if (g_config.vsync == kVSyncOff) return false;
    const Dwm& dwm = DwmFunctions();
    BOOL on = FALSE;
    const bool paced = dwm.enabled && SUCCEEDED(dwm.enabled(&on)) && on;
    static volatile LONG logged = -1;  // what the log said last (-1: nothing yet)
    if (InterlockedExchange(&logged, paced) != LONG(paced))
        GL_LOG(paced ? "vsync: frames paced by gl2d9 to the desktop compositor's refresh"
                     : "vsync: Direct3D 9's (Wine, or no desktop compositor)");
    return paced;
}

// Frames `slots` refresh periods apart, on a schedule as fpslimit's: a frame late by less
// than a period doesn't move the next one (snapping to the vblank after it instead, as tried
// in dd2d9 with DwmFlush, had N.I.C.E. 2 two or three refreshes a frame for good, the game's
// timing catching up), and one later than that starts the schedule again. The schedule leans
// toward the compositor's vblanks, an eighth of the way a slot: the game starts its frame at
// one and its present is shown at the next, whatever the clocks' drift. Without the
// compositor's clock (Windows 7's turned off since the device was made), the display's rate
// gives the period, and nothing to lean to.
void PaceSwap(int slots) {
    static int64_t next;
    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    for (int i = 0; i < slots; i++) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        int64_t vblank = 0, period = 0;
        const bool clock = CompositorClock(&vblank, &period);
        if (!clock) period = freq.QuadPart / DisplayHz();
        int64_t due = next;
        if (!due || now.QuadPart > due + period) due = now.QuadPart;  // the first, or a whole period late
        if (clock) {
            int64_t off = ((due - vblank) % period + period) % period;  // due is off past a vblank
            if (off > period / 2) off -= period;                        // or -off before the next
            due -= off / 8;
        }
        SleepUntilQpc(due);
        next = due + period;
    }
}

}  // namespace gl2d9
