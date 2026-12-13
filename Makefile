# ORB plugin for VCV Rack 2: plain C++, built by Rack's plugin toolchain.
#
#   make            the plugin library
#   make dist       the .vcvplugin package
#   make install    copies the .vcvplugin into Rack's user plugin folder
# On Windows, build.sh runs make with MSYS2's tools. RACK_DIR defaults to the SDK
# unpacked in sdk/Rack-SDK (not in the repository).

RACK_DIR ?= sdk/Rack-SDK

SOURCES += $(wildcard src/*.cpp)

# extra compiler flags from the command line, e.g. make EXTRA_FLAGS=-DORB_SCREENSHOT_THEME=1
FLAGS += $(EXTRA_FLAGS)

DISTRIBUTABLES += res
DISTRIBUTABLES += $(wildcard LICENSE*)

include $(RACK_DIR)/plugin.mk

# The 303 voice (and the effects) must compute in IEEE double as written to stay sample-exact with orb-engine:
# no fused multiply-add (clang contracts by default on ARM) and no reassociation (Rack's
# compile.mk adds -funsafe-math-optimizations). test/voice_test.cpp fails without this.
build/src/Tb303.cpp.o: CXXFLAGS += -fno-unsafe-math-optimizations -ffp-contract=off
# The same for the effects (test/fx_test.cpp).
build/src/Effects.cpp.o: CXXFLAGS += -fno-unsafe-math-optimizations -ffp-contract=off
build/src/Pcf.cpp.o: CXXFLAGS += -fno-unsafe-math-optimizations -ffp-contract=off
build/src/Master.cpp.o: CXXFLAGS += -fno-unsafe-math-optimizations -ffp-contract=off
# ORB Mix's mixer (src/Mixer.hpp) is inlined there (test/mix_test.cpp).
build/src/OrbMix.cpp.o: CXXFLAGS += -fno-unsafe-math-optimizations -ffp-contract=off
