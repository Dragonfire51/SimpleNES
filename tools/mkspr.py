#!/usr/bin/env python3
"""Build small ROMs that exercise one part of the sprite path at a time.

Variants:

  sprites  a grid of sprites with known position, size, flip and priority over
           a black background. Any difference against the reference emulator
           is a difference in the sprite renderer: no animation, no HDMA and
           no per-scanline register writes to confuse the picture.
  bgprio   sprites of every OBJ priority over a BG1 strip of priority 0 and
           another of priority 1, so the reference tells us the real order of
           the mode 1 priority chain instead of us guessing it.
  mathsub  BG1 on both screens, colour math taking its operand from the
           subscreen ($2130 bit 1) and adding a fixed red, halved, to OBJ and
           backdrop. The left half of the map is opaque so the sum has a
           subscreen pixel there; the right half is empty, which is the case
           where the fixed colour stands in for it. $212D, $2130, $2131 and
           $2132 come from MKS_TS, MKS_CGWSEL, MKS_CGADSUB and MKS_COLDATA so
           one binary covers every operand and halving combination.

Tile graphics are a colour ramp indexed by tile number and pixel position, so
a flip, an off-by-one tile or a wrong base changes the picture visibly.
"""

import os
import struct
import sys

ROM_BYTES = 0x8000

# attr bits: 0 tile bit 8, 1-3 palette, 4-5 priority, 6 flip X, 7 flip Y
SPRITES = [
    (32, 32, 0x00, 0x00, False),   # plain 8x8
    (48, 32, 0x00, 0x40, False),   # flip X
    (64, 32, 0x00, 0x80, False),   # flip Y
    (80, 32, 0x00, 0xC0, False),   # both flips
    (32, 64, 0x00, 0x00, True),    # plain 16x16
    (64, 64, 0x00, 0x40, True),    # 16x16 flip X
    (96, 64, 0x00, 0x80, True),    # 16x16 flip Y
    (128, 64, 0x00, 0xC0, True),   # 16x16 both
    (32, 96, 0x05, 0x02, False),   # palette 1
    (48, 96, 0x20, 0x00, False),   # tile 32 (tile addressing)
    (224, 96, 0x00, 0x00, False),  # clipped at the right edge
    (32, 216, 0x00, 0x00, False),  # clipped at the bottom edge
    (80, 96, 0x00, 0x20, False),   # priority 2, left of the pair
    (84, 96, 0x00, 0x00, False),   # priority 0, overlaps the one above
]

# Screen edges and the sizes the plain grid does not reach: y = 0, x = 0,
# x = 255, the last visible row and one row past it. Anything that disagrees
# with the reference here is an edge case in the clipping, not in the art.
EDGE_SPRITES = [
    (0, 0, 0x00, 0x00, False),     # top-left corner
    (0, 120, 0x00, 0x00, True),    # 16x16 flush with the left edge
    (248, 40, 0x00, 0x00, False),  # last fully visible column
    (240, 150, 0x00, 0x00, True),  # 16x16 flush with the right edge
    (255, 80, 0x00, 0x00, False),  # one column visible
    (32, 0, 0x00, 0x00, True),     # 16x16 flush with the top
    (48, 0, 0x00, 0x00, False),    # 8x8 flush with the top
    (32, 216, 0x00, 0x00, False),  # last visible row
    (48, 217, 0x00, 0x00, False),  # crosses the bottom
    (64, 255, 0x00, 0x00, False),  # below the picture
    (160, 100, 0x00, 0x00, True),  # 16x16 in the open, for reference
]

# 32x32 sprites ($2101 size code 1) at the corners and crossing the edges.
LARGE_SPRITES = [
    (0, 0, 0x00, 0x00, True),
    (224, 0, 0x00, 0x00, True),
    (0, 192, 0x00, 0x00, True),
    (224, 192, 0x00, 0x00, True),
    (112, 96, 0x00, 0x00, True),
    (100, 60, 0x00, 0x40, True),   # flipped in x, overlaps the one below
    (100, 60, 0x00, 0x00, False),  # same spot, 8x8, drawn after
]

# Overlapping equal-priority sprites with OAM priority rotation on, so the
# reference says which sprite wins when the list starts at sprite 8.
ROTATE_SPRITES = [
    (64, 64, 0x00, 0x00, False),   # sprite 0
    (96, 64, 0x00, 0x00, False),   # sprite 1
    (100, 100, 0x00, 0x00, False),  # sprite 2, sits under sprite 3
    (104, 100, 0x00, 0x00, False),  # sprite 3
    (72, 140, 0x00, 0x00, False),  # sprite 4
    (76, 140, 0x00, 0x00, False),  # sprite 5
    (128, 64, 0x00, 0x00, False),  # sprite 6
    (132, 64, 0x00, 0x00, False),  # sprite 7
    (40, 160, 0x00, 0x00, False),  # sprite 8, first after the rotation
    (44, 160, 0x00, 0x00, False),  # sprite 9
    (48, 160, 0x00, 0x00, False),  # sprite 10
]

