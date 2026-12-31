# Roadmap

What is still missing between the current skeleton and an emulator that plays
real cartridges. Every phase ends with something you can see working, and the
version numbers match the milestones used by `src/version.h`.

## Where 0.2.0 stands

| Area | State |
| --- | --- |
| Cartridge loading | Done: `.smc/.sfc/.fig/.swc/.bin`, ROMs inside `.zip`, copier header, header parse, CRC32. |
| Savestates | Container and 10 slots done, but the payload is only the frame counter and SRAM: there is no machine state to store yet. |
| Settings | `simple_snes.ini` with sample rate, volume and both joypad maps. |
| Video | GDI and OpenGL 1.1 backends, hot-swappable, resizable window. |
| Audio | Settings only: nothing is generated or played. |
| Input | Rebinding windows for Joy 1 and Joy 2, but the keys are not read by the emulation loop. |
| Machine | No CPU, PPU or APU. `SnesCore` paints a test pattern. |

So the emulator boots, shows a cartridge and remembers settings, and that is all
it does with the cartridge.

## 0.3.0 "Bus and CPU"

The 65816 and the memory map. This is the phase that makes the emulator execute
code; nothing is visible until the PPU lands in 0.4.0.

**Done in 0.3.0.** ExHiROM falls back to HiROM and the SPC7110 mapping is not
implemented yet (no dumps need it so far). Verified by `tests/cpu_tests.cpp`
(622 checks) and by `tests/demo.sfc`, a generated image that sets `$2105`, spins
on `INC $0000` and counts NMIs, shown live on the CPU status screen.

- [x] `src/bus.h`: 24-bit address bus with the SNES map (WRAM mirrors, I/O
      registers at `$2100-$21FF`, `$4200-$43FF`, SRAM, ROM per cartridge mapping).
- [x] LoROM, HiROM, ExHiROM and SPC7110-style mapping from the cartridge header.
- [x] `src/cpu65816.h`: registers, status flags, emulation and native modes.
- [x] Full opcode table (256 opcodes, all addressing modes), including `MVN`,
      `MVP`, `PEA`, `PER`, `XCE`, `WAI`, `STP`.
- [x] Interrupts: NMI, IRQ, and the `BRK`/`COP`/`ABORT` vectors.
- [x] Cycle-accurate instruction timing (base cycles plus memory and page-cross
      penalties), enough for `H/V` counter reads and DMA to behave.
- [x] Reset vector fetch and a "rom runs without crashing" smoke test with a
      homebrew ROM that only writes to the screen registers.
- [x] Serialise CPU registers and bus state into the savestate payload
      (`SaveState::kVersion` bump).

## 0.4.0 "PPU"

The picture. Splitting the PPU into registers, background rendering and sprites
keeps each step verifiable.

- [x] `src/ppu.h`: register file (`$2100-$213F`), VRAM/CGRAM/OAM access ports.
- [x] VRAM/CGRAM/OAM addressing, increment modes and the `$2115`/`$2116` paths.
- [x] Background modes 0-6: tile maps, character data, 2/4/8 bpp tiles, mosaic.
- [x] Mode 7 (affine transform) with the matrix registers.
- [x] Sprites: 128 sprites, sizes, palettes, priority, per-line sprite limit.
- [x] Windowing (window 1/2, logic masks) and colour math (add/subtract,
      half, subscreen) including both operands: the fixed colour of `$2132`,
      and since `0.6.66` the subscreen pixel itself when `$2130` bit 1 is set.
- [x] Interlace and pseudo-hires 512-dot modes; overscan (239-line) output.
- [x] Latch behaviour: `$213F` field bit, `H/V` counters, NMI at VBlank.
- [x] Sprites sit on the lines their OAM addresses name (`0.6.54`). The
      renderer added one to the sprite Y, a leftover from before 0.6.51 moved
      the picture, so every sprite landed one scanline below the background and
      a sprite at y = 0 kept the row the pre-render line hides. Checked with a
      generated ROM full of 8x8 sprites at fixed addresses: y = 0 now shows
      seven rows, y = 216 covers 215-222, x = 248 stops at the right edge.
- [x] The displayed picture starts at scanline 1 as the S-PPU does: line 0 is
      the pre-render line and is never shown, and the bottom row carries real
      pixels instead of the row the shift pushed off the screen (`0.6.51`,
      measured against snes9x at 0.30% of pixels differing).
- [x] Output 256x224 or 256x239 XRGB8888 into `SnesCore::GetFramebuffer()` so the
      existing backends keep working unchanged.
- [x] Savestate: VRAM, CGRAM, OAM and PPU registers (`0.6.38`, payload version
      4: tagged `PPU1` block with all 64 KiB of VRAM, CGRAM, OAM, the forty
      registers, the write/latch state and the beam, so a load puts the picture
      back instead of waiting for a repaint).

**Hecho en 0.4.0; cerrado en 0.4.42.** `$2116/$2117` ya son dirección de
palabra y la VRAM es de 64 KiB de words, así que los tilemaps, los tiles y las
subidas por DMA caen en su sitio: Super Mario World llega a su pantalla de
título, al selector de partida y a la introducción. Quedan `M7D` fuera del modo
7 y los modos 5/6 a 256 puntos; las ventanas usan la lógica de máscara real
desde 0.6.2.

**0.5.5** corrige el resto del camino de imagen: OAM usa las 544 bytes con
escrituras emparejadas, cada capa tiene su tamaño de mapa (32x32 a 64x64), los
tiles de 16x16 dibujan sus cuatro subtiles, las filas de 4bpp/8bpp salen de la
palabra correcta y el modo 7 usa el latch compartido de `$211B-$2120` y el
producto con signo de `$2134-$2136`.

**0.5.7** completa el scroll vertical: `$210E/$2110/$2112/$2114` son registros
de doble escritura y el segundo byte pone los bits altos. Antes se perdía el
byte bajo, así que Yoshi's House (scroll y=192) dibujaba la parte alta vacía del
tilemap y el fondo salía negro.

## 0.5.0 "Sound"

**Hecho en 0.4.39, 0.4.40 y 0.5.0.** The SPC700 runs the complete instruction
set, the real IPL boot ROM and its timers (`spctest.sfc`: 1368/1368), and the
S-DSP decodes BRR voices with ADSR/GAIN, noise, echo and the stereo mixer. The
32 kHz stream is resampled to the Audio menu rate and played through `waveOut`.
Still missing: audio-clock pacing.

- [x] `src/spc700.h`: the SPC700 CPU with its own 64 KiB RAM and timers.
- [x] Timer registers the hardware's way round: the targets of timers 0, 1 and 2
      live at `$FA`, `$FB` and `$FC`, their output counters at `$FD`, `$FE` and
      `$FF`, and `$F8`/`$F9` stay plain RAM (`0.6.52`, correcting the
      `$F8`/`$F9`/`$FA` map of `0.6.49`). Super Mario World's driver writes
      timer 0's target at `$FA` and polls `$FD`; with the target landing on
      timer 2 it fired once every 32,768 clocks instead of every 2,048 and the
      music never keyed a voice on. Against an instrumented snes9x the DSP
      register writes over 400 frames go from 113 to 4,105 (reference 4,066),
      the first audible frame from 305 to 84 (reference 87) and the output level
      from 56% to 96% of the reference's RMS.
- [x] IPL boot ROM transfer protocol so the game can upload its audio driver.
- [x] `src/dsp.h`: 8 voices, BRR sample decoding, ADSR, gain, pitch
      modulation, noise, echo buffer, master volume.
- [x] Mixer resampling from the 32 kHz DSP rate to the configured output rate
      (8 kHz through 48 kHz, linear interpolation in `AudioResampler`).
