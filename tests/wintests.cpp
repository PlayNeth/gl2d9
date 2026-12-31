// Runs gl2d9's test programs on Windows itself, as tools/runtests.sh does under Wine. (As dd2d9's.) A
// folder with this program, `bin` (tests/bin's programs, the build's DLLs, glidetest.exe,
// glideprobe.exe and turnstest.exe), `expected`, `voodoo1` and `voodoo2` (the folders in tests) and
// runs.txt (tests/runs.txt):
//
//   wintests [-ini "line;line"] [name ...]     all of them, or only those; the lines for every gl2d9.ini
//
// One run of each program in `bin`, stopped once it has printed what `expected` says, or, where it only
// draws, after six seconds, its screen saved; then runs.txt's, which end by themselves; then `speed3` and
// `speed3-dx9`, the speed test's numbers. Everything goes into results\\results.txt, and each run's own files
// into results\\<name>.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <regex>
#include <string>
#include <vector>

using Words = std::vector<std::string>;

static FILE* g_out;

static void Write(const char* text) {
    fputs(text, stdout);
    fflush(stdout);
    if (g_out) fputs(text, g_out), fflush(g_out);
}
static void Say(const char* fmt, ...) {
    char line[2048];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof(line), fmt, a);
    va_end(a);
    Write(line);
}