# Four OBJ priorities over the two BG1 strips (left priority 0, right 1).
BG_PRIORITY_SPRITES = [(40, 40 + 32 * p, 0x03, p << 4, False) for p in range(4)] + \
                      [(160, 40 + 32 * p, 0x03, p << 4, False) for p in range(4)]

# One sprite per palette, priority 2, straddling the opaque and empty halves
# of the BG1 map: the PPU only runs colour math on the palettes 4-7 ones, so
# the reference says where the split is.
MATH_SPRITES = [(16 + 24 * p, 48, 0x03, (p << 1) | 0x20, False) for p in range(8)] + \
               [(120, 96, 0x03, 0x20, False), (200, 96, 0x03, (6 << 1) | 0x20, False)]

# One sprite every 24 columns over a flat BG1 strip. The window registers come
# from the environment (MKS_WOBJSEL, MKS_W12SEL, MKS_WH0..3, MKS_WOBJLOG,
# MKS_TMW, ...) so a single binary covers every combination of window 1/2,
# inversion and combine logic that the reference can settle.
WINDOW_SPRITES = [(x, 64, 0x03, 0x20, False) for x in range(0, 256, 24)] + \
                 [(x, 128, 0x03, 0x20, False) for x in range(0, 256, 24)]

BG_TILE = 2
BG1_MAP_WORD = 0x0400
BG_BLUE = 0x7C00


def colour(index):
    index &= 0x0F
    r = (index * 4) & 0x1F
    g = (index * 8) & 0x1F
    b = (index * 16) & 0x1F
    return (b << 10) | (g << 5) | r


def tile_word(tile, row):
    low = high = 0
    for col in range(8):
        value = 1 + (tile * 7 + row * 3 + col * 5) % 15
        low = (low << 1) | (value & 1)
        high = (high << 1) | ((value >> 1) & 1)
    return low | (high << 8)


def lda(code, value):
    code.extend([0xA9, value & 0xFF])


def sta(code, address):
    code.extend([0x8D, address & 0xFF, (address >> 8) & 0xFF])


def write_word(code, word):
    lda(code, word & 0xFF); sta(code, 0x2118)
    lda(code, word >> 8); sta(code, 0x2119)


