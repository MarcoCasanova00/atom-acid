CXX ?= g++
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra -pthread
LDFLAGS ?= -pthread
LDLIBS ?=
PORT ?= 5900

# Native build on the Atom (Void i686):
#   make USE_ALSA=1
# Cross build with a 32-bit sysroot:
#   make USE_ALSA=1 CXX=i686-linux-gnu-g++
ifdef USE_ALSA
CXXFLAGS += -DUSE_ALSA
LDLIBS += -lasound
TARGET = atom-acid
else ifdef VNC
CXXFLAGS += -DUSE_VNC
TARGET = atom-acid-vnc
else
TARGET = atom-acid-sim
endif

SRC = src/main.cpp
HDR = src/dsp.hpp src/sequencer.hpp src/ui.hpp src/vnc.hpp src/midi.hpp src/generator.hpp
BIN = build/$(TARGET)
SIM = build/atom-acid-sim

all: $(BIN)

$(BIN): $(SRC) $(HDR)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SRC) -o $@ $(LDFLAGS) $(LDLIBS)

# Local UI preview: the app serves its own canvas over VNC (no X11, no fb0).
vnc:
	@$(MAKE) --no-print-directory VNC=1

run-vnc: vnc
	./build/atom-acid-vnc $(PORT)

test-vnc: vnc
	sh tests/run_vnc_test.sh

# Headless DSP + screen check. Always uses the simulated build.
test:
	@$(MAKE) --no-print-directory VNC= USE_ALSA= $(SIM)
	@mkdir -p build
	./$(SIM) 4 build/test.wav build/screen.ppm
	@test -s build/test.wav && test -s build/screen.ppm

clean:
	rm -rf build

.PHONY: all vnc run-vnc test-vnc test clean
