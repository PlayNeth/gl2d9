// The DLL's entry point: the configuration and the log, before any Glide call.
#include "common.h"
#include "window.h"

using namespace gl2d9;

extern "C" BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void* reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_lock);
        LoadConfig(inst);
        LogInit();
        MakeDpiAware();  // (before the game makes its first window, where Glide is loaded with it)
        ApplyCpus();
    }
    if (reason == DLL_PROCESS_DETACH) {
        if (!reserved) {  // unloaded while the process goes on: nothing may point into it
            CrashLoggerRemove();
            WindowUnload();
            UndoCpusIfUnused();
        }
        LogFlush(reserved != nullptr);
    }
    return TRUE;
}