def build(variant='sprites'):
    rom = bytearray(ROM_BYTES)
    code = bytearray()
    bgprio = variant in ('bgprio', 'bg3prio', 'mathsub', 'mathsub0', 'sprwin')
    mathsub = variant in ('mathsub', 'mathsub0')
    bg3 = variant == 'bg3prio'
    sprites = BG_PRIORITY_SPRITES if bgprio else SPRITES
    if variant == 'edges':
        sprites = EDGE_SPRITES
    elif variant == 'sizes':
        sprites = LARGE_SPRITES
    elif variant == 'rotate':
        sprites = ROTATE_SPRITES
    elif mathsub:
        sprites = MATH_SPRITES
    elif variant == 'sprwin':
        sprites = WINDOW_SPRITES

    code.append(0x78)                        # SEI
    lda(code, 0x8F); sta(code, 0x2100)       # forced blank during setup
    lda(code, 0x20 if variant == 'sizes' else 0x00)
    sta(code, 0x2101)                        # OBJSEL: base 0, 8x8 / 16x16 or 32x32
    lda(code, 0x09 if bg3 else (0x01 if bgprio else 0x00)); sta(code, 0x2105)
    if bgprio:
        if bg3:
            lda(code, 0x08); sta(code, 0x2109)   # BG3 tilemap at $0800
            lda(code, 0x00); sta(code, 0x210C)   # BG3 tiles at 0
            lda(code, 0x14); sta(code, 0x212C)   # TM: BG3 + OBJ
        else:
            lda(code, 0x04); sta(code, 0x2107)   # BG1 tilemap at $0400
            lda(code, 0x00); sta(code, 0x210B)   # BG1 tiles at 0
            lda(code, 0x11); sta(code, 0x212C)   # TM: BG1 + OBJ
            if variant == 'sprwin':
                for name, address, default in (
                        ('MKS_W12SEL', 0x2123, '00'), ('MKS_W34SEL', 0x2124, '00'),
                        ('MKS_WOBJSEL', 0x2125, '02'), ('MKS_WH0', 0x2126, '64'),
                        ('MKS_WH1', 0x2127, 'BF'), ('MKS_WH2', 0x2128, '20'),
                        ('MKS_WH3', 0x2129, '5F'), ('MKS_WBGLOG', 0x212A, '00'),
                        ('MKS_WOBJLOG', 0x212B, '00'), ('MKS_TMW', 0x212E, '10'),
                        ('MKS_TSW', 0x212F, '00')):
                    lda(code, int(os.environ.get(name, default), 16)); sta(code, address)
            if mathsub and variant != 'mathsub0':
                # Registers come from the environment so one binary can cover
                # the operand/halve combinations without a rebuild.
                lda(code, int(os.environ.get('MKS_TS', '01'), 16)); sta(code, 0x212D)
                lda(code, int(os.environ.get('MKS_CGWSEL', '02'), 16)); sta(code, 0x2130)
                lda(code, int(os.environ.get('MKS_COLDATA', '1F'), 16)); sta(code, 0x2132)
                lda(code, int(os.environ.get('MKS_CGADSUB', '70'), 16)); sta(code, 0x2131)
    else:
        lda(code, 0x10); sta(code, 0x212C)   # TM: OBJ only

    lda(code, 0x00); sta(code, 0x2121)       # CGRAM 0: backdrop
    lda(code, 0x00); sta(code, 0x2122); sta(code, 0x2122)
    lda(code, 0x01); sta(code, 0x2121)       # CGRAM 1-15: BG palette 0
    for i in range(15):
        word = colour(i + 1)
        lda(code, word & 0xFF); sta(code, 0x2122)
        lda(code, word >> 8); sta(code, 0x2122)
    lda(code, 0x40); sta(code, 0x2121)       # CGRAM 64: BG palette 4, flat blue
    for _ in range(16):
        lda(code, BG_BLUE & 0xFF); sta(code, 0x2122)
        lda(code, BG_BLUE >> 8); sta(code, 0x2122)
    lda(code, 0x80); sta(code, 0x2121)       # CGRAM 128: sprite palettes
    for i in range(32):
        word = colour(i)
        lda(code, word & 0xFF); sta(code, 0x2122)
        lda(code, word >> 8); sta(code, 0x2122)

    lda(code, 0x80); sta(code, 0x2115)       # VMAIN: increment after $2119
    lda(code, 0x00); sta(code, 0x2116); sta(code, 0x2117)
    for tile in range(16):
        for row in range(8):
            write_word(code, tile_word(tile, row))
            write_word(code, tile_word(tile, row + 8))
    if bgprio:
        map_word = 0x0800 if bg3 else BG1_MAP_WORD
        lda(code, map_word & 0xFF); sta(code, 0x2116)
        lda(code, map_word >> 8); sta(code, 0x2117)
        for _row in range(32):
            for col in range(32):
                if mathsub:
                    # Left half opaque, right half tile 0 so the subscreen is
                    # empty there and the fixed colour is the operand instead.
                    entry = (BG_TILE | (4 << 10)) if col < 16 else 0x0000
                else:
                    entry = BG_TILE | (4 << 10) | (0x2000 if col >= 16 else 0)
                write_word(code, entry)

    lda(code, 0x00); sta(code, 0x2102); sta(code, 0x2103)
    high = [0] * 32
    for index, (x, y, tile, attr, big) in enumerate(sprites):
        if big:
            high[index >> 2] |= 2 << ((index & 3) * 2)
    for index in range(128):
        if index < len(sprites):
            x, y, tile, attr, big = sprites[index]
            values = (x & 0xFF, y & 0xFF, tile & 0xFF, attr | ((tile >> 8) & 1))
        else:
            values = (0x00, 0xF0, 0x00, 0x00)
        for value in values:
            lda(code, value); sta(code, 0x2104)
    lda(code, 0x00); sta(code, 0x2102)
    lda(code, 0x01); sta(code, 0x2103)       # high table lives at byte $200
    for index in range(128):
        value = high[index >> 2] if (index & 3) == 0 else 0
        lda(code, value); sta(code, 0x2104)

    if variant == 'rotate':
        lda(code, 0x20); sta(code, 0x2102)   # OAM byte address 32: sprite 8
        lda(code, 0x80); sta(code, 0x2103)   # priority rotation from sprite 8
    lda(code, 0x0F); sta(code, 0x2100)       # screen on
    loop = 0x8000 + len(code)
    code.extend([0x4C, loop & 0xFF, (loop >> 8) & 0xFF])

    if len(code) > 0x7FC0:
        raise SystemExit('code too big: %d bytes' % len(code))
    rom[0:len(code)] = code
    rom[0x7FC0:0x7FC0 + 21] = b"SPRITE RENDERER TEST "
    rom[0x7FD5] = 0x30                       # LoROM, fast
    rom[0x7FD6] = 0x00
    rom[0x7FD7] = 0x05                       # 32 KiB
    rom[0x7FD9] = 0x00
    rom[0x7FDA] = 0x33
    for off in (0x7FE4, 0x7FE6, 0x7FE8, 0x7FEA, 0x7FEE, 0x7FF4, 0x7FF6, 0x7FF8,
                0x7FFA, 0x7FFC, 0x7FFE):
        struct.pack_into('<H', rom, off, 0x8000)
    return bytes(rom)


if __name__ == '__main__':
    variant = sys.argv[1] if len(sys.argv) > 1 else 'sprites'
    out = sys.argv[2] if len(sys.argv) > 2 else '/tmp/spr_%s.sfc' % variant
    data = build(variant)
    open(out, 'wb').write(data)
    print('wrote %s (%d bytes, variant %s)' % (out, len(data), variant))
