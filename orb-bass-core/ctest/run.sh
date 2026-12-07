#!/bin/sh
# Builds liborb_bass_core.a for MinGW and links ctest/smoke.cpp against it with the flags
# Rack's compile.mk uses on Windows (MSYS2 mingw64 g++). Run from anywhere.
set -e
cd "$(dirname "$0")/.."
# MSYS2's g++ fails silently (exit 1, no message) unless its own bin comes first: cc1plus
# needs the DLLs next to it.
PATH=/c/msys64/mingw64/bin:$PATH
export PATH
cargo build --release --target x86_64-pc-windows-gnu
out=target/ctest
mkdir -p "$out"
g++ -std=c++11 -O3 -funsafe-math-optimizations -march=nehalem -D_USE_MATH_DEFINES \
    -Wall -Wextra -I../src ctest/smoke.cpp \
    target/x86_64-pc-windows-gnu/release/liborb_bass_core.a \
    -lkernel32 -lntdll -luserenv -lws2_32 -ldbghelp \
    -o "$out/smoke.exe"
"$out/smoke.exe"