- [x] Pitch modulation (`PMON`): voice n's pitch counter is scaled by voice
      n-1's output sample (`0.6.40`, corrected in `0.6.75` to
      `((prev >> 5) * pitch) >> 10`).
- [x] Sample-exact against the reference DSP (`0.6.75`). `tools/dspcmp.cpp`
      links `src/dsp.h` and snes9x's `SPC_DSP` into one binary and runs both on
      the same ARAM and register writes: the fixed program (eight keyed-on
      voices, noise, PMON, echo) matches all 6,000 samples, and of the random
      programs two of twenty-four seeds match and the rest differ on a handful
      of samples (seed 1: 156 of 6,000, worst 95). What it took: `$4C`/`$5C`
      latched at clocks 29/30 with voice 0 clocked after the latch, the BRR
      decoder running through the key-on delay, the directory entry re-read
      every sample, and voice 0's contribution carried into the next sample
      because the pipeline adds it at phase 0. Still open there: the random
      programs, which push PMON, noise and echo at the same time.
- [x] `src/audio_out.h`: `waveOut` ring buffer (no external libraries) with the
      0-200% volume applied, replacing the settings-only Audio menu.
- [x] Savestate: APU RAM, SPC700 registers, DSP registers (`0.6.37`, payload
      version 3: tagged `APU1`/`SPC7`/`DSP1` blocks covering ARAM, the port
      latches, the SPC registers and timers, every DSP voice mid-note and the
      fractional APU/DSP clocks; older payloads are refused, not half-loaded).
- [x] The frames of lead in the game, not in the sound (`0.6.54`). The
      S-PPU takes 40 master clocks of every scanline for the WRAM refresh and
      the S-CPU cannot use them: snes9x charges `SNES_WRAM_REFRESH_CYCLES` at
      HC=538 once per line, this core charged nothing, so a frame handed the
      CPU 59,561 cycles instead of 57,814. `SnesCore::TakeRefreshCycles()` now
      takes the stall out of each line's slice and hands the same clocks to the
      SPC, which has its own clock and must not slow down. On a ROM that only
      jumps to itself the S-CPU retired 14,890 instructions per frame against
      snes9x's 14,420 before the fix and 14,454 after it (ratio 1.0024), the
      same improvement for every instruction mix tried; Super Mario World now
      starts its music at frame 84 against the reference's 85.
- [ ] The frames of lead, which are not the instruction table (`0.6.56`).
      `tools/mkcpu.py` measures one instruction per image against an empty-bodied
      loop: all thirty-eight tested instructions match the 65816 datasheet plus
      the one third of a cycle per byte that a SlowROM bank costs, and the
      abs,X page-cross charge fires on exactly the 768 of 1,024 iterations that
      cross. So the S-CPU's table is not undercharged and the lead lives in the
      stalls: what the frame gives back for DMA, HDMA, IRQ entry and the refresh.
      Measure it against snes9x's `dma.cpp` and `S9xDoHEventProcessing` with a
      per-frame executed-cycle counter that both emulators agree on (the 3.4%
      of `0.6.55` came from an instruction counter that counted this core's
      one-cycle returns from `WAI`). Open loose end: the direct-page forms cost
      2 master clocks more than the datasheet here, `LDA $10` at 4.00 against
      3.67.
- [x] Side by side clips of Mystic Quest, Feda and Super Mario World with
      sound (`0.6.57`): `tools/record.cpp` keeps full resolution RGB565 frames,
      the snes9x run uses the same shape through its libretro core, and the
      reference is trimmed by the measured lead (7, 3 and 10 frames). The
      recordings do not need to be kept in the repository; they are built from
      the ROMs in a couple of minutes.
- [x] Sprites one scanline too high (`0.6.60`): framebuffer row r is hardware
      line r+1 and OAM y is the line before the sprite's first, so the renderer
      owes a +1. Sprite audit: only-matching-at-an-offset patches 5.5% -> 0.1%,
      identical patches 85.6% -> 91.3%. Eleven test assertions carried the old
      convention and were updated.
- [x] Vertical flip did nothing (`0.6.61`): the source row and the destination
      row were both mirrored, so they cancelled. Synthetic sprite ROM now
      matches snes9x pixel for pixel.
- [x] Mode 1 priority chain measured, not guessed (`0.6.61`): the `bgprio` ROM
      in tools/mkspr.py puts OBJ 0-3 over BG1 strips of priority 0 and 1 and
      snes9x agrees with the table the renderer uses.
- [x] Colour math with the subscreen as the operand (`0.6.66`): `$2130` bit 1
      was ignored, so every opaque pixel was summed with the fixed colour and
      halved instead of with the subscreen pixel. Found on Aerobiz, which dims
      the map with a full screen sprite and `main + sub, halved`, and came out
      at half brightness in all 54,354 pixels of the frame (`0x18C4` against
      `0x3188`). 150 frames of six games: Aerobiz 95 -> 106 pixel exact frames,
      mean 11.24 -> 1.37, worst 54.70 -> 8.79; the other five unchanged.
      `TestSubscreenMathUsesSubscreenPixel` pins it.
- [x] INIDISP dims the palette, not the finished pixel (`0.6.67`): snes9x
      scales each 5-bit channel through its `mul_brightness` table when it
      builds the colour and sums those values, this core summed at full
      brightness and scaled afterwards, so dimmed frames rounded elsewhere.
      4 Nin Shogi 122 -> 150 exact frames (mean 0.13 -> 0.00), Aerobiz
      106 -> 120, six game average 2.08 -> 2.05.
- [ ] Aerobiz's fade steps land two frames early: each of its 30 remaining
      frames is pixel-identical to a reference frame two later, so the values
      are right and only the phase is off. Famista's scrolling field goes the
      other way, one frame late, so this is per game and not a recorder
      offset.
- [ ] The frame loop was measured on that and left alone: rendering the
      visible lines before vblank (so an NMI handler sets up the next frame,
      as on the console) makes Shogi lose 15 exact frames and Aerobiz 15 more,
      because the recording shifts a frame and the games drop lag frames. The
      vblank-first order stays.
- [x] Mega Man X boots (`0.6.68`): its H-IRQ never fired because the HTIME
      crossing was only tested once per instruction while the beam also moves
      on every bus access, so the 88 -> 97 -> 99 step of one 6-cycle
      instruction walked over HTIME 96. Its $80:84A1 handler, which clears the
      $0BA0 handshake, then never ran, the NMI handler skipped its init block
      every frame and CGRAM stayed empty until frame 574. 12 -> 150 exact
      frames, mean 3.72 -> 0.00, six game average 2.05 -> 1.44. Over 600
      frames it holds up: 576 pixel exact and the 24 that differ are one green
      level (31 against 30) on a few dozen pixels of a fade.
- [ ] IRQs are only checked on visible lines: `RunCpuSlice(..., false, vline)`
      in the vblank loop means a VTIME that points into vblank never fires.
      No test ROM exercises it yet, and changing it would move every
      recording, so it stays as it is until something needs it.
- [ ] `mkspr.py` variant `bg3prio` (mode 1 with BG3 in high priority) still
      disagrees with snes9x, but the ROM itself uses a 2bpp BG3 palette the
      reference and we resolve differently; fix the ROM's palette setup before
      reading anything into that difference.
- [x] Sprites above slot 63 were dropped on Super Mario World's title screen
      (`0.6.73`). The open question was whether the upload lost entries or the
      renderer dropped them; it was the renderer. `RenderSprites` kept the OAM
      entry offset in a `uint8_t`, so sprite 68 read slot 4's bytes at offset
      16 and every slot from 64 to 127 read the slot 64 below it. Mario's
      entries sit in the high half, which is why only four of the title
      screen's sprites came out and none of them where he stands. The
      comparisons that ruled everything else out still stand: OAM, VRAM and
      CGRAM were identical to the reference byte for byte, so no tile search
      or OBSEL theory could have found it. At the best frame offset, the
      intro frames 300 to 600 go from a mean difference of 0.607 to 0.069,
      and the sprite block at frame 486 matches the reference pixel for
      pixel. `TestSpriteHighOamIndex` in `tests/ppu_tests.cpp` pins it.
