// The DLL's entry point: the configuration and the log, before any Glide call.
#include "common.h"
#include "window.h"

namespace gl2d9 {
CRITICAL_SECTION g_lock;
Turns g_turns;
}  // namespace gl2d9

using namespace gl2d9;

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void* reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_lock);
        LoadConfig(inst);
        LogInit();
        MakeDpiAware(g_config.dpiAware);  // (before the game makes its first window, where Glide is loaded with it)
        if (!ApplyCpus()) DisableThreadLibraryCalls(inst);  // (threads announced only for cpus=)
    }
    if (reason == DLL_THREAD_ATTACH) PinNewThread();
    if (reason == DLL_PROCESS_DETACH) {
        if (!reserved) {  // unloaded while the process goes on: nothing may point into it
            PutBackExitImports();
            CrashLoggerRemove();
            WindowUnload();
            UndoCpusIfUnused();
        }
        LogFlush(reserved != nullptr);
    }
    return TRUE;
}
