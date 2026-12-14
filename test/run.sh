#!/bin/sh
# Builds and runs the plugin's tests with MSYS2's g++:
# - seq_test: the sequencer and the Random generator;
# - walk_test: ORB Walk's random generators;
# - rbs_test: the ReBirth song (.rbs) pattern reader (given song paths, it prints their patterns);
# - voice_test: the C++ voice against the Rust engine;
# - fx_test: the C++ effects (distortion, delay, compressor) against the Rust engine;
# - pcf_test, master_test: the C++ PCF, vinyl unit and bitcrusher against the Rust engine;
# - mix_test: ORB Mix's mixer, with its distortion and compressor, against the engine's own
#   (Frame::block).
# The two need cargo and the Rust target x86_64-pc-windows-gnu; skip them with NO_RUST=1.
# The voice and the effects are compiled with the flags Rack's compile.mk uses plus the ones the
# Makefile adds for Tb303.cpp and Effects.cpp, so the tests check the code as the plugin builds it.
set -e
cd "$(dirname "$0")"
MSYS=${MSYS_ROOT:-/c/msys64}
PATH="$MSYS/mingw64/bin:$MSYS/usr/bin:$PATH"
export PATH
out=../build/test
mkdir -p "$out"

g++ -std=c++11 -O2 -Wall -Wextra -o "$out/seq_test.exe" seq_test.cpp
"$out/seq_test.exe"
g++ -std=c++11 -O2 -Wall -Wextra -o "$out/walk_test.exe" walk_test.cpp
"$out/walk_test.exe"
g++ -std=c++11 -O2 -Wall -Wextra -o "$out/rbs_test.exe" rbs_test.cpp
"$out/rbs_test.exe"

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

FXRENAME=""
for f in new free set_param get_param set_send set_tempo set_comp_on_master reset process; do
	FXRENAME="$FXRENAME -Dorb_fx_$f=cpp_orb_fx_$f"
done
g++ $RACK $STRICT -c ../src/Effects.cpp -o "$out/Effects.o"
g++ $RACK -c ../src/EffectsTables.cpp -o "$out/EffectsTables.o"
g++ $RACK $FXRENAME -c ../src/orb_fx.cpp -o "$out/orb_fx.o"
g++ $RACK $FXRENAME -c fx_test.cpp -o "$out/fx_test.o"
g++ $RACK -c rust_fx_ref.cpp -o "$out/rust_fx_ref.o"
g++ -o "$out/fx_test.exe" "$out/fx_test.o" "$out/orb_fx.o" "$out/Effects.o" \
	"$out/EffectsTables.o" "$out/rust_fx_ref.o" \
	../orb-bass-core/target/x86_64-pc-windows-gnu/release/liborb_bass_core.a \
	-lkernel32 -lntdll -luserenv -lws2_32 -ldbghelp
"$out/fx_test.exe"

PCFRENAME=""
for f in new free set_param get_param envelope process pattern; do
	PCFRENAME="$PCFRENAME -Dorb_pcf_$f=cpp_orb_pcf_$f"
done
g++ $RACK $STRICT -c ../src/Pcf.cpp -o "$out/Pcf.o"
g++ $RACK -c ../src/PcfTables.cpp -o "$out/PcfTables.o"
g++ $RACK $PCFRENAME -c ../src/orb_pcf.cpp -o "$out/orb_pcf.o"
g++ $RACK $PCFRENAME -c pcf_test.cpp -o "$out/pcf_test.o"
g++ $RACK -c rust_pcf_ref.cpp -o "$out/rust_pcf_ref.o"
g++ -o "$out/pcf_test.exe" "$out/pcf_test.o" "$out/orb_pcf.o" "$out/Pcf.o" \
	"$out/PcfTables.o" "$out/rust_pcf_ref.o" \
	../orb-bass-core/target/x86_64-pc-windows-gnu/release/liborb_bass_core.a \
	-lkernel32 -lntdll -luserenv -lws2_32 -ldbghelp
"$out/pcf_test.exe"

MRENAME=""
for f in vinyl_new vinyl_free vinyl_set_param vinyl_process vinyl_turn bcsh_new bcsh_free bcsh_set_param bcsh_process bcsh_peak; do
	MRENAME="$MRENAME -Dorb_$f=cpp_orb_$f"
done
g++ $RACK $STRICT -c ../src/Master.cpp -o "$out/Master.o"
g++ $RACK $MRENAME -c ../src/orb_master.cpp -o "$out/orb_master.o"
g++ $RACK $MRENAME -c master_test.cpp -o "$out/master_test.o"
g++ $RACK -c rust_master_ref.cpp -o "$out/rust_master_ref.o"
g++ -o "$out/master_test.exe" "$out/master_test.o" "$out/orb_master.o" "$out/Master.o" \
	"$out/rust_master_ref.o" \
	../orb-bass-core/target/x86_64-pc-windows-gnu/release/liborb_bass_core.a \
	-lkernel32 -lntdll -luserenv -lws2_32 -ldbghelp
"$out/master_test.exe"

g++ $RACK $STRICT -c mix_test.cpp -o "$out/mix_test.o"
g++ -o "$out/mix_test.exe" "$out/mix_test.o" "$out/Effects.o" "$out/EffectsTables.o" \
	../orb-bass-core/target/x86_64-pc-windows-gnu/release/liborb_bass_core.a \
	-lkernel32 -lntdll -luserenv -lws2_32 -ldbghelp
"$out/mix_test.exe"
