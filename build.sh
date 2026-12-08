#!/bin/sh
# Build everything, Release. Output: build/Release (32-bit) and build64/Release (64-bit)
CM="/c/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
cd "$(dirname "$0")" || exit 1
"$CM" -S . -B build -A Win32 >/dev/null && "$CM" --build build --config Release 2>&1 | grep -E "error|warning|FAILED"
"$CM" -S . -B build64 -A x64 >/dev/null && "$CM" --build build64 --config Release 2>&1 | grep -E "error|warning|FAILED"
exit 0
