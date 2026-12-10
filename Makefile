CXX ?= g++
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra -pthread
LDFLAGS ?= -pthread
LDLIBS ?=

# Native build on the Atom (Void i686):
#   make USE_ALSA=1
# Cross build with a 32-bit sysroot:
#   make USE_ALSA=1 CXX=i686-linux-gnu-g++
ifdef USE_ALSA
CXXFLAGS += -DUSE_ALSA
LDLIBS += -lasound
TARGET = atom-acid
else
TARGET = atom-acid-sim
endif

SRC = src/main.cpp
HDR = src/dsp.hpp src/sequencer.hpp src/ui.hpp src/midi.hpp src/generator.hpp src/input.hpp src/mode.hpp src/groove.hpp src/groove_ui.hpp
BIN = build/$(TARGET)
SIM = build/atom-acid-sim

all: $(BIN)

$(BIN): $(SRC) $(HDR)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SRC) -o $@ $(LDFLAGS) $(LDLIBS)

# Headless DSP + screen check. Always uses the simulated build.
test:
	@$(MAKE) --no-print-directory USE_ALSA= $(SIM)
	@mkdir -p build
	./$(SIM) 4 build/test.wav build/screen.ppm
	@test -s build/test.wav && test -s build/screen.ppm


clean:
	rm -rf build

.PHONY: all test check clean

# Full project check: build, keypad mapping, MIDI legato round-trip.
check:
	sh tests/check.sh
