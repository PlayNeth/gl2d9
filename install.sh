#!/bin/sh
# Install gl2d9 into a Wine prefix: its Glide DLLs for every game in the prefix.
#
#   ./install.sh
#   ./install.sh --uninstall
#
# Uses $WINEPREFIX (default ~/.wine). glide.dll, glide2x.dll and glide3x.dll go into the prefix's 32-bit system
# directory; Wine has no Glide of its own, so nothing else is needed (no DLL overrides). Glide DLLs already there
# (another wrapper, such as nGlide or dgVoodoo) are kept as *.pre-gl2d9 and put back by --uninstall. A Glide DLL
# next to a game's exe is loaded instead of these: remove it to use gl2d9.
set -e
PREFIX="${WINEPREFIX:-$HOME/.wine}"
case "$PREFIX" in /*) ;; *) PREFIX="$PWD/$PREFIX" ;; esac     # (the directory changes below)
cd "$(dirname "$0")"
SRC="build"
if [ -f glide2x.dll ] || [ -f glide3x.dll ] || [ -f glide.dll ]; then SRC="."; fi   # (a release package)

[ -d "$PREFIX/drive_c/windows" ] || { echo "no Wine prefix at $PREFIX"; exit 1; }

# 32-bit system dir: syswow64 in a 64-bit prefix, system32 in a 32-bit one
if [ -d "$PREFIX/drive_c/windows/syswow64" ]; then SYS="$PREFIX/drive_c/windows/syswow64"
else SYS="$PREFIX/drive_c/windows/system32"; fi

is_gl2d9() {    # gl2d9's DLL (its log's first line, "gl2d9 <version>")
    [ -f "$1" ] && grep -q 'gl2d9 [0-9][0-9]*\.[0-9]' "$1"
}

case "$1" in
    ""|--uninstall) ;;
    *) sed -n '2,5p' "$(basename "$0")" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac

if [ "$1" = "--uninstall" ]; then
    for d in glide.dll glide2x.dll glide3x.dll; do
        if is_gl2d9 "$SYS/$d"; then rm -f "$SYS/$d"; echo "removed $SYS/$d"; fi
        if [ -f "$SYS/$d.pre-gl2d9" ] && [ ! -e "$SYS/$d" ]; then
            mv -f "$SYS/$d.pre-gl2d9" "$SYS/$d"
            echo "put back the $d that was there before"
        fi
    done
    echo "gl2d9 removed from $SYS (gl2d9.ini is kept)"
    exit 0
fi

n=0
for d in glide.dll glide2x.dll glide3x.dll; do
    [ -f "$SRC/$d" ] || continue
    is_gl2d9 "$SRC/$d" || { echo "$SRC/$d is not gl2d9's"; exit 1; }
    # (another wrapper's, kept once; gl2d9 written beside the place first, never through a link)
    if [ -e "$SYS/$d" ] && ! is_gl2d9 "$SYS/$d" && [ ! -e "$SYS/$d.pre-gl2d9" ]; then
        mv -f "$SYS/$d" "$SYS/$d.pre-gl2d9"
        echo "kept the $d that was there as $d.pre-gl2d9"
    fi
    cp -f "$SRC/$d" "$SYS/$d.gl2d9"
    mv -f "$SYS/$d.gl2d9" "$SYS/$d"
    echo "installed $SRC/$d -> $SYS/$d"
    n=$((n + 1))
done
[ "$n" -gt 0 ] || { echo "no glide.dll, glide2x.dll or glide3x.dll in $SRC: build gl2d9 first (see README.md), or run this from a release package"; exit 1; }

if [ ! -f "$PREFIX/drive_c/windows/gl2d9.ini" ] && [ -f gl2d9.ini.example ]; then
    cp gl2d9.ini.example "$PREFIX/drive_c/windows/gl2d9.ini"
    echo "config: $PREFIX/drive_c/windows/gl2d9.ini"
fi
