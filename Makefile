# Cross-compile the Win32 build with MinGW-w64. Native MSVC users can just run
# the cl.exe line documented in README.md.

CXX64 ?= x86_64-w64-mingw32-g++
CXX32 ?= i686-w64-mingw32-g++
RC64 ?= x86_64-w64-mingw32-windres
RC32 ?= i686-w64-mingw32-windres
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
# Static libgcc/libstdc++ keeps the exe self-contained (no MinGW runtime DLLs
# to ship next to it).
LDLIBS = -mwindows -static -static-libgcc -static-libstdc++ -lgdi32 -lopengl32 -lcomdlg32 -lshell32 -lwinmm

SRC = src/main.cpp
HDR = $(wildcard src/*.h)
RES = src/snes.rc src/snes.ico src/resource.h

all: snes_emu64.exe snes_emu32.exe

snes_emu64.exe: $(SRC) $(HDR) $(RES)
	$(RC64) -I src src/snes.rc -O coff -o snes_emu64_res.o
	$(CXX64) $(CXXFLAGS) $(SRC) snes_emu64_res.o -o $@ $(LDLIBS)

snes_emu32.exe: $(SRC) $(HDR) $(RES)
	$(RC32) -I src src/snes.rc -O coff -o snes_emu32_res.o
	$(CXX32) $(CXXFLAGS) $(SRC) snes_emu32_res.o -o $@ $(LDLIBS)

clean:
	rm -f snes_emu64.exe snes_emu32.exe snes_emu64_res.o snes_emu32_res.o

.PHONY: all clean
