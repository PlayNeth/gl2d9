// Configuration: the gl2d9.ini files and the GL2D9_INI / GL2D9_LOG environment variables.
#include "common.h"

namespace gl2d9 {

Config g_config;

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
    } else if (key == "d3d9ex") {
        onOff(&g_config.d3d9Ex);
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
    if (!ok) SettingIgnored(where, key, rawVal);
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
    ReadSettings(self, Apply);
    LogSettingFromEnv(&g_config.log, &g_config.logFile);
}

}  // namespace gl2d9