- [x] Sprite per-line limits (`0.6.76`): a line evaluates 32 sprites and 34
      tile columns, drops the rest and reports both in `$213E` bits 6 and 7,
      which read as a flat zero before. The list is built once per line in OAM
      order (rotating start from `$2103` bit 7) and `RenderSprites` walks it
      instead of all 128 entries. Games that cycle OAM on those flags had
      nothing to cycle on, so a crowded line drew more sprites than the chip
      and the extra ones covered what should have been in front.
      `TestSpriteRangeOver` and `TestSpriteTileBudget` pin the limits.
- [x] Sprite x is nine bits (`0.6.76`): 256..511 hang off the left edge and
      their visible columns still show, and a raw 256 folds back to 0 the way
      snes9x does it. Reading eight bits put a sprite at -4 on the right of
      the screen. `TestSpriteLeftEdge` pins it.
- [x] Renderer per line, not per priority (`0.6.76`): CGRAM plus INIDISP are
      resolved once per line into a 256 entry table, each BG layer is decoded
      once per line into colour plus priority band and composited through the
      columns it painted, and the tile walk hoists the tile work out of the
      pixel loop. Random VRAM, 240 line frames: BG1 only 0.87 -> 0.60 ms,
      BG1..BG3 1.26 -> 1.05, mode 0 four layers 1.81 -> 1.42, mode 7 + sprites
      0.73 -> 0.50, main + subscreen math 3.27 -> 2.19, sprites alone
      0.22 -> 0.20. The frame loop is still what decides whether the machine
      keeps up, so this buys headroom, not a diagnosis.
- [ ] Latency and drift handling: audio clock as the master clock, frame
      pacing derived from it, silence when the buffer underruns.

## 0.6.0 "Scanline"

**Hecho en 0.6.0.** The frame now runs in scanline order: vblank first for NMI
and DMA, then 224 visible lines. HDMA transfers its table entry before each
line, V/H IRQ is checked at the line boundary, and the PPU draws that line with
the registers as they stand. Super Mario World's title and levels keep their
colours and scroll offsets instead of only seeing the vblank values.

- [x] `src/hdma.h`: eight HDMA channels, direct and indirect tables, repeat
      entries, transfer modes 0-7 and `$420C` enable/restart.
- [x] V-IRQ and H-IRQ (H=0) with `$4207-$420A`, `$4211` acknowledge and
      `$4212` HBlank; games that poll HBlank no longer spin forever.
- [x] CPU slices of 227/228 cycles per line, NMI only during vblank, and a
      per-line PPU renderer (`Ppu::RenderLine`).
- [x] Host tests for direct/indirect HDMA, HBlank polling and an IRQ handler.

**0.6.1** draws each line before its CPU slice, so an HBlank IRQ handler changes
the next line. Still approximate: HDMA starts on the first visible line rather than consuming
vblank entries, H-IRQ only matches H=0, and the CPU does not stall on DMA or
HDMA register access.

**0.6.2** cierra el círculo del título de Super Mario World: `W12SEL` usa los
bits de enable/invert reales, las ventanas aplican la lógica AND/OR/XOR/XNOR de
`$212A`, el HDMA indirecto avanza su dirección en cada línea aunque el bloque
tenga el bit repeat, y el color math combina la capa de subscreen con el color
fijo de `COLDATA` (acumulando sus tres escrituras).

**0.6.3** corrige tres modos del 65816 que bloqueaban juegos: la página directa
indexada suma el índice completo de 16 bits en modo nativo (en emulación con
`DL=0` sigue envolviendo dentro de la página), las lecturas y escrituras
absolutas usan el banco de datos `DB`, y `JMP (abs,X)` lee su puntero del banco
de programa. Con eso *4 Nin Shogi (J)* deja el bucle de espera del APU y llega
a su pantalla de título.

**0.6.4** arregla las IRQ de `$4200`: los bits 6 y 5 son H y V (estaban
intercambiados), y el contador H avanza durante la línea con detección de cruce
del objetivo, no sólo en H=0. *Final Fantasy Mystic Quest* deja de esperar una
IRQ de V que nunca llegaba y empieza a dibujar; el resto de juegos de prueba
sigue igual.

**0.6.5** añade la piel **Frutiger Aero** a los dos binarios: degradado de cielo
a agua, marco de cristal, burbujas y bisel brillante alrededor de la imagen;
About, Input y los botones usan el mismo tratamiento, y la barra de menús toma
el fondo azul hielo. También corrige el DMA a `$2180-$2183`: ahora escribe por
el puerto de WRAM en lugar de enviar los bytes al PPU, así que las subidas de
código/tablas a WRAM no pierden datos ni corrompen la VRAM. FFMQ sigue
arrancando pero sus tilemaps aún necesitan una pasada de PPU.

**0.6.6** corrige el alcance del tema: Aero va en la **barra de título**, los
**menús** y los **botones**, no alrededor de la imagen. La ventana vuelve a
escalar el framebuffer a todo el cliente con proporción 256:224, también al
maximizar; GDI usa un bitmap intermedio y repinta en `WM_PAINT`, así que ya no
parpadea en negro. El bucle normal ejecuta como máximo un frame por pasada y
descarta el tiempo perdido en vez de recuperarlo de golpe, que era lo que hacía
que SMW pareciera acelerarse tras un tirón. También se corrigen los modos DMA
2/5/6/7. FFMQ sigue pendiente de la ruta de tilemaps.

**0.6.7** mantiene el resto del tiempo entre pasadas en vez de ponerlo a cero
en cada frame, así que el ritmo normal se queda en los 60,1 Hz de la SNES y no
se queda en ~57 cuando el trabajo y `Sleep` se pasan un poco. La línea de IRQ
respeta los bits H/V de `$4200`, cae al deshabilitarla o reconocerla y
`$213C/$213D` devuelven la posición real del haz; el BRK nativo usa `$FFE6`.
La barra Aero calcula su rectángulo desde el origen del cliente, pide el marco
de cristal a DWM y dibuja el borde, así que el título no se queda con el marco
nativo. FFMQ ya pasa de su rutina de sincronización, pero sigue en pantalla
forzada en blanco: queda la ruta de tilemaps.

**0.6.8** limpia la imagen: el cartucho se presenta en un banner que desaparece
a los 2,5 s y la tira de diagnóstico queda oculta salvo que se pulse F12. El
halving de color fijo promedia principal + fijo, como el PPU, en vez de dividir
sólo el principal.


**0.6.9** ordena la composición como el PPU: las capas y los sprites se
dibujan con su prioridad real, el bit de prioridad alta de BG3 en el modo 1
incluido. Los registros de scroll comparten los dos latch de byte del hardware,
el scroll se reduce a 10 bits y los mapas 64x64 envuelven antes de elegir
pantalla, así que el mapa del mundo de Super Mario World deja de llenarse de
estrellas y baldosas rotas. Un DMA de longitud cero transfiere 64 KiB, y la
salida de audio corrige el resampler según los frames encolados en waveOut.

**0.6.10** corrige los patrones de la HDMA: los modos 2 y 6 escriben los dos
bytes en el mismo registro B, y los modos 3, 5 y 7 usan su secuencia real. Las
tablas de scroll y color por línea dejan de derramarse al registro vecino, que
rompía el fondo de E.V.O. y los efectos raster de otros juegos.

