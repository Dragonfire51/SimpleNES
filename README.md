# SimpleNES

**Version 0.2.0 "Cartridge"**

A SNES emulator skeleton for Win32 in C++17 with no external dependencies: only
the Windows API and OpenGL 1.1. There is no CPU/PPU yet, so `SnesCore` still
paints an animated 256x224 pattern; everything around it (cartridge loading,
savestates, settings and both video backends) is real.

## Layout

| File | Contents |
| --- | --- |
| `src/video_backend.h` | `IVideoBackend` interface (`Init`/`Present`/`Resize`/`Shutdown`). |
| `src/video_gdi.h` | Software backend using `StretchDIBits` (fallback and debugging). |
| `src/video_opengl.h` | OpenGL 1.1 backend using a `GL_BGRA` texture and `GL_NEAREST`. |
| `src/snes_core.h` | 256x224 framebuffer, test pattern, banner and on-screen display. |
| `src/cartridge.h` | ROM loading, copier-header stripping, header parsing, CRC32, SRAM. |
| `src/zip.h` | Minimal ZIP reader (stored and deflated entries) with its own inflater. |
| `src/savestate.h` | Savestate container (slot files with a versioned header). |
| `src/config.h` | `simple_snes.ini` reader/writer: audio settings and both joypads. |
| `src/input_dialog.h` | Modal window that rebinds every button of Joy 1 or Joy 2. |
| `src/about.h` | Modal `Help > About` window (version, backend, cartridge, changes). |
| `src/font6x8.h` | 6x8 bitmap font used by the on-screen display. |
| `src/version.h` | Version, codename and changelog. |
| `src/resource.h`, `src/snes.rc`, `src/snes.ico` | Icon and version resource embedded in the executables. |
| `assets/super_famicom.jpg` | Source photo for the icon (public domain, Wikimedia Commons). |
| `tools/make_icon.py` | Builds `src/snes.ico` from that photo: cut-out plus Frutiger Aero backdrop. |
| `src/main.cpp` | Win32 window, menus, accelerators and the ~60.0988 Hz main loop. |

The framebuffer is **XRGB8888** (`0x00RRGGBB`, stored as bytes B, G, R, X), which
is exactly what `BITMAPINFO` (BI_RGB), `GL_BGRA` and
`DXGI_FORMAT_B8G8R8A8_UNORM` expect, so no colour conversion runs on the CPU.

## Build

With MinGW-w64 (64 and 32 bit, statically linked: no MinGW DLLs to ship):

```bash
make                # snes_emu64.exe and snes_emu32.exe
```

By hand:

```bash
x86_64-w64-mingw32-windres -I src src/snes.rc -O coff -o res.o
g++ -std=c++17 -O2 -Wall -Wextra src/main.cpp res.o -o snes_emu.exe \
    -mwindows -static -static-libgcc -static-libstdc++ \
    -lgdi32 -lopengl32 -lcomdlg32 -lshell32
```

With MSVC (Developer Command Prompt), compile the resource script first:

```bat
rc /fo res.res src\snes.rc
cl /std:c++17 /O2 /EHsc /W4 src\main.cpp res.res /Fe:snes_emu.exe ^
   user32.lib gdi32.lib opengl32.lib comdlg32.lib shell32.lib /link /SUBSYSTEM:WINDOWS
```

## Usage

- `File > Open ROM...` (`Ctrl+O`) loads `.smc`, `.sfc`, `.fig`, `.swc`, `.bin`
  images and ROMs stored inside `.zip` archives. You can also pass a ROM on the
  command line (`snes_emu64.exe game.zip`) or drop one on the window.
- `File > Save State` / `File > Load State` offer ten slots per ROM.
  `Ctrl+F1`..`Ctrl+F10` save, `Shift+F1`..`Shift+F10` load.
- `Audio > Sample Rate` selects 22050, 32000, 44100 or 48000 Hz.
  `Audio > Volume` selects 0% to 200% in 50% steps.
- `Input > Joy 1...` / `Input > Joy 2...` open a window per pad. Select a button,
  press `Enter` (or double-click) and then the key you want. `Default` restores
  the stock layout, `Save` keeps the bindings without closing the window, `OK`
  saves and closes, `Cancel` discards.
- `Video` (`Alt+V`) hot-swaps between **OpenGL** and **GDI (Software)**.
  DirectDraw, Direct3D 11 and Vulkan are listed, disabled, as placeholders.
- `Help > About SNES Emu...` (`Alt+H`) shows version, active backend, cartridge
  and the changelog. Close it with `Esc` or the X.
- `File > Exit` closes the application and flushes the battery save.
- The window is resizable: the picture is stretched with `GL_NEAREST` /
  `COLORONCOLOR` so pixels stay blocky.
- The title bar shows version, backend and cartridge:
  `SNES Emu 0.2.0 - Backend: OpenGL - SUPER TEST WORLD`.

The emulator starts on OpenGL and falls back to GDI automatically when no
context can be created.

## Files next to the executable

| File | Contents |
| --- | --- |
| `simple_snes.ini` | Audio settings and both joypad maps. Written on first run. |
| `<rom>.srm` | Battery-backed SRAM (8 KiB when the cartridge header declares RAM). |
| `<rom>.slotN.sst` | Savestate for slot `N` (1..10). |

`<rom>` is the ROM file name without its extension, so a ROM loaded from
`game.zip` and one loaded from `game.sfc` share saves.

## Roadmap

`ROADMAP.md` lists what is still missing (CPU 65816, PPU, APU, DMA/HDMA, input
polling, extra video backends) split into milestones 0.3.0 through 1.0.0.

The wiki pages live in `wiki/` (`Home.md`, `Roadmap.md`, `_Sidebar.md`,
`_Footer.md`) and are published with:

```bash
git clone https://github.com/Dragonfire51/SimpleNES.wiki.git
cp wiki/*.md SimpleNES.wiki/ && cd SimpleNES.wiki && git add -A \
    && git commit -m "Publish roadmap" && git push
```

GitHub only creates the `*.wiki.git` repository after the first page has been
saved from the web interface, so that first page is a one-time manual step.

## Tests

- ZIP reader: 12/12 generated cases (stored and deflated entries, all sizes).
- Cartridge loader: LoROM and HiROM headers, 512-byte copier headers, `.zip`
  archives, CRC32 over the stripped image.
- Savestates: save/load round trip, slot files, missing-slot error dialog.
- Under Wine: menus, accelerators, backend hot-swap, input dialogs, About,
  window resize and the 32-bit build.
