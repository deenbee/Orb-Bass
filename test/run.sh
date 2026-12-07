#!/bin/sh
# Builds and runs the plugin's tests with MSYS2's g++:
# - seq_test: the sequencer and the Random generator;
# - voice_test: the C++ voice against the Rust engine (needs cargo and the Rust target
#   x86_64-pc-windows-gnu; skip it with NO_RUST=1).
# The voice is compiled with the flags Rack's compile.mk uses plus the ones the Makefile adds
# for Tb303.cpp, so the test checks the code as the plugin builds it.
set -e
cd "$(dirname "$0")"
MSYS=${MSYS_ROOT:-/c/msys64}
PATH="$MSYS/mingw64/bin:$MSYS/usr/bin:$PATH"
export PATH
out=../build/test
mkdir -p "$out"

g++ -std=c++11 -O2 -Wall -Wextra -o "$out/seq_test.exe" seq_test.cpp
"$out/seq_test.exe"

[ -n "$NO_RUST" ] && exit 0

RACK="-std=c++11 -O3 -funsafe-math-optimizations -fno-omit-frame-pointer -march=nehalem -D_USE_MATH_DEFINES -Wall -Wextra"
STRICT="-fno-unsafe-math-optimizations -ffp-contract=off"
RENAME=""
for f in new free set_param get_param set_vintage note_on note_off reset render_block; do
	RENAME="$RENAME -Dorb_bass_$f=cpp_orb_bass_$f"
done

(cd ../orb-bass-core && cargo build --release --target x86_64-pc-windows-gnu --quiet)
g++ $RACK $STRICT -c ../src/Tb303.cpp -o "$out/Tb303.o"
g++ $RACK -c ../src/Tb303Tables.cpp -o "$out/Tb303Tables.o"
g++ $RACK $RENAME -c ../src/orb_bass.cpp -o "$out/orb_bass.o"
g++ $RACK $RENAME -c voice_test.cpp -o "$out/voice_test.o"
g++ $RACK -c rust_ref.cpp -o "$out/rust_ref.o"
g++ -o "$out/voice_test.exe" "$out/voice_test.o" "$out/orb_bass.o" "$out/Tb303.o" \
	"$out/Tb303Tables.o" "$out/rust_ref.o" \
	../orb-bass-core/target/x86_64-pc-windows-gnu/release/liborb_bass_core.a \
	-lkernel32 -lntdll -luserenv -lws2_32 -ldbghelp
"$out/voice_test.exe"
