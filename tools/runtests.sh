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
export WINEDLLOVERRIDES="mscoree=;mshtml="
bad=0
pass=0

# (Inside the run's X server.) The program drawing for WAIT seconds, or until it has printed
# every line of $2 (30 seconds at most), its screen saved, then stopped; its exit code if it
# ended by itself, 124 if it was stopped.
one='
wine "$1.exe" > out.txt 2> err.txt &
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

for exe in "$here"/tests/bin/*.exe; do
    name=$(basename "$exe" .exe)
    [ "$name" = focus ] && continue
    if [ -n "${ONLY:-}" ] && ! [[ " $ONLY " == *" $name "* ]]; then continue; fi
    d=$O/$name
    rm -rf "$d"
    mkdir -p "$d"
    cp "$exe" "$B"/*.dll "$d"/  # (the Glide DLLs, and a sanitizer build's runtime)
    printf '[gl2d9]\nlog=1\n%s\n' "${INI:-}" > "$d/gl2d9.ini"
    (cd "$d" && ${X[@]+"${X[@]}"} bash -c "$one" run "$name" "$here/tests/expected/$name.txt")
    code=$?
    timeout 30 wineserver -w 2>/dev/null  # (the run's last processes gone before the next)
    tr -d '\r' < "$d/out.txt" > "$d/printed.txt" 2>/dev/null
    result=pass
    note=
    if [ "$code" != 0 ] && [ "$code" != 124 ]; then
        result=FAIL
        note=" (ended with exit code $code)"
    elif ! grep -q 'D3D9 device' "$d/gl2d9.log" 2>/dev/null; then
        result=FAIL
        note=" (no Direct3D 9 device in gl2d9.log)"
    fi
    expected=$here/tests/expected/$name.txt
    missing=
    if [ -f "$expected" ]; then
        while IFS= read -r line; do
            [ -n "$line" ] || continue
            grep -q -x -E -- "$line" "$d/printed.txt" || missing="$missing    not printed: $line"$'\n'
        done < "$expected"
        [ -z "$missing" ] || result=FAIL
        kind='read back'
    else
        kind='drew     '
    fi
    printf '%-10s %s  %s%s\n' "$name" "$kind" "$result" "$note"
    if [ -n "$missing" ]; then
        printf '%s' "$missing"
        grep -v -E 'libEGL|VkInstanceCreateInfo|X connection' "$d/printed.txt" | head -12 | sed 's/^/    printed:     /'
    fi
    if [ "$result" = pass ]; then pass=$((pass + 1)); else bad=$((bad + 1)); fi
done
echo "$pass passed, $bad failed; results in $O"
[ "$bad" = 0 ]
