// What the log says of gl2d9's own: the settings (LogInit), calls that failed. (The log itself:
// shared/logfile.cpp and crashlog.cpp.)
#include "common.h"

#include <exception>

namespace gl2d9 {

void LogInit() {
    static const char* const kVersion[] = {"glide.dll (Glide 2.1)", "glide2x.dll (Glide 2.x)",
                                           "glide3x.dll (Glide 3.x)"};
    const std::string title = std::string("gl2d9 " GL2D9_VERSION ", as ") + kVersion[g_version];
    if (!OpenLog(g_config.log, g_config.logFile, title.c_str())) return;
    static const char* kDisplay[] = {"switch", "window", "borderless"};
    static const char* kStretch[] = {"aspect", "fill", "integer"};
    static const char* kVSync[] = {"auto", "on", "off"};
    static const char* kFilter[] = {"point", "linear", "sharp"};
    Log(1,
        "settings: display=%s stretch=%s filter=%s vsync=%s scale=%d d3d9=%s tmus=%d tmumemory=%d (0 = auto) "
        "fbmemory=%d "
        "d3d9ex=%d shadercache=%d overlaybias=%d voodoolook=%d fpslimit=%d cpus=%d dpiaware=%d texfilter=%s "
        "anisotropy=%d log=%d",
        kDisplay[g_config.display], kStretch[g_config.stretch], kFilter[g_config.filter], kVSync[g_config.vsync],
        g_config.scale, g_config.systemD3D9 ? "system" : "game", g_config.tmus, g_config.tmuMB, g_config.fbMB,
        int(g_config.d3d9Ex), int(g_config.shaderCache), g_config.overlayBias, int(g_config.voodooLook),
        g_config.fpsLimit, g_config.cpus, int(g_config.dpiAware), g_config.texLinear ? "linear" : "game",
        g_config.anisotropy, g_config.log);
    CrashLoggerInstall();
    PatchExitImports();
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

}  // namespace gl2d9
