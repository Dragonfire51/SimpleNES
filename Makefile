# Cross-compile the Win32 build with MinGW-w64. Native MSVC users can just run
# the cl.exe line documented in README.md.

CXX64 ?= x86_64-w64-mingw32-g++
CXX32 ?= i686-w64-mingw32-g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
# Static libgcc/libstdc++ keeps the exe self-contained (no MinGW runtime DLLs
# to ship next to it).
LDLIBS = -mwindows -static -static-libgcc -static-libstdc++ -lgdi32 -lopengl32

SRC = src/main.cpp
HDR = src/video_backend.h src/video_gdi.h src/video_opengl.h src/snes_core.h

all: snes_emu64.exe snes_emu32.exe

snes_emu64.exe: $(SRC) $(HDR)
	$(CXX64) $(CXXFLAGS) $(SRC) -o $@ $(LDLIBS)

snes_emu32.exe: $(SRC) $(HDR)
	$(CXX32) $(CXXFLAGS) $(SRC) -o $@ $(LDLIBS)

clean:
	rm -f snes_emu64.exe snes_emu32.exe

.PHONY: all clean
