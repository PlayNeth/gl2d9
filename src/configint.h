// What the configuration, the log and the crash logger share (config.cpp, log.cpp, crashlog.cpp),
// with the helpers they use (util.cpp).
#pragma once
#include "common.h"

#include <cstdio>

namespace gl2d9 {

// Paths are handled as UTF-16 throughout: the ANSI APIs mangle folder names
// with characters outside the current code page (accents, CJK, ...).
constexpr size_t kPathMax = 32768;

// (util.cpp)
std::wstring ModulePath(HMODULE m);
std::wstring DirOf(const std::wstring& path);  // with its last slash
std::wstring BaseName(const std::wstring& path);
std::wstring Env(const wchar_t* name);
std::wstring FromUtf8(const std::string& s);
std::string Utf8(const std::wstring& w);

// (config.cpp)
extern std::wstring g_dllPath;                 // where this DLL was loaded from
extern std::vector<std::wstring> g_iniLoaded;  // config files that were read
extern std::vector<std::wstring> g_iniErrors;  // unknown keys / bad values

extern FILE* g_logFile;     // (log.cpp) null: nothing is logged
void CrashLoggerInstall();  // (crashlog.cpp) crashes logged from here on (log=1 and above)

}  // namespace gl2d9
