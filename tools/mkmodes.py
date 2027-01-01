#!/usr/bin/env python3
"""Build one LoROM image per background mode, to compare modes 0..7 against
snes9x without needing a commercial game for each one.

    python3 tools/mkmodes.py --out /tmp/modes      # mode0.sfc .. mode7.sfc
    python3 tools/mkmodes.py --mode 3 --out /tmp/x.sfc

Each image does the same thing in every mode - DMA the character data, fill the
tilemaps from a formula, load 256 CGRAM entries, put four sprites on screen with
different palettes, priorities and flips, set a non-zero scroll, and then let an
NMI handler move BG1 and (in mode 7) rotate the matrix once per frame - so a
frame-by-frame comparison against snes9x covers the mode's BG decoder, the
tilemap entry fields, the scroll registers, the sprite path and the per-frame
timing at once.

The character data sits at fixed VRAM words (2bpp at $1000, 4bpp at $2000, 8bpp
at $3000, sprites at $6000) and each mode's BG12NBA/BG34NBA is picked so that
every layer reads the blob matching its depth.
"""
import argparse
import os
import struct

ROM_BYTES = 0x8000

# Per mode: (BGMODE byte, BG12NBA, BG34NBA, TM, sprite sizes are common).
# BG12NBA/BG34NBA are in 4 KiB words, so $1000 -> 1, $2000 -> 2, $3000 -> 3.
MODES = {
    0: dict(bgmode=0x00, nba12=0x11, nba34=0x11, tm=0x1F),   # BG1-4, all 2bpp
    1: dict(bgmode=0x01, nba12=0x22, nba34=0x01, tm=0x17),   # BG1/2 4bpp, BG3 2bpp
    2: dict(bgmode=0x02, nba12=0x22, nba34=0x00, tm=0x13),   # BG1/2 4bpp, offset per tile
    3: dict(bgmode=0x03, nba12=0x32, nba34=0x00, tm=0x13),   # BG1 8bpp, BG2 4bpp
    4: dict(bgmode=0x04, nba12=0x31, nba34=0x00, tm=0x13),   # BG1 8bpp, BG2 2bpp, OPT
    5: dict(bgmode=0x05, nba12=0x21, nba34=0x00, tm=0x13),   # BG1 4bpp, BG2 2bpp, hires
    6: dict(bgmode=0x06, nba12=0x02, nba34=0x00, tm=0x11),   # BG1 4bpp hires, OPT
    7: dict(bgmode=0x07, nba12=0x00, nba34=0x00, tm=0x11),   # matrix
}


