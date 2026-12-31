project('gl2d9', 'cpp',
  version : '1.4.0',
  default_options : ['cpp_std=c++17', 'warning_level=2', 'buildtype=release', 'b_ndebug=if-release'])

cpp = meson.get_compiler('cpp')
if host_machine.system() != 'windows' or host_machine.cpu_family() != 'x86'
  error('gl2d9 targets 32-bit Windows; use --cross-file build-win32.txt')
endif

add_project_arguments('-Wno-unused-parameter', '-Wno-missing-field-initializers', '-msse2', '-mfpmath=sse',
  '-DGL2D9_VERSION="' + meson.project_version() + '"', '-DSHARED_NAME="' + meson.project_name() + '"', language : 'cpp')

win_deps = []
foreach lib : ['d3d9', 'gdi32', 'user32']
  win_deps += cpp.find_library(lib)
endforeach

static_link = ['-static', '-static-libgcc', '-static-libstdc++']

# Sanitizer builds, for testing (not for release): UndefinedBehaviorSanitizer stops at the first
# report, AddressSanitizer needs its runtime beside the Glide DLLs (libclang_rt.asan_dynamic-i386.dll,
# libc++.dll, libunwind.dll). Both keep their symbols.
san_args = []
if (get_option('ubsan') or get_option('asan')) and cpp.get_id() != 'clang'
  error('the sanitizer builds need Clang (llvm-mingw; for asan, its ucrt variant)')
endif
if get_option('ubsan')
  san_args += ['-fsanitize=undefined', '-fno-sanitize-recover=all']
endif
if get_option('asan')
  san_args += ['-fsanitize=address']
endif
if san_args.length() > 0
  san_args += ['-g', '-fno-omit-frame-pointer']
endif
strip_arg = san_args.length() > 0 ? [] : ['-s']

# What the three DLLs share: the emulated Voodoo and its renderer, and the entry points Glide 2
# and 3 have alike.
core = static_library('gl2d9core',
  'src/main.cpp', 'src/aa.cpp', 'src/api_common.cpp', 'src/config.cpp', 'src/core.cpp', 'src/cpus.cpp',
    'src/display.cpp', 'src/draw.cpp', 'src/exitlog.cpp', 'src/gu.cpp',
    'src/gu3df.cpp', 'src/gump.cpp', 'src/gutex.cpp', 'src/hook.cpp', 'src/lateshow.cpp', 'src/lfb.cpp',
    'src/lfbformat.cpp', 'src/log.cpp', 'src/pacing.cpp', 'src/present.cpp', 'src/render.cpp',
    'src/renderlfb.cpp', 'src/renderstate.cpp', 'src/rendertex.cpp', 'src/shader.cpp',
    'src/shadercache.cpp', 'src/state.cpp', 'src/stipple.cpp', 'src/targets.cpp', 'src/texmem.cpp',
    'src/turns.cpp', 'src/window.cpp',
  # (The same in dd2d9: shared/README.md.)
  'shared/clock.cpp', 'shared/crashlog.cpp', 'shared/dpi.cpp', 'shared/logfile.cpp', 'shared/settings.cpp',
    'shared/system.cpp', 'shared/threads.cpp',
  cpp_args : san_args,
  dependencies : win_deps)

# Glide 2.1 (Voodoo Graphics).
shared_library('glide', 'src/api2.cpp',
  name_prefix : '',
  cpp_args : ['-DGLIDE21'] + san_args,
  vs_module_defs : 'src/glide.def',
  link_whole : core,
  dependencies : win_deps,
  link_args : static_link + san_args + strip_arg,
  install : true)

# Glide 2.x (Voodoo 2).
shared_library('glide2x', 'src/api2.cpp',
  name_prefix : '',
  cpp_args : san_args,
  vs_module_defs : 'src/glide2x.def',
  link_whole : core,
  dependencies : win_deps,
  link_args : static_link + san_args + strip_arg,
  install : true)

# Glide 3.x.
shared_library('glide3x', 'src/api3.cpp',
  name_prefix : '',
  cpp_args : san_args,
  vs_module_defs : 'src/glide3x.def',
  link_whole : core,
  dependencies : win_deps,
  link_args : static_link + san_args + strip_arg,
  install : true)

# What a Glide DLL and the Voodoo under it answer and draw (tests/glideprobe.cpp). Built without SSE (the
# project's -msse2 undone): it is run on machines of the time, a Pentium II among them, where gl2d9
# itself doesn't run. (Marked for Windows 4.0: 98 doesn't start a program marked for a later one. With
# Windows' own printf, and without exceptions: the toolchain's are built with SSE2.)
old_cpu = ['-fno-exceptions', '-march=pentium', '-mno-sse2', '-mno-sse', '-mno-mmx', '-mfpmath=387', '-D__USE_MINGW_ANSI_STDIO=0']
old_windows = ['-Wl,--major-os-version=4', '-Wl,--minor-os-version=0', '-Wl,--major-subsystem-version=4',
               '-Wl,--minor-subsystem-version=0']
executable('glideprobe', 'tests/glideprobe.cpp', 'tests/glideprobe_api.cpp', 'tests/glideprobe_chip.cpp',
  'tests/glideprobe_texture.cpp', 'tests/glideprobe_three.cpp', 'tests/glidecall.cpp', 'tests/old_cpu.cpp',
  dependencies : [cpp.find_library('gdi32'), cpp.find_library('user32')],
  cpp_args : old_cpu,
  link_args : static_link + old_windows + ['-s'],
  win_subsystem : 'console,4.0',
  install : false)

# What Wine alone doesn't put gl2d9 through (tests/glidetest.cpp, with lossshim.dll as its d3d9.dll), and
# the turns at its lock.
executable('glidetest', 'tests/glidetest.cpp', 'tests/glidesoak.cpp', 'tests/glidebench.cpp', 'tests/glidecall.cpp',
  dependencies : [cpp.find_library('gdi32'), cpp.find_library('user32')],
  link_args : static_link + ['-s'],
  win_subsystem : 'console',
  install : false)
shared_library('lossshim', 'tests/lossshim.cpp',
  name_prefix : '',
  link_args : static_link + ['-s', '-Wl,--kill-at'],
  install : false)
executable('turnstest', 'tests/turnstest.cpp', 'src/turns.cpp',
  link_args : static_link + ['-s'],
  win_subsystem : 'console',
  install : false)
# The runner of all of these on Windows itself.
executable('wintests', 'tests/wintests.cpp',
  dependencies : [cpp.find_library('gdi32'), cpp.find_library('user32')],
  link_args : static_link + ['-s'],
  win_subsystem : 'console',
  install : false)
