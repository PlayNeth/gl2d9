// Logging: the log file, opened (LogInit), written (Log) and closed.
#include "configint.h"

#include <share.h>

#include <cstdarg>
#include <exception>

namespace gl2d9 {

FILE* g_logFile = nullptr;
static CRITICAL_SECTION g_logLock;
int g_logLevel = 0;             // effective level (0 when no file could be opened)
static std::wstring g_logPath;  // log file actually opened

static void DebugMsg(const std::wstring& msg) {
    // Shown by Wine with WINEDEBUG=warn+seh (Wine 9) or +debugstr, and by DebugView on Windows,
    // even when no log file can be written.
    OutputDebugStringW((L"gl2d9: " + msg + L"\n").c_str());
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
    CrashLoggerInstall();
    PatchExitImports();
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

}  // namespace gl2d9
