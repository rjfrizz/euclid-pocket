# EUCLID Pocket, the desktop build (macOS, Linux): needs SDL2 (brew install sdl2).
#   make         build ./euclid-pocket
#   make run     build and run it here (sets/ and sounds/ in this folder)
#
# The sequencing engine is shared with the Tracker firmware: ENGINE points at
# tracker-euclid's core/source.

ENGINE ?= ../tracker-custom/core/source
CXX ?= c++
# SDL2: Homebrew's, or one built from source into external/sdl2-mac.
SDL2_CONFIG ?= $(if $(wildcard external/sdl2-mac/bin/sdl2-config),external/sdl2-mac/bin/sdl2-config,sdl2-config)
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++17 -Wall -Wno-unused-function -Isrc -Iexternal -I$(ENGINE) $(shell $(SDL2_CONFIG) --cflags)
LDLIBS += $(shell $(SDL2_CONFIG) --libs)
ifeq ($(shell uname),Darwin)
LDLIBS += -framework CoreMIDI -framework CoreFoundation
endif

SRC = src/main_sdl.cpp src/sdl_canvas.cpp src/ui.cpp src/player.cpp src/sound.cpp src/tsf_impl.cpp \
      src/fx.cpp src/samples.cpp src/midi.cpp src/synth.cpp src/library.cpp \
      $(ENGINE)/euclid/euclidEngine.cpp $(ENGINE)/euclid/euclidSets.cpp
OBJ = $(patsubst %.cpp,build/%.o,$(notdir $(SRC)))

vpath %.cpp src $(ENGINE)/euclid

euclid-pocket: $(OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ) $(LDLIBS)

build/%.o: %.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -c -o $@ $<

build:
	mkdir -p build

run: euclid-pocket
	./euclid-pocket .

clean:
	rm -rf build euclid-pocket

-include $(OBJ:.o=.d)

.PHONY: run clean
