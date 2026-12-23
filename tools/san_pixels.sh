#!/bin/sh
# Builds gl2d9's CPU pixel conversions with their checks (tests/pixels.cpp) natively, under
# AddressSanitizer and UndefinedBehaviorSanitizer, and runs them. HOST_CXX: the compiler (c++).
set -e
cd "$(dirname "$0")/.."
OUT="build/san-pixels"
mkdir -p "$OUT"
${HOST_CXX:-c++} -std=c++17 -O1 -g -fno-omit-frame-pointer -msse2 -mfpmath=sse -Wall -Wextra -Wno-attributes \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I src \
    tests/pixels.cpp src/lfbformat.cpp -o "$OUT/pixels"
"$OUT/pixels"