class Asm:
    """Just enough 65816 to write the picture: labels, branches and immediates."""

    def __init__(self, base=0x8000):
        self.code = bytearray()
        self.base = base
        self.labels = {}
        self.fixups = []        # (offset, label, size, relative, byte part)

    def pc(self):
        return self.base + len(self.code)

    def db(self, *values):
        self.code.extend(v & 0xFF for v in values)

    def label(self, name):
        self.labels[name] = self.pc()

    def imm16(self, label, part=0):
        """One byte of a label address: 0 = low, 1 = high."""
        self.fixups.append((len(self.code), label, 1, False, part))
        self.db(0)

    def branch(self, opcode, label):
        self.db(opcode)
        self.fixups.append((len(self.code), label, 1, True, 0))
        self.db(0)

    # Instructions used below.
    def sei(self): self.db(0x78)
    def clc(self): self.db(0x18)
    def xce(self): self.db(0xFB)
    def sep(self, value): self.db(0xE2, value)
    def rep(self, value): self.db(0xC2, value)
    def lda_imm(self, value): self.db(0xA9, value)
    def ldx_imm(self, value): self.db(0xA2, value)
    def ldy_imm(self, value): self.db(0xA0, value)
    def cpx_imm16(self, value): self.db(0xE0, value & 0xFF, value >> 8)
    def sta_abs(self, addr): self.db(0x8D, addr & 0xFF, addr >> 8)
    def stz_abs(self, addr): self.db(0x9C, addr & 0xFF, addr >> 8)
    def lda_abs(self, addr): self.db(0xAD, addr & 0xFF, addr >> 8)
    def inc_abs(self, addr): self.db(0xEE, addr & 0xFF, addr >> 8)
    def sta_dp(self, addr): self.db(0x85, addr)
    def txs(self): self.db(0x9A)
    def tax(self): self.db(0xAA)
    def txa(self): self.db(0x8A)
    def inx(self): self.db(0xE8)
    def dex(self): self.db(0xCA)
    def iny(self): self.db(0xC8)
    def lsr(self): self.db(0x4A)
    def asl(self): self.db(0x0A)
    def and_imm8(self, value): self.db(0x29, value)
    def and_imm16(self, value): self.db(0x29, value & 0xFF, value >> 8)
    def ora_dp(self, addr): self.db(0x05, addr)
    def pha(self): self.db(0x48)
    def pla(self): self.db(0x68)
    def phx(self): self.db(0xDA)
    def plx(self): self.db(0xFA)
    def rti(self): self.db(0x40)
    def rts(self): self.db(0x60)
    def jsr(self, label):
        self.db(0x20)
        self.imm16(label, 0)
        self.imm16(label, 1)
    def bra(self, label): self.branch(0x80, label)
    def bne(self, label): self.branch(0xD0, label)

    def blob(self, name, data):
        if len(self.code) & 1:
            self.db(0)
        self.label(name)
        self.code.extend(data)

    def resolve(self):
        for offset, name, size, relative, part in self.fixups:
            target = self.labels[name]
            if relative:
                delta = target - (self.base + offset + 1)
                assert -128 <= delta <= 127, "branch to %s out of range (%d)" % (name, delta)
                self.code[offset] = delta & 0xFF
            else:
                self.code[offset] = (target >> (8 * part)) & 0xFF


def dma(asm, source, dest_reg, length, vram_addr=None, cgram=False):
    """Byte stream from ROM to a B-bus register (VRAM $2118 or CGRAM $2122)."""
    asm.lda_imm(0x00)
    asm.sta_abs(0x4300)                  # mode 0: one byte per write, A -> B
    asm.lda_imm(dest_reg)
    asm.sta_abs(0x4301)
    asm.db(0xA9)                         # LDA #<source
    asm.imm16(source, 0)
    asm.sta_abs(0x4302)
    asm.db(0xA9)                         # LDA #>source
    asm.imm16(source, 1)
    asm.sta_abs(0x4303)
    asm.lda_imm(0x00)
    asm.sta_abs(0x4304)                  # source bank: code lives in bank $00
    asm.lda_imm(length & 0xFF)
    asm.sta_abs(0x4305)
    asm.lda_imm((length >> 8) & 0xFF)
    asm.sta_abs(0x4306)
    if vram_addr is not None:
        asm.lda_imm(vram_addr & 0xFF)
        asm.sta_abs(0x2116)
        asm.lda_imm((vram_addr >> 8) & 0xFF)
        asm.sta_abs(0x2117)
    asm.lda_imm(0x01)
    asm.sta_abs(0x420B)


