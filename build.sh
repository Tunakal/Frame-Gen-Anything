#!/bin/sh
# Build everything (32-bit, Release). Output: build/Release
CM="/c/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
cd "$(dirname "$0")" && "$CM" -S . -B build -A Win32 >/dev/null && "$CM" --build build --config Release 2>&1 | grep -E "error|warning|FAILED" ; exit 0