**0.6.11** estabiliza el audio y el ritmo: seis buffers de waveOut con cebado
inicial, relleno de silencio sólo si la tarjeta se queda sin nada, y un lazo que
recupera como mucho dos frames en vez de tirar todo el atraso. Tab se consulta
con `GetAsyncKeyState` para que un key-up perdido no deje el avance rápido fijo.

**0.6.12** mueve el bombeo de audio a un hilo propio con el anillo protegido,
así que pintar la ventana o un frame lento ya no vacía la cola de waveOut. La
traducción de tilemaps de VMAIN (`$2115` bits 2-3) coloca las subidas
secuenciales en el layout 32x32/64x32/32x64 del PPU; sin ella, juegos como
Super Famista 5 dejaban el BG apuntando a datos de tiles y la pantalla se
llenaba de rayas.

**0.6.13** baja la latencia de audio a unos 25 ms (cuatro buffers de 6 ms) y
hace que el resampler siga la cola de forma continua con hasta un 5% de
corrección. A 59 fps el audio ya no se queda atrás respecto al vídeo, que era
el desfase de Mega Man X.

**0.6.14** corrige el mapeo LoROM para bancos por encima de $BF: las ROMs de
2.5 MB como Super Famista 5 se reflejaban en los primeros 2 MB y cargaban
basura en VRAM. También arrastra el exceso de ciclos de cada instrucción a la
siguiente línea de CPU, así que el APU deja de generar un 0.6% de muestras de
más y la música no se desfasa del vídeo.

**0.6.15** corrige `JMP (abs)` para que lea el puntero del banco de programa
y no del banco de datos, y mantiene latido el flag TIMEUP de IRQ aunque se
desactiven las interrupciones en `$4200` (sólo `$4211` lo limpia). Final Fantasy
Mystic Quest pasa del cuelgue en `$B866` a su parada conocida en `$8254`. Las
baldosas de sprite `$100-$1FF` usan la página de OBSEL en vez de un `$1000`
extra, que partía los sprites grandes.

**0.6.16** hace que `($dp)`, `($dp,X)` e `[($dp)]` direccionen a través del
banco de datos. Acceder al banco cero corrompía la tabla de DMA de sprites de
Mega Man X: el logo del título y las capas de sprites no aparecían. Con el
arreglo el título se dibuja correctamente, y el nivel también cuando se fuerza
el handshake del APU en una prueba aislada. Aerobiz arranca sin basura en los
registros del PPU. Mega Man X sigue detenido en su handshake del APU, que es el
siguiente trabajo.

**0.6.17** añade el coprocesador SA-1: un segundo 65816, 2 KiB de I-RAM, las
ventanas bancarias de ROM/BW-RAM, los registros de bitmap y aritmética, el
temporizador y las DMA normal y de conversión de caracteres. Super Mario RPG
arranca, muestra su logo y ejecuta el código de arranque del SA-1; el
intercambio de comandos con el S-CPU queda pendiente. También corrige `JMP` y
`JSR` absolutos para que usen el banco de programa y no el de datos.

**0.6.18** corrige el acceso a los puertos del APU: la comprobación miraba sólo
los 16 bits bajos, así que escribir en `$7E:2140-$7E:217F` (WRAM) se confundía
con los puertos `$2140-$217F`. La subida del driver de sonido de Super Mario RPG
usa justo `$7E:2140`, y cada byte reiniciaba el IPL del APU; el juego se quedaba
esperando para siempre en su handshake de NMI. Ahora la espera termina y el
juego sigue su secuencia de arranque.

**0.6.27** restaura los créditos iniciales de FEDA: el nibble de base de caracteres de BG selecciona bloques de 0x1000 palabras de VRAM, así que la base a media escala que se probó durante el trabajo de las 239 líneas desplazaba cada glifo al vecino y los créditos parecían dos imágenes superpuestas. Una prueba del PPU fija ahora esa base. Las filas padre de los submenús se dibujan owner-draw para que Load State y Save State no se solapen, y los sprites se leen por línea con el modo 7 enmascarando cada producto, lo que mantiene rápida la intro sin cambiar la imagen.

**0.6.28** deja que *Final Fantasy Mystic Quest* llegue a su pantalla de título: la IRQ de temporizador sigue ahora las reglas de coincidencia del S-CPU. Los bits 5 y 4 de `$4200` arman por separado las condiciones de V y H, el flag se engancha en el flanco ascendente de la condición armada, y escribir `$4200` con los dos bits a cero cae la línea. El modelo antiguo mantenía un latch viejo después de que el manejador rearmara los temporizadores en mitad de línea, así que la segunda IRQ de mitad de frame de FFMQ corría en una línea par donde su rutina de división por cirugía de ciclos se desincronizaba hasta un BRK/STP. STP también se despierta con NMI, como el silicio del 65816.

**0.6.29** corrige el modo de índice de 8 bits del 65816: `SEP #$10`, `PLP` y `RTI` ponen a cero los bytes altos de X e Y cuando el flag de tamaño pasa a 8 bits, como hace el silicio. La demo *attract* de FFMQ (tras ~35 s de título) indexa su tabla de manejadores con el byte alto stale de A después de un `TAX` de 8 bits; con X con byte alto basura, `JMP ($F417,X)` salía de la tabla y caía en la trampa BRK/STP del juego (PC `$00:8254`) a los ~45 s. Con los bytes altos limpios, la demo pasa esa transición y reproduce varias escenas más; todavía llega a `$00:8254` más adelante, al inicio de la primera transición del attract, donde las IRQ de línea que interrumpen el código de transición van un ciclo o dos desincronizadas.

**0.6.30** corrige el modo `(d,S),Y` del 65816: debe leer el puntero de 16 bits de la pila antes de sumar Y. La implementación anterior accedía directo a `S+offset+Y`, así que el trampolín de llamada lejana de FFMQ en `$00:97BE` leía una palabra de la pila en vez de la tabla de manejadores de `$02:EF0E`, enviaba la llamada a una trampa BRK en `$02:008B` y congelaba la demo en `$00:8254` justo al empezar la primera transición de escena. Con la lectura del puntero arreglada, la demo *attract* de FFMQ ya hace su bucle completo de escenas (scaneado de 20.000 frames sin STP, brillo y hash de todos los frames cambiantes). Tests de CPU fijan el modo para `LDA` y `STA` en los dos tamaños de acumulador.

**0.6.31** deja de pintar el rótulo *SCREEN FORCED BLANK* sobre la imagen: sólo aparece cuando la pantalla estuvo en blanco forzado durante todo el periodo visible. Final Fantasy Mystic Quest activa el blanco forzado de `INIDISP` en las últimas líneas del frame y lo apaga en el vblank, así que al terminar el frame el registro está en blanco aunque la imagen ya se haya dibujado; el rótulo tapaba diálogos y combates. Cualquier línea visible dibujada con el blanco forzado apagado marca el frame y el aviso no se pinta. Tests de DMA fijan los dos casos.

**0.6.32** quita el bamboleo de tono de la música: el ajuste que mantiene la cola de waveOut en dos buffers se calculaba con la cola contada en buffers enteros de 6 ms, así que cada buffer que cruzaba el límite lo movía un 2 %, y el tope del ±5 % permitía otra vez esas oscilaciones en cuanto la cola se vaciaba. Ahora la cola es la diferencia entre los frames escritos y los que la tarjeta dice haber reproducido (`waveOutGetPosition`), promediada durante un tercio de segundo, y el ajuste se queda dentro del ±0,5 % moviéndose menos de un 0,02 % por frame; el resampler conserva un tope del ±1 % como red de seguridad. Los tests de audio reproducen un minuto del flujo de 32.040,5 Hz en una tarjeta de 32.040 Hz y fijan el ajuste en régimen, la respuesta a un solo buffer y el tope.

