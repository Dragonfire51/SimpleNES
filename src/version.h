#pragma once

// Single source of truth for the version shown in the title bar and in
// Help > About. Bump EMU_VERSION, EMU_CODENAME and add the matching changelog
// entries when cutting a release.
#define EMU_VERSION "0.3.0"
#define EMU_CODENAME "Bus and CPU"

namespace version {

struct ChangelogEntry {
    const char* version;
    const char* text;
};

inline constexpr ChangelogEntry kChangelog[] = {
    {"0.3.0", "65816 core: all 256 opcodes, every addressing mode, emulation and native modes."},
    {"0.3.0", "Address bus: 128 KiB WRAM with mirrors, SRAM, I/O register file, LoROM and HiROM."},
    {"0.3.0", "NMI/IRQ/BRK/COP vectoring, WAI and STP, and cycle counts per instruction."},
    {"0.3.0", "Loading a ROM now runs its code; the screen shows a CPU status panel until the PPU exists."},
    {"0.3.0", "Savestates (version 2) store WRAM and the CPU registers; version 1 files still load."},
    {"0.3.0", "Host test suite: 622 checks over the bus and the CPU, no Windows needed (tests/run_tests.sh)."},
    {"0.3.0", "The opcode table is generated from a public reference by tools/gen_opcodes.py."},
    {"0.2.0", "File > Open ROM loads .smc/.sfc/.fig/.swc/.bin images and ROMs inside .zip archives."},
    {"0.2.0", "Ten savestate slots per ROM: File > Save/Load State, Ctrl+F1..F10 saves, Shift+F1..F10 loads."},
    {"0.2.0", "Audio menu with sample rate up to 48 kHz and volume from 0% to 200% in 50% steps."},
    {"0.2.0", "Input menu: Joy 1 and Joy 2 each get a window to rebind every button."},
    {"0.2.0", "Settings, battery saves and savestates are kept next to the executable (.ini, .srm, .slotN.sst)."},
    {"0.2.0", "On-screen display shows the loaded cartridge and confirms saves and loads."},
    {"0.2.0", "Menu bar and dialogs are in US English."},
    {"0.2.0", "Executables carry an icon: the Japanese Super Famicom in a Frutiger Aero style."},
    {"0.2.0", "Pass a ROM on the command line or drop one on the window to open it."},
    {"0.1.0", "Hot-swappable GDI and OpenGL video backends from the Video menu."},
    {"0.1.0", "OpenGL 1.1 backend using a GL_BGRA texture with GL_NEAREST scaling."},
    {"0.1.0", "GDI fallback backend using COLORONCOLOR scaling (no blurring)."},
    {"0.1.0", "Animated 256x224 test pattern standing in for the PPU."},
    {"0.1.0", "Resizable window and a 60.0988 Hz (NTSC) main loop."},
    {"0.1.0", "Falls back to GDI when an OpenGL context cannot be created."},
};

inline constexpr const char* kPending[] = {
    "PPU core (the video output is still a status screen or a test pattern)",
    "APU (audio output is not wired yet)",
    "DirectDraw",
    "Direct3D 11",
    "Vulkan",
    "Audio output (the Audio menu stores the settings only)",
};

}  // namespace version
