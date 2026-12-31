#!/bin/bash
# Runs gl2d9's test programs (tests/glide2, tests/glide3) under Wine with a build's DLLs, each
# in a fresh folder, and says which read back the values they should.
#
#   tools/runtests.sh [build folder [results folder]]       (defaults: build, build/testruns)
#
# The programs must be built first (GLIDE_SRC=/path/to/glide tests/build.sh); with GLIDE_SRC
# set and tests/bin missing, this script builds them.
#
# A program whose printed lines are in tests/expected/<name>.txt (extended regular expressions,
# one line each, all to be found in what it prints) passes or fails by them. The others only
# draw: they pass by running without a crash, and what they drew is for the eye. Where
# ImageMagick's `import` is there, each program's screen is saved as <results>/<name>.png
# (tests/README.md says what each should show).
#
# wine is taken from PATH and the prefix from WINEPREFIX. Without DISPLAY, or with XVFB=1, each
# run gets an X server of its own from xvfb-run (SCREEN=WxHxD, 1280x720x24). WAIT: seconds a
# program draws before its screen is saved and it is stopped (6); one with expected lines is
# given up to 30 seconds to print them all. INI: more lines for
# gl2d9.ini (log=1 is there). ONLY="name ..." runs just those.
# FRESH=1 ends every program of the prefix after each run (a prefix for the tests alone), which is
# quicker: else what Wine keeps running is waited for, half a minute at most.
#
# Then the runs tests/runs.txt lists: a game's threads, lost devices (lossshim.dll loses them, in front
# of Direct3D 9), a soak. (Built with gl2d9: glidetest, turnstest, lossshim.) They say PASS and FAIL
# themselves, and end by themselves (T: seconds they are given: 400, a soak 900).
#
# D3D9DLL=/path/to/d3d9.dll runs all of it on that Direct3D 9 in place of Wine's (DXVK's 32-bit one);
# the soak is left out then: DXVK keeps some address space of every device released.
# Exit code: 0 when nothing failed.
#
# Not run: focus (it waits for focus changes made from outside: by hand, see tests/README.md).
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
B=$(cd "${1:-build}" 2>/dev/null && pwd) || { echo "no build folder: ${1:-build}" >&2; exit 2; }
O=${2:-$B/testruns}
mkdir -p "$O" && O=$(cd "$O" && pwd) || exit 2
[ -f "$B/glide2x.dll" ] && [ -f "$B/glide3x.dll" ] || { echo "$B: no glide2x.dll and glide3x.dll (build first)" >&2; exit 2; }
if ! ls "$here"/tests/bin/*.exe >/dev/null 2>&1; then
    [ -n "${GLIDE_SRC:-}" ] || { echo "no test programs in tests/bin: GLIDE_SRC=/path/to/glide tests/build.sh" >&2; exit 2; }
    sh "$here/tests/build.sh" || exit 2
fi
command -v wine >/dev/null || { echo "wine not found" >&2; exit 2; }
X=()
if [ -z "${DISPLAY:-}" ] || [ "${XVFB:-0}" = 1 ]; then
    command -v xvfb-run >/dev/null || { echo "no DISPLAY and no xvfb-run" >&2; exit 2; }
    X=(xvfb-run -a -s "-screen 0 ${SCREEN:-1280x720x24}")
fi
export WINEDEBUG=${WINEDEBUG:--all}
bad=0
pass=0

# (Inside the run's X server.) The program drawing for WAIT seconds, or until it has printed
# every line of $2 (30 seconds at most), its screen saved, then stopped; its exit code if it
# ended by itself, 124 if it was stopped.
one='
wine "$1.exe" "${@:3}" > out.txt 2> err.txt &
p=$!
n=0
printed() {
    [ -f "$2" ] || return 1
    while IFS= read -r line; do
        [ -z "$line" ] || tr -d "\\r" < out.txt | grep -q -x -E -- "$line" || return 1
    done < "$2"
}
while kill -0 $p 2>/dev/null; do
    sleep 0.1
    n=$((n + 1))
    if [ -f "$2" ]; then
        [ $n -ge 300 ] && break
        [ $n -ge 20 ] && [ $((n % 5)) = 0 ] && printed "$@" && break
    elif [ $n -ge $(( ${WAIT:-6} * 10 )) ]; then
        break
    fi
done
command -v import >/dev/null && import -window root "$1.png" 2>/dev/null
if kill -0 $p 2>/dev/null; then kill $p; wait $p 2>/dev/null; exit 124; fi
wait $p
'

# A fresh folder for run $1 ($d): the DLLs, the program $2, gl2d9.ini with the lines $3, and with a
# SHIM ($4, "loss" for none of its words) lossshim.dll in front of Direct3D 9.
folder() {
    d=$O/$1
    rm -rf "$d"
    mkdir -p "$d"
    cp "$2" "$B"/*.dll "$d"/  # (the Glide DLLs, and a sanitizer build's runtime)
    rm -f "$d/lossshim.dll"
    case $2 in *glideprobe.exe) cp -r "$here"/tests/voodoo[12] "$d/" ;; esac  # (the answers it compares with)
    printf '[gl2d9]\nlog=1\n%s\n%s\n' "${INI:-}" "$3" > "$d/gl2d9.ini"
    export WINEDLLOVERRIDES="mscoree=;mshtml="
    if [ -n "$4" ]; then
        cp "$B/lossshim.dll" "$d/d3d9.dll"
        [ -z "${D3D9DLL:-}" ] || cp "$D3D9DLL" "$d/d3d9real.dll"
    elif [ -n "${D3D9DLL:-}" ]; then
        cp "$D3D9DLL" "$d/d3d9.dll"
    fi
    if [ -f "$d/d3d9.dll" ]; then
        echo 'd3d9=game' >> "$d/gl2d9.ini"
        WINEDLLOVERRIDES="$WINEDLLOVERRIDES;d3d9=n,b"
    fi
}
wanted() { [ -z "${ONLY:-}" ] || [[ " $ONLY " == *" $1 "* ]]; }

# Run $1 done ($2: what it is), with exit code $code: whether it passed, said and counted. $3: the
# lines it should have printed; empty: it says PASS and FAIL itself. $4: its SHIM.
judge() {
    # (The run's last processes gone before the next. The desktop's own stay on a while after their X
    # server went.)
    if [ "${FRESH:-0}" = 1 ]; then wineserver -k; else timeout 30 wineserver -w; fi 2>/dev/null
    tr -d '\r' < "$d/out.txt" > "$d/printed.txt" 2>/dev/null
    local result=pass note= wrong= line
    if [ "$code" != 0 ] && [ "$code" != 124 ]; then
        result=FAIL
        note=" (ended with exit code $code)"
    elif [ "$1" != turns ] && ! grep -Eq 'D3D9(Ex)? device' "$d/gl2d9.log" 2>/dev/null; then
        result=FAIL
        note=" (no Direct3D 9 device in gl2d9.log)"
        grep -q '^SKIP' "$d/printed.txt" && result=skip note=
    fi
    if [ -f "$3" ]; then
        while IFS= read -r line; do
            [ -n "$line" ] || continue
            grep -q -x -E -- "$line" "$d/printed.txt" || wrong="$wrong    not printed: $line"$'\n'
        done < "$3"
    elif [ -z "$3" ]; then
        wrong=$(grep -E '^FAIL' "$d/printed.txt" | sed 's/^/    /')
        [ -z "$wrong" ] || wrong=$wrong$'\n'
        grep -q '^== [0-9]* failure' "$d/printed.txt" || wrong="$wrong    it didn't get to its end"$'\n'
    fi
    if [ -n "$4" ] && ! grep -q loaded "$d/lossshim.txt" 2>/dev/null; then wrong="$wrong    lossshim.dll wasn't the d3d9.dll in use"$'\n'; fi
    # (9Ex unless turned off, or not to be had.)
    line='D3D9Ex device'
    if [[ $4 == *noex* ]] || grep -q '^d3d9ex=off' "$d/gl2d9.ini"; then line='D3D9 device'; fi
    if [ "$result" = pass ] && [ "$1" != turns ] && ! grep -Eo 'D3D9(Ex)? device' "$d/gl2d9.log" | head -1 | grep -qx "$line"; then
        wrong="$wrong    not on a $line"$'\n'
    fi
    [ -z "$wrong" ] || result=FAIL
    # (Where it crashed: a violation somebody handles is none of ours.)
    [ "$result" != FAIL ] || wrong="$wrong$(grep -s -m 1 '^access violation' "$d/lossshim.txt" | sed 's/^/    /')"
    printf '%-12s %s  %s%s\n' "$1" "$2" "$result" "$note"
    if [ -n "$wrong" ]; then
        printf '%s\n' "${wrong%$'\n'}"
        [ -z "$3" ] || grep -v -E 'libEGL|VkInstanceCreateInfo|X connection' "$d/printed.txt" | head -12 | sed 's/^/    printed:     /'
    fi
    if [ "$result" = FAIL ]; then bad=$((bad + 1)); elif [ "$result" = pass ]; then pass=$((pass + 1)); else skipped=$((${skipped:-0} + 1)); fi
}

for exe in "$here"/tests/bin/*.exe; do
    name=$(basename "$exe" .exe)
    [ "$name" = focus ] && continue
    wanted "$name" || continue
    folder "$name" "$exe" '' ''
    expected=$here/tests/expected/$name.txt
    kind='drew     '
    [ ! -f "$expected" ] || kind='read back'
    (cd "$d" && ${X[@]+"${X[@]}"} bash -c "$one" run "$name" "$expected")
    code=$?
    judge "$name" "$kind" "$expected" ''
done

while IFS='|' read -r name command ini shim <&3; do
    read -r name <<< "$name"  # (without its spaces)
    read -r -a command <<< "$command"
    read -r ini <<< "$ini"
    read -r shim <<< "$shim"
    case $name in ''|'#'*) continue ;; esac
    wanted "$name" || continue
    if [ -n "${D3D9DLL:-}" ] && [[ $name == soak* ]] && [ -z "${ONLY:-}" ]; then continue; fi
    exe=$here/tests/bin/${command[0]}.exe
    expected=$here/tests/expected/${command[0]}.txt
    if [ ! -f "$exe" ]; then exe=$B/${command[0]}.exe expected=; fi
    if [ ! -f "$exe" ]; then
        printf '%-12s not built (%s)\n' "$name" "$exe"
        bad=$((bad + 1))
        continue
    fi
    folder "$name" "$exe" "${ini//;/$'\n'}" "$shim"
    export SHIM=$shim
    if [ -n "$expected" ]; then
        (cd "$d" && ${X[@]+"${X[@]}"} bash -c "$one" run "${command[0]}" "$expected" "${command[@]:1}")
    else
        (cd "$d" && ${X[@]+"${X[@]}"} timeout "${T:-$([[ $name == soak* ]] && echo 900 || echo 400)}" wine "./${command[0]}.exe" "${command[@]:1}" > out.txt 2> err.txt)
    fi
    code=$?
    if [ -z "$expected" ]; then judge "$name" 'did      ' '' "$shim"; else judge "$name" 'read back' "$expected" "$shim"; fi
done 3< "$here/tests/runs.txt"
echo "$pass passed, $bad failed; results in $O"
[ "$bad" = 0 ] && [ $((pass + ${skipped:-0})) != 0 ]