**0.6.33** corrige los temporizadores del SPC700: cada temporizador compara su `TnTARGET` con un contador de 8 bits que avanza cada 128 ciclos (16 en el temporizador 2) y se recarga al acertar, `$FD-$FF` devuelven la cuenta de desbordamientos de 4 bits y leerlos la limpia, y los bits 4 y 5 de `$F1` limpian los puertos de entrada en vez de los temporizadores. El modelo anterior metía el target en el periodo y sólo conmutaba un bit cada 256 cuentas, así que la espera del arranque de *Final Fantasy Mystic Quest* sobre el temporizador 1 (`MOV Y,$FE` ; `BEQ`) giraba unas 250 veces más de lo debido: el driver de sonido se sube en el primer desbordamiento, la imagen aparece unos 165 frames antes y la WRAM emulada coincide con la de snes9x a menos de una docena de bytes en vez de unos pocos cientos. El test del APU fija la espera sondeada, el pestillo que se limpia al leer y el desbordamiento de 4 bits.

**0.6.26** renderiza siempre el frame completo de 239 líneas, como Mednafen: FEDA coloca la narración en las líneas 224-238 sin activar el bit 2 de `SETINI`, así que el límite de 224 líneas cortaba la tercera línea. El núcleo usa el vblank de 23 líneas para mantener los 262 barridos y los backends escalan la altura activa conservando la proporción.

**0.6.25** ajusta el reloj del APU a 1,025296 MHz (24.607.104 / 24) frente al S-CPU NTSC, en vez del 1,024 MHz redondeado, y el resampler toma 32.040 Hz. La música deja de sonar un 0,13% más grave y de desfasarse poco a poco respecto al vídeo.

**0.6.24** unifica el compositor del PPU en un único recorrido de prioridad por
línea, de delante hacia atrás, con la tabla de prioridad de sprites de cada modo
y el bit de alta prioridad de BG3; las capas de baja prioridad ya no tapan a las
altas y el modo 7 usa su propio orden de BG y sprites. El modo 7 respeta los bits
de repetición de `M7SEL` y el color directo de `$2130`: sólo repite la pantalla
para los valores 0 y 1 y los modos 3/4/7 toman los bits bajos de cada canal del
tilemap en vez de CGRAM, así que el logo de Aerobiz deja de salir negro. El
S-DSP aplica `MVOLL`/`MVOLR` a la mezcla y limpia `ENDX` en cualquier escritura,
y el limitador de frames ejecuta como mucho un frame por pasada y descarta el
atraso sobrante para que un parón no presente dos frames seguidos y luego un
hueco largo.

**0.6.23** corrige el renderizado de sprites grandes. La base de tiles OBJ usa
los 16 KiB de `OBSEL` y respeta el hueco de *name select*, el volteo horizontal
refleja la rejilla completa y el vertical cada bloque del ancho (con
envolvimiento dentro de la rejilla de 16x16) y
`OAMDATA` direcciona bytes: la tabla baja empareja sus 512 bytes y la alta se
escribe byte a byte, de modo que una DMA de 544 bytes ya no pisa los sprites 0-7
con la tabla alta. También ajusta el pestillo compartido de `BGnHOFS` al orden
real de escritura por bytes.

**0.6.22** permite al SA-1 escribir sus propios registros de banco de ROM
(`$2220-$2229`). Antes sólo los decodificaba la ruta del S-CPU, así que el
coprocesador no podía elegir el banco desde el que ejecuta. Super Mario RPG
llega ahora al handshake del comando `$11`: el S-CPU espera `$4D` en I-RAM
mientras el SA-1 está en su bucle de reposo en `00:82BF`.

**0.6.21** corrige `PLB`: el 65816 sólo carga el banco de datos desde la pila y
no toca las banderas N y Z. La actualización anterior podía desviar un salto
posterior y descolocar la pila del SA-1. Super Mario RPG todavía no arranca: tras
el comando `$11` el SA-1 acaba ejecutando código del banco `$7F`, fuera de su
mapa, y hay que localizar qué llamada devuelve ese banco.

**0.6.20** revierte el remapeo especulativo de 0.6.19 tras contrastarlo con la
referencia de hardware: la ventana de I-RAM del S-CPU se protege con SIWP y las
del SA-1 con CIWP, y un bit puesto permite la escritura. El intercambio de
registros y los accesos a `$7E/$7F` y `$4212` de 0.6.19 eran incorrectos. Se
mantiene el registro CIWP (`$222A`) y su prueba de regresión. Super Mario RPG
sigue detenido en el handshake de `$3002`.

### Feda: el fondo se pintaba opaco por culpa del arnés, no del PPU

- [x] **Cerrado (0.6.63).** Lo que 0.6.62 midió como «snes9x deja 28.672
      píxeles en CGRAM[0] donde este core pinta CGRAM[1]» era el grabador de
      referencia leyendo RGB565 como píxeles de 32 bits sobre filas de 512
      píxeles: se quedaba con las columnas pares y tiraba el resto. Con el paso
      de fila correcto (`stride/2` en palabras de 16 bits) y sin el aviso
      SCREEN FORCED BLANK que este core pinta encima de los frames en blanco
      forzado, 243 de los 320 frames de la intro de Feda salen idénticos píxel
      a píxel (diferencia 0.00) y todos los anteriores al frame 200 son exactos.
      El arnés queda en el repo: `tools/refrec.cpp`, `tools/refcmp.py` y
      `tools/refrun.sh`, con la comparación leyendo por memoria mapeada.
- [x] **Cerrado (0.6.64).** El fade arrancaba antes porque el bucle de espera del
      arranque terminaba 15 frames antes. El juego sube el driver al SPC desde
      `$C5:0390` y entre trozo y trozo se mete en un retardo de 65.536 vueltas en
      `$C5:053B`: seis pares `PHX`/`PLX`, `DEX` y `BNE`, con los índices a 16
      bits. Este core cobraba un ciclo de menos a cada `PHA`/`PHX`/`PHY` y a cada
      `PLA`/`PLX`/`PLY` de 16 bits: el ciclo interno que el push y el pull
      necesitan no sale gratis del acceso extra a la pila, que es lo que dice la
      hoja del 65816 con su «add 1 cycle if m=0». Con el ciclo puesto la subida
      empieza en el frame 105 contra 106 de snes9x (antes 91) y, de 0 a 400
      frames, Feda pasa de 297 a 325 frames idénticos a píxel (74.2% a 81.2%,
      error medio 0.97 a 0.24, peor frame 5.67 a 2.14), con los 200 primeros
      exactos. El instrumento queda en `tools/mktiming.py`: una LoROM por prueba
      que cuenta iteraciones en WRAM, con el par `PHX`/`PLX` de 16 bits medido a
      8.67 ciclos aquí y 8.92 en snes9x.
- [x] **Cerrado (0.6.64).** La otra mitad del adelanto era la velocidad de la
      ROM. El bit FastROM de la cabecera sólo dice que la ROM *puede* ir a 6
      puntos por acceso; la consola arranca lenta y es `$420D` (MEMSEL) lo que
      conmuta los bancos `$80-$FF`. Tratar ese bit como la velocidad dejaba el
      borrado de WRAM del arranque un 25% rápido, cuatro frames por delante.
- [ ] **Abierto (0.6.64).** Queda una diferencia de fase de uno a dos frames en
      los frames 271-299 y 400-449, donde el mejor emparejamiento es el frame
      vecino (error 2.14 en el peor, 0.26 de media en 600 frames). Son fases
      que vuelven a depender del tiempo del SPC; la siguiente pista es comparar
      el PC del SPC700 en ambos núcleos, no sólo el del S-CPU.

### Doraemon: el salto indirecto y el descompresor

