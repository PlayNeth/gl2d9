// Configuration: the gl2d9.ini files and the GL2D9_INI / GL2D9_LOG environment variables.
#include "configint.h"

#include <cstdio>

namespace gl2d9 {

Config g_config;
std::wstring g_dllPath;
std::vector<std::wstring> g_iniLoaded;
std::vector<std::wstring> g_iniErrors;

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
    int b = 0;
    const bool isBool = ParseBool(v, &b);
    auto number = [&](int lo, int hi, int* field) {
        char* end = nullptr;
        const long x = strtol(v.c_str(), &end, 10);
        if (end == v.c_str() || *end || x < lo || x > hi) ok = false;
        else *field = int(x);
    };
    auto onOff = [&](bool* field) {
        if (isBool) *field = b != 0;
        else ok = false;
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
        if (v == "auto" || v == "game") g_config.vsync = kVSyncAuto;
        else if (isBool) g_config.vsync = b ? kVSyncOn : kVSyncOff;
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
        if (v == "off") g_config.fpsLimit = 0;
        else number(0, 1000, &g_config.fpsLimit);
    } else if (key == "cpus") {  // (on/true: one processor, the default; off/all/0: all of them)
        if (v == "all") g_config.cpus = 0;
        else if (isBool) g_config.cpus = b;
        else number(0, 64, &g_config.cpus);
    } else if (key == "texfilter") {
        if (v == "game" || v == "off" || v == "0") g_config.texLinear = false;
        else if (v == "linear" || v == "bilinear" || v == "on" || v == "1") g_config.texLinear = true;
        else ok = false;
    } else if (key == "anisotropy" || key == "af") {  // (0 off, 2 to 16)
        if (isBool && !b) g_config.anisotropy = 0;
        else number(2, 16, &g_config.anisotropy);
    } else if (key == "overlaybias") {
        if (isBool) g_config.overlayBias = b;
        else number(0, 4096, &g_config.overlayBias);
    } else if (key == "voodoolook") {
        onOff(&g_config.voodooLook);
    } else if (key == "filterresolutions") {
        onOff(&g_config.filterResolutions);
    } else if (key == "shadercache") {
        onOff(&g_config.shaderCache);
    } else if (key == "dpiaware") {
        onOff(&g_config.dpiAware);
    } else if (key == "log") {
        if (v == "2" || v == "trace") g_config.log = 2;
        else if (isBool) g_config.log = b;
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

}  // namespace gl2d9