static bool OnWine() { return GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version") != nullptr; }

static Words Lines(const std::string& path) {
    Words out;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return out;
    std::string cur;
    for (int c; (c = fgetc(f)) != EOF;) {
        if (c == '\n') out.push_back(cur), cur.clear();
        else if (c != '\r') cur += char(c);
    }
    if (!cur.empty()) out.push_back(cur);
    fclose(f);
    return out;
}

struct Run {
    std::string name, command, ini, shim;
    bool own = false;   // says PASS and FAIL itself, and ends by itself
    bool show = false;  // its output wanted, not a count
};

static std::string Trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

template <class F>
static void EachFile(const std::string& dir, F f) {
    WIN32_FIND_DATAA d;
    const HANDLE h = FindFirstFileA((dir + "*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) f(std::string(d.cFileName));
    while (FindNextFileA(h, &d));
    FindClose(h);
}

static bool EndsIn(const std::string& s, const char* end) {
    const size_t n = strlen(end);
    return s.size() >= n && !_stricmp(s.c_str() + s.size() - n, end);
}
static bool IsProgram(const std::string& name) { return EndsIn(name, ".exe") || EndsIn(name, ".dll"); }

static std::string Program(const std::string& command) { return command.substr(0, command.find(' ')); }

// Whether `path` has every line of `expected` (regular expressions, each a whole line); the ones it lacks.
static bool Printed(const std::string& path, const Words& expected, std::string* missing) {
    const Words got = Lines(path);
    bool all = true;
    for (const std::string& e : expected) {
        if (e.empty()) continue;
        const std::regex want(e, std::regex::extended);
        bool found = false;
        for (const std::string& l : got) found = found || std::regex_match(l, want);
        if (!found && missing) *missing += "    not printed: " + e + "\n";
        all = all && found;
    }
    return all;
}

// The whole screen into a .bmp (what a program that only draws should show is for the eye).
static void SaveScreen(const std::string& path) {
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    void* bits = nullptr;
    const HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (b) {
        const HGDIOBJ old = SelectObject(dc, b);
        BitBlt(dc, 0, 0, w, h, screen, 0, 0, SRCCOPY);
        GdiFlush();
        const DWORD size = DWORD((w * 3 + 3) / 4 * 4) * DWORD(h);
        BITMAPFILEHEADER f = {};
        f.bfType = 0x4D42;
        f.bfOffBits = sizeof(f) + sizeof(bi.bmiHeader);
        f.bfSize = f.bfOffBits + size;
        if (FILE* out = fopen(path.c_str(), "wb")) {
            fwrite(&f, sizeof(f), 1, out);
            fwrite(&bi.bmiHeader, sizeof(bi.bmiHeader), 1, out);
            fwrite(bits, 1, size, out);
            fclose(out);
        }
        SelectObject(dc, old);
        DeleteObject(b);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

// Runs it in `dir` and waits, its own children with it (a job, ended with it): `seconds` at most, or
// until `done` says so. The exit code; 124 when it was stopped.
template <class F>
static DWORD Execute(const std::string& dir, const std::string& command, const std::string& shim, DWORD seconds,
                     F done) {
    SetEnvironmentVariableA("SHIM", shim.empty() ? nullptr : shim.c_str());
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    const HANDLE out =
        CreateFileA((dir + "out.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr);
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = out;
    PROCESS_INFORMATION pi = {};
    std::string cmd = "\"" + dir + Program(command) + ".exe\"" + command.substr(Program(command).size());
    const HANDLE job = CreateJobObjectA(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    DWORD code = DWORD(-1);
    // (Windows 7 has no job within a job, and may have put this program in one: out of that, if it lets us;
    // else the program alone is ended.)
    const auto create = [&](DWORD flags) {
        return CreateProcessA(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | flags,
                              nullptr, dir.c_str(), &si, &pi);
    };
    if (create(CREATE_BREAKAWAY_FROM_JOB) || create(0)) {
        const bool inJob = AssignProcessToJobObject(job, pi.hProcess) != FALSE;
        AllowSetForegroundWindow(pi.dwProcessId);
        ResumeThread(pi.hThread);
        const DWORD start = GetTickCount();
        code = 124;
        while (GetTickCount() - start < seconds * 1000) {
            if (WaitForSingleObject(pi.hProcess, 200) == WAIT_OBJECT_0) {
                GetExitCodeProcess(pi.hProcess, &code);
                break;
            }
            if (GetTickCount() - start > 2000 && done()) break;
        }
        if (code == 124) SaveScreen(dir + "screen.bmp");
        if (inJob) TerminateJobObject(job, 1);
        else TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(job);
    CloseHandle(out);
    ChangeDisplaySettingsA(nullptr, 0);  // (one stopped in a display mode of its own)
    return code;
}

// A log of many megabytes cut to its start and end.
static void Trim(const std::string& path) {
    constexpr long kKeep = 256 * 1024;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    std::string start(kKeep, 0), end(kKeep, 0);
    bool whole = size <= 4 * kKeep;
    if (!whole) {
        fseek(f, 0, SEEK_SET);
        whole = fread(&start[0], 1, kKeep, f) != kKeep || fseek(f, -kKeep, SEEK_END) ||
                fread(&end[0], 1, kKeep, f) != kKeep;
    }
    fclose(f);
    if (whole) return;
    f = fopen(path.c_str(), "wb");
    if (!f) return;
    fwrite(start.data(), 1, start.size(), f);
    fprintf(f, "\r\n... (%ld bytes left out here by wintests)\r\n", size - 2 * kKeep);
    fwrite(end.data(), 1, end.size(), f);
    fclose(f);
}

static void Tail(const std::string& path, const char* name, size_t lines) {
    const Words l = Lines(path);
    if (l.empty()) return;
    Say("    %s:\n", name);
    for (size_t i = l.size() > lines ? l.size() - lines : 0; i < l.size(); i++) Say("      %.240s\n", l[i].c_str());
}

static std::string g_ini;  // the lines for every run

// True: as it should be.
static bool Do(const Run& r) {
    if (r.shim == "fifo" && !OnWine()) {
        Say("%-14s skip         (Wine only)\n", r.name.c_str());
        return true;
    }
    const std::string bin = "bin\\", dir = "results\\" + r.name + "\\";
    CreateDirectoryA(dir.c_str(), nullptr);
    EachFile(dir, [&](const std::string& n) { DeleteFileA((dir + n).c_str()); });  // (an earlier run's)
    EachFile(bin, [&](const std::string& n) {
        if (EndsIn(n, ".dll") && _stricmp(n.c_str(), "lossshim.dll"))
            CopyFileA((bin + n).c_str(), (dir + n).c_str(), FALSE);
    });
    const std::string exe = Program(r.command) + ".exe";
    CopyFileA((bin + exe).c_str(), (dir + exe).c_str(), FALSE);
    if (exe == "glideprobe.exe") {  // (the answers it compares with)
        for (const std::string theirs : {"voodoo1\\", "voodoo2\\"}) {
            CreateDirectoryA((dir + theirs).c_str(), nullptr);
            EachFile(theirs,
                     [&](const std::string& n) { CopyFileA((theirs + n).c_str(), (dir + theirs + n).c_str(), FALSE); });
        }
    }
    if (!r.shim.empty()) CopyFileA((bin + "lossshim.dll").c_str(), (dir + "d3d9.dll").c_str(), FALSE);
    if (FILE* f = fopen((dir + "gl2d9.ini").c_str(), "wb")) {
        fprintf(f, "[gl2d9]\nlog=1\n");
        for (const char c : g_ini + ";" + r.ini + (r.shim.empty() ? ";" : ";d3d9=game;")) fputc(c == ';' ? '\n' : c, f);
        fclose(f);
    }
    printf("%s...\r", r.name.c_str());
    fflush(stdout);
    const Words expected = r.own ? Words() : Lines("expected\\" + Program(r.command) + ".txt");
    const DWORD start = GetTickCount();
    const DWORD code = Execute(dir, r.command, r.shim,
                               r.own              ? (r.command.find(" soak") != std::string::npos ? 900 : 400)
                               : expected.empty() ? 6
                                                  : 30,
                               [&] { return !expected.empty() && Printed(dir + "out.txt", expected, nullptr); });
    const unsigned took = unsigned((GetTickCount() - start + 500) / 1000);
    const Words got = Lines(dir + "out.txt");
    std::string wrong;
    char line[512];
    int pass = 0, fail = 0, skip = 0;
    if (r.own) {
        bool ended = false;
        for (const std::string& l : got) {
            pass += !l.compare(0, 4, "PASS"), fail += !l.compare(0, 4, "FAIL"), skip += !l.compare(0, 4, "SKIP");
            ended = ended || !l.compare(0, 3, "== ");
            if (!l.compare(0, 4, "FAIL") || !l.compare(0, 4, "SKIP")) wrong += "    " + l + "\n";
        }
        if (!ended || code == 124)
            snprintf(line, sizeof(line), "    it didn't get to its end (exit code 0x%lx)\n", code), wrong += line,
                fail++;
        else if (code && !fail)
            snprintf(line, sizeof(line), "    ended with exit code 0x%lx\n", code), wrong += line, fail++;
    } else {
        fail += !Printed(dir + "out.txt", expected, &wrong);
        if (code != 0 && code != 124)
            snprintf(line, sizeof(line), "    ended with exit code 0x%lx\n", code), wrong += line, fail++;
    }
    if (Program(r.command) != "turnstest" && (!skip || pass)) {
        // (9Ex unless turned off, or not to be had.)
        const std::string want = r.shim == "noex" || (g_ini + r.ini).find("d3d9ex=off") != std::string::npos
                                     ? "D3D9 device: "
                                     : "D3D9Ex device: ";
        std::string made;
        for (const std::string& l : Lines(dir + "gl2d9.log"))
            if (made.empty() && l.find(" device: ") != std::string::npos && l.find("D3D9") != std::string::npos)
                made = l;
        if (made.find(want) == std::string::npos)
            wrong += "    no \"" + want + "\" in gl2d9.log" + (made.empty() ? "" : ": " + made) + "\n", fail++;
    }
    const Words shim = Lines(dir + "lossshim.txt");
    if (!r.shim.empty() && shim.empty()) wrong += "    lossshim.dll wasn't the d3d9.dll in use\n", fail++;
    for (const std::string& l : shim)  // (where it crashed: a violation somebody handles is none of ours)
        if (fail && !l.compare(0, 6, "access")) wrong += "    lossshim.txt: " + l + "\n";
    Say("%-14s %s %4u s", r.name.c_str(), fail ? "FAIL" : skip && !pass ? "skip" : "pass", took);
    if (r.own) Say("  (%d pass, %d fail)", pass, fail);
    else Say("  (%s)", expected.empty() ? "drew: results\\<name>\\screen.bmp" : "read back");
    Write(("\n" + wrong).c_str());
    if (r.show)
        for (const std::string& l : got) Say("    %s\n", l.c_str());
    if (fail) Tail(dir + "out.txt", "out.txt", 12), Tail(dir + "gl2d9.log", "gl2d9.log", 25);
    EachFile(dir, [&](const std::string& n) {
        if (EndsIn(n, ".shaders")) DeleteFileA((dir + n).c_str());
        if (EndsIn(n, ".bmp")) return;
        if (!IsProgram(n)) return Trim(dir + n);
        // (A program just ended may be held a moment longer, by a virus scanner.)
        for (int i = 0; i < 20 && !DeleteFileA((dir + n).c_str()); i++) Sleep(100);
    });
    for (const std::string theirs : {"voodoo1\\", "voodoo2\\"}) {
        EachFile(dir + theirs, [&](const std::string& n) { DeleteFileA((dir + theirs + n).c_str()); });
        RemoveDirectoryA((dir + theirs).c_str());
    }
    return !fail;
}

static void Machine() {
    OSVERSIONINFOW v = {};
    v.dwOSVersionInfoSize = sizeof(v);
    const HMODULE nt = GetModuleHandleA("ntdll.dll");
    typedef LONG(WINAPI * VersionFn)(OSVERSIONINFOW*);
    if (const auto f = reinterpret_cast<VersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")))) f(&v);
    Say("Windows %lu.%lu.%lu%s\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, OnWine() ? " (Wine)" : "");
    DISPLAY_DEVICEA d = {};
    d.cb = sizeof(d);
    for (DWORD i = 0; EnumDisplayDevicesA(nullptr, i, &d, 0); i++) {
        if (!(d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        DEVMODEA m = {};
        m.dmSize = sizeof(m);
        EnumDisplaySettingsA(d.DeviceName, ENUM_CURRENT_SETTINGS, &m);
        Say("%s: %s, %lux%lu at %ld,%ld, %lu bits, %lu Hz\n", d.DeviceName, d.DeviceString, m.dmPelsWidth,
            m.dmPelsHeight, m.dmPosition.x, m.dmPosition.y, m.dmBitsPerPel, m.dmDisplayFrequency);
    }
    HDC dc = GetDC(nullptr);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    Say("%d DPI, %lu processors\n\n", GetDeviceCaps(dc, LOGPIXELSX), si.dwNumberOfProcessors);
    ReleaseDC(nullptr, dc);
}

// The programs only runs.txt runs, which say PASS and FAIL themselves.
static bool Own(const std::string& name) { return name == "glidetest" || name == "turnstest" || name == "glideprobe"; }

int main(int argc, char** argv) {
    // (The real DPI and pixels, for Machine.)
    if (const auto f = reinterpret_cast<BOOL(WINAPI*)()>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDPIAware"))))
        f();
    // (Everything beside this program, by names from there: its own folder's may hold any letters.)
    static wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    if (wchar_t* slash = wcsrchr(path, L'\\')) *slash = 0, SetCurrentDirectoryW(path);
    std::vector<Run> runs;
    EachFile("bin\\", [&](const std::string& n) {
        const std::string name = n.substr(0, n.find('.'));
        // (focus.exe waits for what glidetest focus does itself.)
        if (!EndsIn(n, ".exe") || Own(name) || name == "focus") return;
        Run r;
        r.name = r.command = name;
        runs.push_back(r);
    });
    for (const std::string& line : Lines("runs.txt")) {
        if (line.empty() || line[0] == '#') continue;
        std::string part[4];
        size_t at = 0;
        for (std::string& p : part) {
            const size_t end = std::min(line.find('|', at), line.size());
            p = Trimmed(line.substr(at, end - at));
            at = std::min(end + 1, line.size());
        }
        Run r;
        r.name = part[0], r.command = part[1], r.ini = part[2], r.shim = part[3];
        r.own = Own(Program(r.command));
        runs.push_back(r);
    }
    for (const char* ini : {"", "d3d9ex=off"}) {
        Run r;
        r.name = *ini ? "speed3-dx9" : "speed3", r.command = "glidetest 3 bench 2", r.own = r.show = true;
        r.ini = std::string("vsync=off;") + ini;
        runs.push_back(r);
    }
    if (GetFileAttributesA("bin\\glide2x.dll") == INVALID_FILE_ATTRIBUTES || Lines("runs.txt").empty()) {
        printf("runs.txt, expected and the bin folder belong beside this program.\n");
        return 2;
    }
    int first = 1;
    if (argc > 2 && !strcmp(argv[1], "-ini")) g_ini = argv[2], first = 3;
    CreateDirectoryA("results", nullptr);
    g_out = fopen("results\\results.txt", "w");
    if (!g_out) {
        printf("results can't be written to.\n");
        return 2;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
                 SEM_NOOPENFILEERRORBOX);  // (its children have it too)
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
    Machine();
    int done = 0, bad = 0;
    for (const Run& r : runs) {
        bool wanted = argc <= first;
        for (int i = first; i < argc; i++) wanted |= r.name == argv[i];
        if (!wanted) continue;
        done++;
        bad += !Do(r);
    }
    Say("\n== %d runs, %d of them with something to look at\n", done, bad);
    fclose(g_out);
    return done && !bad ? 0 : 1;
}