- [x] **Cerrado (0.6.69).** `JMP (abs)` leía su puntero del banco de programa.
      El despachador de estados del juego, en `$80:8068`, es un `JMP ($08)` que
      corre desde el banco de ROM `$C0`: el puntero vive en la página directa,
      en `$00:0008`, y este core formaba la dirección del puntero con `PB`, así
      que leía `$C0:0008`, que es ROM. Todos los despachos caían en el mismo
      byte de ROM, el juego se iba a la rutina de `BRK` y se quedaba en un
      `DEY`/`BNE` en `$C0:85C8` el resto de la partida: 150 frames en negro
      contra la intro de snes9x, que ya está en pantalla en el frame 11.
      `Mode::Ind` hace ahora lo que `AbsoluteIndirect` de snes9x,
      `S9xGetWord(addr)` sin banco en la dirección, y deja `PB` intacto para el
      destino, que es como lo ejecuta el 65816. Los otros seis juegos de la
      comparación no se mueven (Mega Man X 150/150 exactos, Super Mario World
      149, Super Famista 5 135, Aerobiz 120, Mystic Quest 117, Super Mario RPG
      100) y `TestJumpIndirectBankZero` fija el caso que fallaba: un
      `JMP ($0020)` con `PB = $80` y el puntero en WRAM del banco cero, que con
      el código viejo dejaba `PC` en `$EAEA`.
- [x] **Cerrado (0.6.70).** El fade-in levanta la pantalla del juego. La causa
      no era el descompresor sino el contenido de la WRAM al encender: el juego
      lee WRAM sin escribir antes (`$C0:8152` busca su firma de arranque en frío
      `"SAS"` en `$00:0428`) y la ruta de carga hace DMA a VRAM de los 8 KiB de
      `$7E:8000` que ninguna rutina ha llenado todavía, así que con la WRAM a
      cero los tiles eran ceros, todo salía transparente y el fade-in subía a
      blanco liso donde la referencia dibuja su anillo. `S9xReset` de snes9x
      hace `memset(Memory.RAM, 0x55, ...)` (cpu.cpp:101) y deja la VRAM a cero:
      `Bus::Reset` llena ahora la WRAM con `$55`. Doraemon pasa de 11 a 150
      frames exactos de 150 (media 23.78 -> 0.00) y los otros diez juegos de la
      comparación no se mueven ni un frame.
- [x] **Cerrado (0.6.70).** La referencia de este cartucho estaba mal grabada.
      snes9x puntúa la ROM como HiROM (su cabecera lleva `$E5` de región y `$00`
      de map mode, así que `ScoreLoROM` pierde) y además desentrelaza la imagen,
      con lo que toda lectura de los bancos `$C1-$CF` sale de otro offset. Hay
      que grabar la referencia con `Settings.ForceLoROM` puesto antes de
      `retro_load_game` (`FORCE_LOROM=1`, documentado en `tools/refrec.cpp`).
      Con eso, los dos núcleos coinciden instrucción a instrucción: en 45 frames
      sólo difiere el bucle de espera de `$C0:826B` (7.143 vueltas más aquí) y
      que el cargador de paleta entra un frame antes. La teoría del descompresor
      de 0.6.69 queda descartada: `$C0:8B74` corre igual en ambos y el
      `$955EBFC7` de `$C6:6491` es el recuento de bytes del propio fichero.

## 0.7.0 "Input and timing"

**Hecho parcial en 0.5.6.** The Emulation menu pauses, advances one frame and
resets the console; holding Tab runs at the selected 2x/4x/8x speed. Input already
reaches the auto-joypad registers from the configured keys.

- [x] Read the configured keys (`Config::joyKeys`) every frame and drive the
      `$4016`/`$4017` auto-joypad registers.
- [ ] XInput gamepads (a system DLL, so the no-dependency rule still holds) and
      a controller column next to the keyboard column in the input window.
- [x] Pause, frame advance, fast-forward (2x/4x/8x) and reset, wired into the
      Emulation menu and accelerators (P, F10, Tab, Ctrl+R).
- [x] A stable 60.0988 Hz / 50.0 Hz (PAL) pacing loop and frame skip: when the
      host falls more than a frame behind, the extra frames run without
      redrawing and the title reports how many were skipped (`0.6.41`,
      `0.6.43`).
- [x] Region detection from the header (`0.6.41`); a manual override is still
      missing.

## 0.8.0 "Compatibility and quality of life"

- [ ] Recent ROM list and a ROM browser window.
- [x] Automatic SRAM load/save with a size taken from the header (`0.6.42`):
      the header's RAM size byte sizes the buffer, a `.srm` next to the ROM is
      read on load, and the frontend flushes it on exit, on state save, before
      switching ROMs and every five seconds when the game wrote to it.
- [x] The repository ships no commercial ROM images (`0.6.45`): the two
      cartridges tracked since 0.4.26 were purged from the history and
      `.gitignore` keeps ROM images out.
- [ ] Cheats: Game Genie and Pro Action Replay codes.
- [ ] IPS/BPS patch loading.
- [ ] Screenshot to PNG/BMP, fullscreen, integer scaling and aspect-ratio lock.
- [ ] Savestate thumbnails and a slot picker showing the ROM title and date.
- [x] `--help`/`--version` flags (`0.6.44`); per-ROM settings are still
      missing.

## Timing work (0.6.34 ->)

- [x] **SPC700 boots in step with the S-CPU (0.6.35).** Apu::Reset no longer
      pre-runs the IPL to the $BBAA announcement. On real hardware the SPC is
      ~3.5x slower than the S-CPU, so the first S-CPU poll of $2140 happens
      while the IPL is still clearing ARAM and the ports read 00. The old
      pre-boot made Final Fantasy Mystic Quest see $BBAA at $0D:8044
      CPX $2140, skip the $0D:8049 driver-init block (scrub $05FF-$0508, set
      $48/$05/$00, JMP $0D:815C) and boot into a degenerate state; snes9x and
      the real machine read 00, execute the block and upload the audio driver.
      Frame-0 move-by-move now lines up (both emulators enter the block, then
      park in the same bank-0C engine spin), and by frame 120 both S-CPUs sit
      in the identical $0C:8009-800E wait loop.
- [x] **Slow ROM wait states (0.6.34).** Carts with header $7FD5 bit 4 clear are
      slow ROM: every ROM/SRAM access costs 8 master clocks instead of 6, like
      the real cart and snes9x. Final Fantasy Mystic Quest (LoROM, $7FD5=0x20)
      was running at the fast-ROM rate and retired ~17,135 S-CPU
      instructions/frame against snes9x's ~13,384 for the same 59,561-cycle
      budget; its APU upload ran at ~200 port-0 blocks/frame instead of ~182.
      The wait states drop it to ~13,966 instructions and ~191 blocks/frame.
- [x] **Real bus cost for every access, plus DMA/HDMA time (0.6.36).**
      `AccessDots` now mirrors snes9x's `memory_speed()` / bsnes' `CPU::read`
      completely: ROM and SRAM 8 clocks (6 in banks `$80-$FF` when the header
      sets FastROM), WRAM and its low mirrors 8, the PPU/APU ports and the
      internal CPU registers at `$4200-$43FF` 6, and the joypad ports
      `$4016/$4017` 12. `$420B` DMA was moving data for free and now holds the
      CPU off the bus for 8 clocks per byte (`SLOW_ONE_CYCLE` in snes9x), and
      HDMA charges 8 clocks per table fetch and per byte written, taken out of
      that scanline's CPU budget. The SPC keeps its own clock over the time the
      CPU loses to either engine, so the music rate does not drift.
