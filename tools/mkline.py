#!/usr/bin/env python3
"""Build the per-line ROMs that measure when a register write reaches the picture.

Two variants, both a flat white BG1 over a black backdrop so the only thing that
moves is the effect:

  hdma  A direct HDMA table on channel 0 writes $2100 (INIDISP) once per line,
        brightness (line // 4) % 16, so the picture is a set of 64-line bands.
        The table has 240 entries and is enabled once, so what it measures is
        which line the engine starts on: a core that runs HDMA only on the
        visible lines starts the table at the first visible row, and one that
        runs it through vblank the way the hardware does starts it 38 rows
        earlier.
  plain The control: the same picture with no HDMA and no IRQ.
  irq   A V-IRQ at line 100 blanks the screen ($2100 = 0). The row that goes
        black first is the row the handler's write reached, which says whether
        the line is drawn before or after its own HBlank.

Usage: python3 tools/mkline.py <plain|hdma|irq> [out.sfc]

Record on both cores and compare:

    tools/refrun.sh /tmp/line_hdma.sfc linehdma 8
    tools/refrun.sh /tmp/line_irq.sfc  lineirq  8
"""
import struct
import sys

ROM_BYTES = 0x8000
CODE = 0x8000            # $00:8000, the reset vector
HANDLER = 0x8300         # $00:8300
NMI_HANDLER = 0x8320     # $00:8320
TABLE = 0x8400           # $00:8400
IRQ_LINE = 100
TABLE_LINES = 240


def colour(index):
    index &= 0x0F
    r = (index * 4) & 0x1F
    g = (index * 8) & 0x1F
    b = (index * 16) & 0x1F
    return (b << 10) | (g << 5) | r


def lda(code, value):
    code.extend([0xA9, value & 0xFF])


def sta(code, address):
    code.extend([0x8D, address & 0xFF, (address >> 8) & 0xFF])


def build(variant):
    rom = bytearray(ROM_BYTES)
    code = bytearray()

    code.append(0x78)                        # SEI
    lda(code, 0x8F); sta(code, 0x2100)       # forced blank while we load
    lda(code, 0x00); sta(code, 0x2105)       # BGMODE 0
    lda(code, 0x04); sta(code, 0x2107)       # BG1 map at $0400, 32x32
    lda(code, 0x00); sta(code, 0x210B)       # BG1 characters at $0000

    lda(code, 0x00); sta(code, 0x2121)       # CGRAM 0: backdrop, black
    lda(code, 0x00); sta(code, 0x2122); sta(code, 0x2122)
    lda(code, 0x01); sta(code, 0x2121)       # CGRAM 1..15
    for i in range(15):
        word = colour(i + 1)
        lda(code, word & 0xFF); sta(code, 0x2122)
        lda(code, word >> 8); sta(code, 0x2122)

    lda(code, 0x80); sta(code, 0x2115)       # VMAIN: increment after $2119
    lda(code, 0x00); sta(code, 0x2116); sta(code, 0x2117)
    # 4bpp: each row is two words, planes 0-1 then planes 2-3, so a solid
    # colour 1 tile is sixteen words alternating $00FF and $0000.
    # 4bpp: words 0-7 are planes 0-1 of the eight rows, words 8-15 planes 2-3,
    # so colour 1 on every pixel is eight $00FF words and then eight zeroes.
    for _ in range(8):
        lda(code, 0xFF); sta(code, 0x2118); sta(code, 0x2119)
    for _ in range(8):
        lda(code, 0x00); sta(code, 0x2118); sta(code, 0x2119)
    # The tilemap at $0400 is already zero in VRAM, and entry $0000 is tile 0
    # with no flips, so every cell of the 32x32 map shows the solid tile.

    lda(code, 0x01); sta(code, 0x212C)       # TM: BG1 on the main screen
    lda(code, 0x0F); sta(code, 0x2100)       # screen on, full brightness

    if variant == 'hdma':
        lda(code, 0x00); sta(code, 0x4300)   # mode 0, direct, A -> B
        lda(code, 0x00); sta(code, 0x4301)   # BBAD: $2100, INIDISP
        lda(code, TABLE & 0xFF); sta(code, 0x4302)
        lda(code, (TABLE >> 8) & 0xFF); sta(code, 0x4303)
        lda(code, 0x00); sta(code, 0x4304)   # bank of the table
        lda(code, 0x01); sta(code, 0x420C)   # HDMAEN: channel 0
    elif variant == 'plain':
        pass                                 # control: no per-line writes at all
    elif variant == 'irq':
        lda(code, IRQ_LINE); sta(code, 0x4209)   # VTIMEL
        lda(code, 0x00); sta(code, 0x420A)       # VTIMEH
        lda(code, 0xA1); sta(code, 0x4200)       # NMI + V-IRQ + auto joypad
        code.append(0x58)                        # CLI
    else:
        raise SystemExit('unknown variant %r' % variant)

    loop = CODE + len(code)
    code.extend([0x80, 0xFE])                # BRA to itself
    if len(code) > HANDLER - CODE:
        raise SystemExit('code too big: %d bytes' % len(code))
    rom[CODE - 0x8000:CODE - 0x8000 + len(code)] = code

    handler = bytearray()
    handler.append(0x48)                     # PHA
    handler.extend([0xAD, 0x11, 0x42])       # LDA $4211: acknowledge
    lda(handler, 0x00); sta(handler, 0x2100)  # blank the rest of the frame
    handler.append(0x68)                     # PLA
    handler.append(0x40)                     # RTI
    off = HANDLER - 0x8000
    rom[off:off + len(handler)] = handler

    # The blank has to be undone every frame, or the screen stays dark after
    # the first V-IRQ. The NMI at the top of vblank is where a game would.
    nmi = bytearray()
    nmi.append(0x48)                     # PHA
    nmi.extend([0xAD, 0x10, 0x42])       # LDA $4210: acknowledge
    lda(nmi, 0x0F); sta(nmi, 0x2100)     # screen on again
    nmi.append(0x68)                     # PLA
    nmi.append(0x40)                     # RTI
    off = NMI_HANDLER - 0x8000
    rom[off:off + len(nmi)] = nmi

    if variant == 'hdma':
        table = bytearray()
        for line in range(TABLE_LINES):
            table.append(0x01)                       # one line per entry
            table.append(15 if line < 8 else 0)      # eight bright rows
        table.append(0x00)                           # terminator
        off = TABLE - 0x8000
        rom[off:off + len(table)] = table

    rom[0x7FC0:0x7FC0 + 21] = b'PER-LINE REGISTER TEST'[:21]
    rom[0x7FD5] = 0x20                       # LoROM
    rom[0x7FD6] = 0x00
    rom[0x7FD7] = 0x05                       # 32 KiB
    rom[0x7FD9] = 0x00
    rom[0x7FDA] = 0x33
    struct.pack_into('<H', rom, 0x7FFA, NMI_HANDLER)   # NMI
    struct.pack_into('<H', rom, 0x7FFC, 0x8000)   # RESET
    struct.pack_into('<H', rom, 0x7FFE, HANDLER)  # IRQ/BRK, emulation mode
    return bytes(rom)


if __name__ == '__main__':
    variant = sys.argv[1] if len(sys.argv) > 1 else 'hdma'
    out = sys.argv[2] if len(sys.argv) > 2 else '/tmp/line_%s.sfc' % variant
    data = build(variant)
    open(out, 'wb').write(data)
    print('wrote %s (%d bytes, variant %s)' % (out, len(data), variant))