def tiles_2bpp():
    """Sixteen 8x8 2bpp characters: solid bands, a chequer, a diagonal and a xor."""
    data = bytearray()
    for tile in range(16):
        for row in range(8):
            low = high = 0
            for column in range(8):
                kind = (tile // 4) & 3
                if kind == 0:
                    colour = (tile + row // 2) & 3
                elif kind == 1:
                    colour = 1 if (row + column) & 1 else 2
                elif kind == 2:
                    colour = 3 if row == column else 0
                else:
                    colour = (row ^ column) & 3
                low |= (colour & 1) << (7 - column)
                high |= ((colour >> 1) & 1) << (7 - column)
            data.append(low)
            data.append(high)
    return bytes(data)


def tiles_4bpp():
    """Sixteen 8x8 4bpp characters: colour bands, a chequer and a xor.

    4bpp characters are two 2bpp halves: rows 0-7 with planes 0/1, then rows 0-7
    with planes 2/3, each row one word (low byte = even plane)."""
    data = bytearray()
    for tile in range(16):
        for half in range(2):
            for row in range(8):
                low = high = 0
                for column in range(8):
                    if tile < 8:
                        colour = (tile + row // 2) & 0x0F
                    else:
                        colour = ((row ^ column) + tile) & 0x0F
                    low |= ((colour >> (half * 2)) & 1) << (7 - column)
                    high |= ((colour >> (half * 2 + 1)) & 1) << (7 - column)
                data.append(low)
                data.append(high)
    return bytes(data)


def tiles_8bpp():
    """Sixteen 8x8 8bpp characters: a 256-colour gradient with a chequer."""
    data = bytearray()
    for tile in range(16):
        for half in range(4):
            for row in range(8):
                low = high = 0
                for column in range(8):
                    colour = (row * 32 + column * 4 + tile * 16) & 0xFF
                    if (row ^ column) & 4:
                        colour ^= 0x55
                    low |= ((colour >> (half * 2)) & 1) << (7 - column)
                    high |= ((colour >> (half * 2 + 1)) & 1) << (7 - column)
                data.append(low)
                data.append(high)
    return bytes(data)


def cgram_data():
    """One distinctive colour per entry, so a wrong CGRAM index can be read off
    the screen: red counts up, green counts down, blue is the low bits xored."""
    out = bytearray()
    for entry in range(256):
        red = entry & 0x1F
        green = 31 - ((entry >> 3) & 0x1F)
        blue = (entry ^ 0x15) & 0x1F
        out += struct.pack("<H", red | (green << 5) | (blue << 10))
    return bytes(out)


def oam_data():
    """Four sprites: palettes, priorities, flips, one 16x16 through the high table."""
    oam = bytearray(0x220)
    sprites = [
        (0x0A, 0x14, 0x00, 0x00),      # 8x8, palette 0, priority 0
        (0x3C, 0x1E, 0x01, 0x2C),      # 8x8, palette 6, priority 2, flip X
        (0x78, 0x3C, 0x02, 0x48),      # 8x8, palette 4, priority 2? see attr below
        (0xC8, 0x95, 0x04, 0x12),      # 16x16 (high table bit), palette 1
    ]
    for index, (x, y, tile, attr) in enumerate(sprites):
        oam[index * 4 + 0] = x
        oam[index * 4 + 1] = y
        oam[index * 4 + 2] = tile
        oam[index * 4 + 3] = attr
    # High table: two bits per sprite, bit 0 = x bit 8, bit 1 = large size.
    oam[0x200] = 0x08          # sprite 3 -> large (16x16)
    return bytes(oam)


def build(mode, only=None, static=False, noscroll=False):
    spec = dict(MODES[mode])
    if only:
        # Render one layer at a time: the quickest way to tell which decoder
        # of a mode disagrees when the whole frame does.
        spec["tm"] = 0x10 if only == 5 else (1 << (only - 1))
    asm = Asm()
    asm.label("reset")
    asm.sei()
    asm.clc()
    asm.xce()
    asm.sep(0x30)
    asm.ldx_imm(0xFF)
    asm.txs()
    asm.lda_imm(0x8F)
    asm.sta_abs(0x2100)                 # forced blank, brightness 15
    asm.lda_imm(0x80)
    asm.sta_abs(0x2115)                 # VMAIN: increment after the high byte

    dma(asm, "tiles2", 0x18, len(tiles_2bpp()), vram_addr=0x1000)
    dma(asm, "tiles4", 0x18, len(tiles_4bpp()), vram_addr=0x2000)
    dma(asm, "tiles8", 0x18, len(tiles_8bpp()), vram_addr=0x3000)
    dma(asm, "sprites", 0x18, len(tiles_4bpp()), vram_addr=0x6000)

    # Tilemaps: one formula fills $0000-$0FFF words, which is BG4/BG1/BG2/BG3's
    # map area in turn and the first quarter of mode 7's 128x128 map.
    asm.lda_imm(0x00)
    asm.sta_abs(0x2116)
    asm.sta_abs(0x2117)
    asm.rep(0x30)
    asm.ldx_imm(0x00)
    asm.label("fill")
    asm.txa()
    asm.and_imm16(0x0C00)
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR
    asm.db(0x4A)                        # LSR: map index 0-3 in bits 2-3
    asm.sta_dp(0x01)
    asm.txa()
    asm.and_imm16(0x0003)
    asm.ora_dp(0x01)
    asm.sta_abs(0x2118)
    asm.inx()
    asm.cpx_imm16(0x1000)
    asm.bne("fill")
    asm.sep(0x30)

    # Mode 7's character data: 128x128 bytes, one byte per pixel, so the low
    # half of the same area doubles as the first 64 rows of tiles.
    if mode == 7:
        asm.lda_imm(0x00)
        asm.sta_abs(0x2116)
        asm.sta_abs(0x2117)
        asm.rep(0x30)
        asm.ldx_imm(0x00)
        asm.label("m7fill")
        asm.txa()
        asm.and_imm16(0x3F3F)
        asm.sta_abs(0x2118)
        asm.inx()
        asm.cpx_imm16(0x2000)
        asm.bne("m7fill")
        asm.sep(0x30)

    asm.lda_imm(0x00)
    asm.sta_abs(0x2121)                 # CGADD = 0
    dma(asm, "cgram", 0x22, len(cgram_data()), cgram=True)

    asm.lda_imm(spec["bgmode"])
    asm.sta_abs(0x2105)
    asm.lda_imm(spec["nba12"])
    asm.sta_abs(0x210B)
    asm.lda_imm(spec["nba34"])
    asm.sta_abs(0x210C)
    for index, sc in enumerate((0x04, 0x08, 0x0C, 0x00)):
        asm.lda_imm(sc)
        asm.sta_abs(0x2107 + index)

    # Non-zero scroll on every layer: the low three bits come from the shared
    # latch, so a value like $0105 is what exercises that path.
    for index in range(4 if not noscroll else 0):
        asm.lda_imm((0x05 + index * 0x21) & 0xFF)
        asm.sta_abs(0x210D + index * 2)
        asm.lda_imm(0x01)
        asm.sta_abs(0x210D + index * 2)
        asm.lda_imm((0xF3 - index * 0x11) & 0xFF)
        asm.sta_abs(0x210E + index * 2)
        asm.lda_imm(0x00)
        asm.sta_abs(0x210E + index * 2)

    if mode == 7:
        # Matrix: scale 1:1 rotated a little, centred on the map.
        for reg, value in ((0x211B, 0xF8), (0x211B, 0x00),      # M7A = $00F8
                           (0x211C, 0x1A), (0x211C, 0x00),      # M7B = $001A
                           (0x211D, 0xE6), (0x211D, 0xFF),      # M7C = $FFE6
                           (0x211E, 0xF8), (0x211E, 0x00)):     # M7D = $00F8
            asm.lda_imm(value)
            asm.sta_abs(reg)
        for reg, value in ((0x211F, 0x00), (0x211F, 0x00),      # M7X
                           (0x2120, 0x00), (0x2120, 0x00)):     # M7Y
            asm.lda_imm(value)
            asm.sta_abs(reg)
        asm.lda_imm(0x00)
        asm.sta_abs(0x2133)                 # M7SEL: no repeat, no flip

    asm.lda_imm(0x03)
    asm.sta_abs(0x2101)                 # OBSEL: sprite base $6000, 8x8/16x16
    asm.lda_imm(0x00)
    asm.sta_abs(0x2102)
    asm.sta_abs(0x2103)
    dma(asm, "oam", 0x04, 0x220)

    asm.lda_imm(0x00)
    asm.sta_abs(0x2130)                 # CGWSEL: normal
    asm.sta_abs(0x2131)                 # CGADSUB: no math
    asm.lda_imm(spec["tm"])
    asm.sta_abs(0x212C)
    asm.lda_imm(0x00)
    asm.sta_abs(0x212D)
    asm.lda_imm(0x80)
    asm.sta_abs(0x4200)                 # NMITIMEN: NMI on
    asm.lda_imm(0x0F)
    asm.sta_abs(0x2100)
    asm.label("spin")
    asm.bra("spin")

    asm.label("nmi")
    asm.phx()
    asm.pha()
    asm.inc_abs(0x0010)                 # frame counter in the direct page
    if static:
        asm.pla()
        asm.plx()
        asm.rti()
    asm.lda_abs(0x0010)
    asm.sta_abs(0x210D)                 # BG1HOFS low
    asm.lda_imm(0x01)
    asm.sta_abs(0x210D)                 # BG1HOFS high
    asm.lda_abs(0x0010)
    asm.sta_abs(0x210F)                 # BG2HOFS low
    asm.lda_imm(0x00)
    asm.sta_abs(0x210F)
    if mode == 7:
        asm.lda_abs(0x0010)
        asm.sta_abs(0x211B)             # M7A low: rotate as the counter runs
        asm.lda_imm(0x00)
        asm.sta_abs(0x211B)
    asm.pla()
    asm.plx()
    asm.rti()

    asm.blob("tiles2", tiles_2bpp())
    asm.blob("tiles4", tiles_4bpp())
    asm.blob("tiles8", tiles_8bpp())
    asm.blob("sprites", tiles_4bpp())
    asm.blob("cgram", cgram_data())
    asm.blob("oam", oam_data())

    asm.resolve()
    code = bytes(asm.code)
    if len(code) > 0x7F00:
        raise SystemExit("code too large: 0x%X bytes" % len(code))

    rom = bytearray(0xEA for _ in range(ROM_BYTES))
    rom[0x0000:len(code)] = code

    title = ("MODES TEST MODE %d" % mode).encode().ljust(21, b" ")
    rom[0x7FC0:0x7FC0 + 21] = title
    rom[0x7FD5] = 0x20        # LoROM, slow
    rom[0x7FD6] = 0x08        # 256 KiB
    rom[0x7FD7] = 0x00        # no SRAM
    rom[0x7FD8] = 0x33
    rom[0x7FD9] = 0x00

    vectors = {
        0x7FE4: 0x8000, 0x7FE6: 0x8000, 0x7FEA: asm.labels["nmi"],
        0x7FEE: 0x8000, 0x7FF4: 0x8000, 0x7FFA: 0x8000,
        0x7FFC: asm.labels["reset"], 0x7FFE: 0x8000,
    }
    for offset, address in vectors.items():
        rom[offset:offset + 2] = struct.pack("<H", address)

    checksum = sum(rom) & 0xFFFF
    rom[0x7FDB:0x7FDD] = struct.pack("<H", checksum ^ 0xFFFF)
    rom[0x7FDC:0x7FDE] = struct.pack("<H", checksum)
    return bytes(rom)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="/tmp/modes")
    ap.add_argument("--mode", type=int, default=None)
    ap.add_argument("--only", type=int, default=None,
                    help="1-4 = BG1-BG4 alone, 5 = sprites alone")
    ap.add_argument("--static", action="store_true",
                    help="no per-frame animation: the picture never changes")
    ap.add_argument("--noscroll", action="store_true",
                    help="leave every BG scroll at zero")
    args = ap.parse_args()
    if args.mode is not None:
        paths = [(args.mode, args.out)]
    else:
        os.makedirs(args.out, exist_ok=True)
        suffix = ("_static" if args.static else "") + ("" if not args.only else "_only%d" % args.only)
        paths = [(mode, os.path.join(args.out, "mode%d%s.sfc" % (mode, suffix)))
                 for mode in sorted(MODES)]
    for mode, path in paths:
        with open(path, "wb") as handle:
            handle.write(build(mode, args.only, args.static, args.noscroll))
        print("wrote %s" % path)


if __name__ == "__main__":
    main()