- [ ] **Two measurement traps worth remembering.** The `ffmq.smc` tracked in
      the repo root is a 237,104-byte dump with no valid header (`$7FD5`
      garbage, no code at `$0D:8000`); every FFMQ figure measured from it is
      meaningless. Use the ROM inside `Final Fantasy - Mystic Quest (U)
      (V1.1).zip` (524,800 bytes with a 0x200 copier header, strip it). The
      earlier note that "ours runs the transfer at `$0D:84C7` while snes9x runs
      `$0D:80C1`" was an artifact of that dump: with the real ROM both sit in
      the same `$0D:80C1-$0D:80D4` handshake. The "26.5 spins per block" figure
      came from counting instructions between two loop labels that span a whole
      block; the real figure is 5.9 (snes9x 5.6).
- [ ] **Trampa: la RMW en memoria sigue a `M` (0.6.83).** `INC/DEC/ASL/LSR/ROL/ROR`
      sobre memoria parecían ser siempre de un byte y no lo son: con `M=0` mueven
      **16 bits**. Cambiarlos a byte ancho baja Super Mario World de 283 a 166
      frames exactos de 600 (misma grabación, misma referencia) y hace fallar
      `cputest-full` en el test `0067`, que es la fuente de verdad. Se comprueba con un ROM de sonda
      (`ASL $0300` con `$0300=$00`, `$0301=$01` y `M=0`): snes9x deja
      `$0301=$02` y este core también debe hacerlo. `TSB/TRB` siguen igual,
      también a `M`.
- [ ] **El presupuesto de CPU por frame no son 59.561 ciclos, son 57.815.** El
      refresco de DRAM se lleva 40 clocks maestros por línea (6,67 ciclos × 262
      = 1.746), así que `TotalCycles()` crece 57.815 por frame y ése es el
      divisor para sacar el coste de un bucle: el ROM `nop` de
      `tools/mktiming.py` da 3.269 vueltas por frame, es decir **17,7 ciclos por
      vuelta** contra **19,0** de snes9x. Trampa al leer el par nop/nop2: el
      bucle corre desde el banco `$00`, donde cada fetch cuesta 8 clocks, así
      que el `NOP` extra vale **2,33** ciclos y no 2; con 2 sale un coste de
      15,2 y 8.300 ciclos por frame que parecen perdidos y no existen. Y el
      bucle debe empezar en página (`kLoopAddress`): un `BRA` que cruza página
      cuesta un ciclo más y se lee como si el cuerpo fuera más lento.
- [ ] Close the residual ~4% timing gap on FFMQ against snes9x. With the fixes
      above the SPC700 is in lockstep (4,777 instructions and 17,060 APU
      cycles/frame in both) and the S-CPU retires 14,164 instructions/frame
      against snes9x's 13,600, with the APU upload at 682 port-0 writes/frame
      against 672. The rest is phase, not cost: snes9x advances the SPC at the
      moment of an APU port access while this core advances it once per
      instruction, so the echo of a port write is seen up to one instruction
      late and the handshake spins 5.9 times per byte instead of 5.6. Closing
      it means syncing the APU inside the bus access, which needs the
      instruction's partial cycle position. Measured again after `0.6.72`: the
      intro starts at frame 108 where snes9x starts at 112, the lead stays at
      three frames for the rest of the recording (it does not grow), and every
      Mode 7 and WRAM value agrees once the frames are shifted, so this is the
      last thing between this core and a pixel exact Mystic Quest.
- [x] **La ALU multiplica y divide con el reloj maestro, no con el bus
      (0.6.72).** El cristal de la intro de Mystic Quest salía negro porque
      `StepAlu` sólo avanzaba desde `Read`/`Write` y la matriz de Mode 7 se
      calcula en `$0C:8AC8` con dos `XBA` y un `PLP` de espera, instrucciones
      que no tocan el bus: la división se leía a un tercio de su recorrido y la
      escala salía a la mitad. `Bus::BeginInstruction`/`EndInstruction` la
      completan con la longitud de cada instrucción; ver la entrada 0.6.72 del
      changelog para las cifras.
- [x] **Pila de 16 bits cobrada entera (`0.6.64`).** `PHA/PHX/PHY` y
      `PLA/PLX/PLY` pagaban el acceso extra a la pila pero no el ciclo interno
      (`+1` si `m=0`/`x=0`), dos ciclos por vuelta en el bucle de espera del
      arranque de Feda; ver la sección de Feda para las cifras y
      `tools/mktiming.py` para el instrumento.
- [x] Frame skip (`0.6.43`, moved from 0.7.0).

## 1.0.0 "Playable"

