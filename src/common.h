// gl2d9 - 3dfx Glide (2.1, 2.x, 3.x) on top of Direct3D 9.
// Shared declarations: configuration, logging, the global lock.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace gl2d9 {

enum { kDisplaySwitch, kDisplayWindow, kDisplayBorderless };
enum { kVSyncAuto, kVSyncOn, kVSyncOff };

// Which Glide this DLL is (the name it was built as): what it reports and exports.
enum GlideVersion { kGlide21, kGlide2x, kGlide3x };
extern GlideVersion g_version;

struct Config {
    int display = kDisplayBorderless;  // switch: real mode switch; window; borderless: the screen covered, scaled
    int stretch = 0;                   // window & borderless scaling: 0 aspect, 1 fill, 2 integer
    int filter = 1;                    // the frame scaled to the screen: 0 point, 1 linear, 2 sharp
    int vsync = kVSyncAuto;            // auto: grBufferSwap's interval (0: at once); on / off: forced
    int scale = 1;                     // the game's resolution drawn N times larger on the GPU (1-8)
    bool systemD3D9 = true;            // Windows' own d3d9.dll, not one in the game folder (DXVK)
    int tmuMB = 0;                     // texture memory a TMU reports (and games can use), MB; 0 = auto
    int fbMB = 4;                      // frame buffer memory reported, MB
    int tmus = 2;                      // texture units reported (1 or 2, every Glide)
    bool shaderCache = true;           // compiled shaders kept in gl2d9.shaders (no compiling next time)
    bool filterResolutions = true;     // resolution lists games carry themselves: the monitor's only
    bool voodooLook = false;           // the picture shown dithered to 16 bits, as the Voodoo's was
    int overlayBias = 1;               // passes laid on drawn surfaces pulled forward N depth steps (shader.cpp)
    int fpsLimit = 0;                  // frames per second at most (0: off), paced at the buffer swap
    int cpus = 1;                      // processors the game runs on (0: all): one, as the games' PCs had
    bool dpiAware = true;              // the process handles the display's scaling itself (dpi.cpp)
    bool texLinear = false;            // point-filtered textures drawn bilinear (cut-outs keep theirs)
    int anisotropy = 0;                // anisotropic filtering on smoothly filtered textures (0, 2-16)
    int log = 0;                       // 0 off, 1 info, 2 trace (every call)
    std::wstring logFile;              // empty: gl2d9.log next to the game's executable
};
extern Config g_config;
void LoadConfig(HMODULE self);  // (config.cpp)
// dpi.cpp. MakeDpiAware: dpiaware=, once, as the DLL is loaded (after LogInit: logged).
// WindowDpi: the scaling of the window's monitor, 96 where Windows scales the process.
void MakeDpiAware();
UINT WindowDpi(HWND h);
void AdjustWindowRectForDpi(RECT* r, DWORD style, bool menu, DWORD exStyle, UINT dpi);
// Where the shader cache goes: beside this DLL, or (that folder not writable) in
// %LOCALAPPDATA%\gl2d9 under the game's name. Empty: nowhere.
std::wstring ShaderCachePath();

// (util.cpp) Running under Wine (ntdll's wine_get_version), asked once.
bool OnWine();
// Windows' own DLL of that name, loaded by its path in the system folder. Null: not there.
HMODULE LoadSystemDll(const wchar_t* name);
// A function of a module's (which may be null), null if it has none of that name.
template <class Fn>
Fn Proc(HMODULE m, const char* name) {
    return m ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}

// cpus.cpp. ApplyCpus: cpus=, the game's threads pinned (after LogInit: logged); whether they
// are, and PinNewThread is to be called for each new one (DLL_THREAD_ATTACH).
bool ApplyCpus();
void PinNewThread();
void CpusGlideUsed();     // grSstWinOpen: the game uses Glide (cpus= stays when the DLL goes)
void UndoCpusIfUnused();  // DLL unloaded, the process going on: cpus= undone if Glide went unused
// pacing.cpp.
int64_t QpcNow();  // QueryPerformanceCounter
int64_t QpcFrequency();
void SleepUntilQpc(int64_t target);    // until QpcNow reaches it
DWORD DisplayHz();                     // the display's refresh rate
void LimitFrame();                     // fpslimit=: waits out the rest of the frame's time (at the buffer swap)
void LimitSwapInterval(int interval);  // vsync=auto: grBufferSwap(2 or more), frames that many refreshes apart
// Vsync under the desktop compositor: Present doesn't wait, gl2d9 paces the frames.
// CompositorPaced: whether it does (asks the compositor each time, logs a change; false with
// vsync=off and under Wine). PaceSwap: after a present, waits for the next frame's slot,
// `slots` refreshes on (the thread that swaps, without the lock).
bool CompositorPaced();
void PaceSwap(int slots);

// ---------------------------------------------------------------- logging (log.cpp, crashlog.cpp)
void LogInit();
void Log(int level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
extern int g_logLevel;  // read at every log and trace site: inline
inline int LogLevel() { return g_logLevel; }
void LogFlush(bool processExit);
void CrashLoggerRemove();   // before the DLL is unloaded (FreeLibrary)
void PatchExitImports();    // log=1: ExitProcess and TerminateProcess logged from the game's modules (again: new ones)
void PutBackExitImports();  // before the DLL is unloaded (FreeLibrary): the import slots it patched given back

#define GL_LOG(...)                                                 \
    do {                                                            \
        if (::gl2d9::LogLevel() >= 1) ::gl2d9::Log(1, __VA_ARGS__); \
    } while (0)
#define GL_TRACE(...)                                               \
    do {                                                            \
        if (::gl2d9::LogLevel() >= 2) ::gl2d9::Log(2, __VA_ARGS__); \
    } while (0)
// Logs the first call of an unimplemented or partially implemented path.
#define GL_STUB(what)                 \
    do {                              \
        static bool once_;            \
        if (!once_) {                 \
            once_ = true;             \
            GL_LOG("stub: %s", what); \
        }                             \
    } while (0)

// ---------------------------------------------------------------- global lock
// Glide is single-threaded by contract, but the window procedure (focus changes) and the
// presentation of a frame can meet a game's rendering thread: every entry point that
// touches the device or the state takes this.
extern CRITICAL_SECTION g_lock;  // (main.cpp)
struct Guard {
    Guard() { EnterCriticalSection(&g_lock); }
    ~Guard() { LeaveCriticalSection(&g_lock); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

// An export's call that failed with a C++ exception (memory run out: a 32-bit game's address
// space, Unreal's): logged, what it left half done dropped, and the call returned as failed.
// The exception must not reach the game: it can't unwind through the game's frames (the game
// aborted, "requested the Runtime to terminate"). Called from the export's handler, after
// the lock was released by unwinding. With a value: that returned (the call's failure).
void CallFailed(const char* where);
// Its log line only (log.cpp): for a handler that may not wait for the lock (the window
// procedure, on the window's thread) and whose failure isn't the renderer's.
void LogCallFailed(const char* where);
template <class T>
T CallFailed(const char* where, T value) {
    CallFailed(where);
    return value;
}
// A Glide export: GLAPI FxBool grFoo(...) try { ENTRY("grFoo"); ... } catch (...) { return
// CallFailed(__func__, FXFALSE); }. ENTRY takes gl2d9's lock for the call (released before the
// handler runs, by unwinding) and traces it.
#define GLAPI extern "C" __attribute__((stdcall))
#define ENTRY(name)        \
    ::gl2d9::Guard guard_; \
    GL_TRACE("%s", name)

}  // namespace gl2d9
