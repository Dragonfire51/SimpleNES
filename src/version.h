#pragma once

// Single source of truth for the version shown in the title bar and in
// Help > About. Bump EMU_VERSION and add the matching changelog entry for every
// change, however small: the About dialog is the project's change log.
// entries when cutting a release.
#define EMU_VERSION "0.5.4"
#define EMU_CODENAME "Sound"

namespace version {

struct ChangelogEntry {
    const char* version;
    const char* text;
};

inline constexpr ChangelogEntry kChangelog[] = {
    {"0.5.4", "Joypad registers use the hardware layout: A/X/L/R in $4218, B/Y/Select/Start/Up/Down/Left/Right in $4219."},
    {"0.5.4", "The Input dialog bindings are used at run time; arrow keys reach the D-pad and Z can be bound to A."},
    {"0.5.3", "A 1 ms timer and a frame accumulator keep the loop at 60 fps instead of ~30."},
    {"0.5.3", "The window title is SimpleNES and shows the measured frame rate twice a second."},
    {"0.5.2", "OBJ size comes from the high OAM bit, so 16x16 sprites draw all four tiles."},
    {"0.5.1", "tools/hostrun.cpp reports the real VRAM word count instead of a hardcoded zero."},
    {"0.5.0", "waveOut output: three polled 16-bit stereo buffers, no extra libraries or threads."},
    {"0.5.0", "The DSP's 32 kHz stream is resampled to the Audio menu rate with linear interpolation."},
    {"0.5.0", "Sample Rate and Volume now take effect immediately; About shows whether waveOut opened."},
    {"0.4.42", "VRAM is 64 KiB of words: tilemaps, tiles and DMA land at the addresses the games use."},
    {"0.4.42", "Super Mario World reaches its title screen, file select and intro instead of a blank frame."},
    {"0.4.42", "8-bit CMP/CPX/CPY compare only the low byte, so the divide-by-ten loop in SMW ends."},
    {"0.4.42", "The APU carries SPC instruction overshoot between calls: the driver no longer runs 3.3x fast."},
    {"0.4.41", "Windows builds carry the 0.4.41 version resource instead of the stale 0.2.0 one."},
    {"0.4.41", "Win32 and Win64 binaries live in dist/ and are published as the Latest release."},
    {"0.4.40", "S-DSP: eight BRR voices with the hardware shifting, filters and Gaussian interpolation."},
    {"0.4.40", "Envelopes: ADSR, all four GAIN modes, release and the 32 kHz rate table."},
    {"0.4.40", "Noise, echo (8-tap FIR, feedback ring in ARAM) and the stereo output mixer."},
    {"0.4.40", "The APU clocks the DSP at 32 kHz into a sample ring; tests/dsp_tests.cpp covers it."},
    {"0.4.39", "SPC700 core: all 256 opcodes, the hardware flags and the nine-step DIV quirk."},
    {"0.4.39", "The APU runs the real IPL boot ROM, so driver uploads use the hardware handshake."},
    {"0.4.39", "spctest.sfc passes all 1368 SPC700 instruction tests on the host (tests/run_tests.sh)."},
    {"0.4.38", "APU link split into cpuToApu/apuToCpu arrays, mirroring the real two-sided port."},
    {"0.4.37", "APU ports mirrored across $2140-$217F, with a bidirectional regression test."},
    {"0.4.36", "APU port log entries carry the CPU cycle, so their order is no longer inferred."},
    {"0.4.35", "Unified APU port log; $2140 acknowledges the data byte, zero is no terminator."},
    {"0.4.34", "CPU writes to $2140-$2143 reach the APU at last; they were being swallowed."},
    {"0.4.33", "A DMA that targets $2140-$2143 now reaches the APU instead of the PPU."},
    {"0.4.32", "APU port reads are logged with their PC, which pinpoints the handshake stall."},
    {"0.4.31", "APU writes are handled before the PPU range and logged with their PC."},
    {"0.4.30", "APU ports latch every write after the IPL word is read, before it they keep $BBAA."},
    {"0.4.29", "APU transfer follows the documented IPL protocol: $2140 counter, $2141 data."},
    {"0.4.28", "APU ports latch after the handshake, so SMW reaches its transfer loop at $809D."},
    {"0.4.27", "APU: $BBAA announced at reset, counters echoed on $2140 and $2141, $CC accepted on both."},
    {"0.4.26", "APU ports are wired to the bus, echo writes and announce the $BBAA IPL word."},
    {"0.4.25", "Reverted the APU port swap: the test suite rejected it with 8 failures."},
    {"0.4.24", "APU transfer ports: $2140 is the byte counter and $2141 the data, as the IPL expects."},
    {"0.4.23", "65C816 test ROM verified running: its counter advances from 000 to 024."},
    {"0.4.22", "The test ROM draws its first screen: BG base counters and the DMA fix land it."},
    {"0.4.21", "A zero-length DMA no longer wipes VRAM, so the test ROM keeps its font."},
    {"0.4.20", "DMA log counts non-zero source bytes: the font transfer reads 567 of them."},
    {"0.4.19", "Log BG mode/base writes: the ROM asks for chars at $4000 but they land at $0128."},
    {"0.4.18", "Log the $4302-$4304 writes: the DMA source is correct and the font does reach VRAM."},
    {"0.4.17", "DMA bit 3 keeps the source fixed; log $4200 writes with their PC."},
    {"0.4.16", "Count NMI enables: the test ROM never writes $4200 bit 7."},
    {"0.4.15", "Counters for $420B/$420C: the test ROM never touches HDMA."},
    {"0.4.14", "DMA log also keeps the raw $43x0-$43x6 bytes for each transfer."},
    {"0.4.13", "DMA log: the test ROM repeats a 64 KiB transfer from $00:CD2A into $2118."},
    {"0.4.12", "VRAM write histogram: the test ROM pushes ~951k bytes by DMA, all over VRAM."},
    {"0.4.11", "PC histogram in SnesCore/hostrun; the test ROM advances when a button is tapped."},
    {"0.4.10", "Keyboard drives the pad: Z/X = B/A, A/S = Y/X, Q/W = L/R, arrows, Enter, Back."},
    {"0.4.9", "$4210 NMI flag latches, $4212 bits fixed, joypad on $4016/$4218-$4219."},
    {"0.4.8", "$2180-$2183 WRAM data port, and PPU/DMA write counters for diagnosis."},
    {"0.4.7", "hostrun dumps VRAM: cputest-basic.sfc shows only the high bytes landing."},
    {"0.4.6", "tools/hostrun.cpp: run a ROM on the host and dump the frame, for test ROMs."},
    {"0.4.5", "Diagnostic strip: BGMODE, TM/TS, BG1SC, BG12NBA, VRAM use, PC and APU state."},
    {"0.4.4", "Version number and changelog now track every change."},
    {"0.4.3", "PPU: VMDATAH writes only the high byte, VMAIN word access, colour math bits."},
    {"0.4.3", "DMA modes 0-7 address the B bus like the hardware."},
    {"0.4.2", "DMA channels: $420B uploads tiles, tilemaps and palettes to the PPU."},
    {"0.4.2", "APU boot link: ARAM, the four ports and the IPL $BBAA handshake."},
    {"0.4.1", "PPU tests found a dark DAC expansion and a swapped M7A byte order."},
    {"0.4.0", "PPU: 32 KiB VRAM, CGRAM and OAM with the $2100-$213F register map."},
    {"0.4.0", "Background modes 0-7: 2/4/8bpp tiles, flips, palettes, scroll, mosaic and mode 7."},
    {"0.4.0", "128 sprites with the OBJSEL size pairs, the x-high bit, palettes and flips."},
    {"0.4.0", "Windows and colour math (add, subtract, halving and COLDATA)."},
    {"0.4.0", "H/V counters answer $2137 and $213C-$213F so games stop waiting for them."},
    {"0.4.0", "The window shows the PPU frame as soon as the ROM stops force-blanking."},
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
    "APU savestate (ARAM, SPC700 and DSP registers)",
    "Audio clock as the master clock (latency and drift)",
    "Hi-res modes 5/6 at 512 pixels wide and interlace",
    "DirectDraw",
    "Direct3D 11",
    "Vulkan",
};

}  // namespace version