- [ ] Pass a compatibility suite of test ROMs (CPU, PPU, DMA, SPC700, timing).
      Started in `0.6.46`: `tools/compat.cpp` runs a ROM headlessly and decodes
      the text console (`tile index == character code`) that most of higan's
      `snes-test-roms` suite draws, so the whole directory runs unattended.
      With all 207 ROMs at 1200 frames, 16 report pass and 12 report failure
      (plus the two SA-1 ROMs the separate harness runs); the rest draw no text
      console and still need a picture comparison.
      Fixed so far: decimal ADC/SBC (`0.6.46`) and the multiply/divide ALU
      (`0.6.46`), which turned eight ADC/SBC ROMs and `mul_behavior` green, the
      SPC700 timer target registers (`0.6.49`, moved to the right pair in
      `0.6.52`), which turned `test_timer_stop` green, and the SPC700 TEST
      register (`0.6.50`), which turned `test_timer_speed` and
      `test_timer_speed2` green.
      Still failing: the blargg timer tests (`freezes2`,
      `timer_at_power_reset`, `test_timer_stop2`, `test_write_disable`), `mul_timing`/`div_timing`,
      `div_behavior` #6-#7 (the garbage a mid-flight WRDIVB leaves behind),
      the four blargg SPC ROMs, `test_tsc` and the two SA-1 ROMs.
      The counter work in `0.6.47` closed the register side of the timing
      question: `$2137`/`$213C`/`$213D`/`$213F` now latch and read like the
      S-PPU. Tracing the blargg timer ROMs (`Bus::SetIoTrace`, one line per
      access to `$2100-$43FF` with the beam position) shows they never read
      those registers at all: 43,175 of their IO reads out of 44,121 are
      `BIT $4212`, a vblank wait, and the number they print is a loop count
      between frames. What they compare is therefore the S-CPU's position
      *inside* a scanline against the PPU, which the scanline scheduler cannot
      fake: it needs the CPU stepped in dots. The measurable gain is paulb-nl's
      `frame_timing_test`, which drew nothing before because the H counter
      froze while the CPU sat in `WAI`. `test_timer_speed` stops right after
      printing the `1A` label: its verdict routine (`$87AE`) prints a bare
      `Failed` for status 1 and `Failed #n` for anything above, so the second
      measurement was rejected without ever printing a count, and the CPU then
      parks in the `$882B` `BRA *` halt. The first case (`0A 2731`) matches the
      count blargg's own notes expect, so the frame length is right and the
      difference is inside the `1A` loop.
      **What the timer ROMs actually measure (`0.6.49`)**: not the S-CPU at all.
      `$8A85` uploads a 48-byte SPC700 program through the IPL (the table at
      `$8ABA`, each case patched in as the second byte) and runs it at ARAM
      `$0002`; the program sets timer 0 going, waits for one overflow, counts
      `ADDW YA,$00 / MOV X,$FD / BEQ` iterations until the next one and sends
      the count back in ports 2/3. `blargg_2010-03-14/notes.txt` gives the
      expected per-iteration cycle counts, `base + (15 >> (3 - timer_speed))`
      with `base = 1 + (1 << clock_speed)`, i.e. 3, 5, 9, 17 for the `0A`-`3A`
      cases: the cases differ only in the byte written to the TEST register
      (`$F0`), so what they exercise is the **wait states the RAM-disable bits
      add to SPC700 memory accesses**.
      **Corrected in `0.6.52`**: those ROMs measure the clocks between two
      overflows, not the target value, so the shifted map of `0.6.49` satisfied
      them while real drivers (Super Mario World sets timer 0's target at `$FA`)
      were left with a timer that never fired. The targets are at `$FA`-`$FC`
      and `$F8`/`$F9` are plain RAM.
      **Fixed in `0.6.50`**: bits 4-5 of TEST take the internal RAM out of the
      circuit and bits 6-7 do the same to the I/O registers; an access to the
      disabled side costs `2^n` clocks instead of one (four at a time on the I/O
      side), which is what the ranges encode — the driver's loop measures 12,
      20, 36 and 68 clocks per iteration for the `0A`-`3A` cases, and `+4` or
      `+28` on top of each for the `4A`-`7A` and `CA`-`FA` ones. `test_timer_speed`
      and `test_timer_speed2` pass now. The SPC ROMs fail the same kind
      of test one level down (`spc_mem_access_times` prints a table of
      per-opcode cycle times), so they wait on a cycle-accurate SPC700.
- [x] DMA and HDMA channels with the full register set (`0.6.48`). The engine
      only ran A -> B and its source address was 16 bits wide: DMAP bit 7 (the
      B -> A direction) was skipped outright, so a game copying OAM or a data
      port back into memory got nothing, bit 4 (decrement) was ignored, and the
      `$43x4` bank was dropped, so a transfer from `$01:8000` quietly read
      `$00:8000`. The B bus is now read through the same PPU, APU and `$2180`
      ports the S-CPU sees, the address walks down as well as up, and the A bus
      refuses `$21xx`, `$40xx`, `$42xx` and `$43xx` (and WRAM-to-WRAM through
      `$2180`) the way the hardware does, reading zero and dropping the write
      instead of poking the PPU (bsnes `CPU::Channel::validA`). HDMA already
      had modes 0-7, direct and indirect tables and the repeat bit; what it
      still lacks is per-dot timing, since it runs once per line rather than at
      dot 0 of each line.
- [x] **The line a per-line write reaches (0.6.81).** Both approximations of
      the frame loop were one line out, and each one was measured on a cartridge
      built for it: `tools/mkline.py` writes a flat white BG1 with a direct HDMA
      table on `$2100` (one entry per line, eight bright rows at the top), the
      same picture with a V-IRQ at line 100 that blanks the screen, and a
      control with neither; `tools/linecheck.py` records all three on both cores
      and requires every frame from the second on to be pixel identical. The
      HDMA one was spending an entry on the pre-render line, which is never
      shown, so the first row of the picture read the table's second entry and
      every per-line effect sat one line high: snes9x spends no transfer on V=0
      and still feeds the engine the line past the picture, and the loop now
      does the same. The render one was drawing line N before its own slice, so
      a V-IRQ handler's write landed on N+1; snes9x draws the line after
      `HCOUNTER_MAX`, so it now draws at the end of the slice and the handler's
      write reaches the row it fired on, H-IRQ splits included. What is still
      missing is the dot the sample is taken at: one register state per line
      means a mid-line split cannot show on the line it happens on, which is
      what per-dot rendering or a second sample at HBlank would give.
- [x] **Colour math on sprites and the 5-bit sum (0.6.82).** $2131 says which
      layers take part in the sum, and for sprites the answer depends on the
      palette: only 4-7 do. The renderer summed all of them, so Mystic Quest's
      intro flash (a fixed colour over the whole picture) tinted the logo's
      sprites, and the reference keeps them. The sum itself was also taken on
      the expanded 8-bit channels instead of the 5-bit CGRAM values, which
      rounds a halved sum one step high (24 against 23). `MathColor` and
      `ApplySubMath` now do the arithmetic in 5 bits and the fixed colour of
      `$2132` is resolved through the brightness ramp once per line, which is
      what `IPPU.XB` holds in snes9x. `tools/mkspr.py` grew the `mathsub`
      variants, with `$2130`/`$2131`/`$2132` taken from the environment, to
      find it: eight sprite palettes over one background, one rebuild per
      register combination. Over 1200 frames of Mystic Quest the exact frames
      go from 943 to 996 and the total error from 13,335 to 359. What is left
      on the halved path is green: snes9x adds in its 6-bit green buffer and
      the hardware has 5 bits, so a handful of pixels per frame differ by one
      step of green that the reference itself rounds differently.
- [ ] **Phase drift against the reference.** With the picture matching, what is
      left on the action games is that the two cores reach the same picture at
      different frame numbers, and how far apart wanders: Bomberman 5's last 32
      frames are pixel-exact at lag -5, Super Mario World's best lag runs from
      -12 at frame 100 to +7 at 450 and its title ring is still a rotation step
      off at the best lag. A frame that matches at a constant lag is a picture
      that is right and a clock that is not, so the next instrument is the game
      clock itself: the frame counter, the SPC timer and the `$2137`/`$213F`
      reads a game uses to pace its animations, compared per frame the way
      `tools/refrec.cpp` already compares PC and INIDISP.
- [ ] Cycle-level accuracy fixes found by the suite.
- [ ] Direct3D 11 backend and the Vulkan placeholder replaced by a real backend
      (DirectDraw stays as a legacy entry or is dropped).
- [ ] Shader-based filters for the GL path (or a documented reason to stay
      with `GL_NEAREST`).
- [x] Automated CI: build 32 and 64 bit and run the host suites
      (`.github/workflows/ci.yml`, `0.6.39`). Running the headless test ROMs
      under Wine is still missing for lack of a Wine setup.
- [ ] Performance budget documented (target: 60 fps on a 2010-era CPU, single
      core, no threads).

## Cross-cutting work

- [x] Tests: the ZIP, cartridge, CPU, DMA and SPC700 tests exist (the latter
      runs `spctest.sfc`); the DMA suite covers WRAM-port uploads too. The PPU
      has a golden frame hash (`TestGoldenFrameHash`, FNV-1a over a synthetic
      mode 1 frame) and a savestate round-trip that compares the whole
      framebuffer.
- [ ] Documentation: keep `README.md` and the About dialog in sync with each
      release, and add a `docs/` page per subsystem.
- [ ] Localisation: the UI is US English only; Spanish is the author's language,
      so a resource-based string table is the prerequisite for translating it.
- [x] Packaging: keep both executables and `SHA256SUMS` in every release.
      Since `0.6.50` each release carries `SimpleSNES-<version>-win64.exe`,
      `-win32.exe` and a two-line `SHA256SUMS`, and the rolling `Latest` release
      carries the same files plus the generic `snes_emu64.exe`/`snes_emu32.exe`
      names, with its tag moved to the release commit.
- [x] **El `.exe` dice la versión que es (0.6.65).** `src/snes.rc` se quedó en
      `0.6.25` durante treinta y nueve versiones, así que Explorer, las
      propiedades del archivo y cualquier lector de recursos PE describían un
      binario 0.6.64 como 0.6.25. Ahora la lleva al día y `tests/version_tests.cpp`
      falla si el recurso no coincide con `EMU_VERSION` (cuádruple y cadenas) o
      si la entrada más nueva del changelog no es la versión actual. Los
      binarios de cada release se construyen en CI, se comprueban contra
      `EMU_VERSION` y se guardan versionados en `dist/`.

## Suggested order

```
0.3.0 bus + CPU ──► 0.4.0 PPU ──► 0.6.0 scanline ──► 0.7.0 input/timing ──► 1.0.0 playable
                        │                    ▲
                        └──► 0.5.0 APU ──────┘
```

The PPU is the first phase where the result is visible, so it is worth starting
it as soon as the CPU can run a loop and write registers. The APU is independent
of the rest and can be built in parallel.
