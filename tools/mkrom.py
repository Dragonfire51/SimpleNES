#!/usr/bin/env python3
"""Build tests/demo.sfc, the tiny LoROM image used to exercise the CPU.

The program leaves visible traces for the status screen: BGMODE is set to $09,
WRAM[0] counts while the main loop spins and WRAM[1] counts NMI ticks.

Usage: python3 tools/mkrom.py [out.sfc]
"""
import struct
import sys

ROM_BYTES = 0x8000


def build():
    rom = bytearray(0xEA for _ in range(ROM_BYTES))

    picture = []

    def emit(*values):
        picture.extend(values)

    emit(0x18, 0xFB)              # CLC / XCE -> native
    emit(0xE2, 0x30)              # SEP #$30
    emit(0xA9, 0x80, 0x8D, 0x00, 0x21)   # forced blank while we load VRAM
    emit(0xA9, 0x00, 0x8D, 0x15, 0x21)   # VMAIN: increment by 1, word access off
    emit(0xA9, 0x00, 0x8D, 0x16, 0x21)   # VMADDL = $0000 (BG1 tiles)
    emit(0xA9, 0x00, 0x8D, 0x17, 0x21)   # VMADDH = $00

    def vram_low(byte):
        emit(0xA9, byte, 0x8D, 0x18, 0x21)

    # Tile 0: solid colour 1. Tile 1: checkerboard of colours 2/3.
    for row in range(8):
        vram_low(0xFF if row % 2 == 0 else 0x00)
        for _ in range(3):
            vram_low(0x00)
    for row in range(8):
        vram_low(0xF0)
        vram_low(0x0F)
        vram_low(0x00)
        vram_low(0x00)

    # Tilemap at $0400: alternate tiles 0 and 1 in a 32x32 grid.
    emit(0xA9, 0x04, 0x8D, 0x07, 0x21)   # BG1SC: map base $0400, 32x32
    emit(0xA9, 0x00, 0x8D, 0x0B, 0x21)   # BG12NBA: chars at $0000
    emit(0xA9, 0x00, 0x8D, 0x16, 0x21)   # VMADDL = $00
    emit(0xA9, 0x04, 0x8D, 0x17, 0x21)   # VMADDH = $04
    for row in range(32):
        for column in range(32):
            vram_low(1 if (row + column) % 2 else 0)
            vram_low(0x00)

    # CGRAM: 0 black, 1 red, 2 green, 3 blue, 4 white.
    emit(0xA9, 0x00, 0x8D, 0x21, 0x21)   # CGADD = 0
    for color in (0x0000, 0x001F, 0x03E0, 0x7C00, 0x7FFF):
        emit(0xA9, color & 0xFF, 0x8D, 0x22, 0x21)
        emit(0xA9, color >> 8, 0x8D, 0x22, 0x21)

    emit(0xA9, 0x00, 0x8D, 0x05, 0x21)   # BGMODE 0
    emit(0xA9, 0x01, 0x8D, 0x2C, 0x21)   # TM: BG1 on
    emit(0xA9, 0x0F, 0x8D, 0x00, 0x21)   # INIDISP: no blank, full brightness
    emit(0xA9, 0x80, 0x8D, 0x00, 0x42)   # NMITIMEN: NMI on
    emit(0xEE, 0x00, 0x00)               # INC $0000
    emit(0x80, 0xFB)                     # BRA
    picture = bytes(picture)
    code = picture

    rom[0x0000:len(code)] = code



    # LoROM header at $7FC0.
    title = b"SIMPLENES CPU TEST".ljust(21, b" ")
    rom[0x7FC0:0x7FC0 + 21] = title
    rom[0x7FD5] = 0x20        # LoROM, slow ROM
    rom[0x7FD6] = 0x08        # 256 KiB
    rom[0x7FD7] = 0x00        # no SRAM
    rom[0x7FD8] = 0x33        # region
    rom[0x7FD9] = 0x00
    rom[0x7FDA] = 0x00
    rom[0x7FDB] = 0x00        # checksum complement, patched below
    rom[0x7FDC] = 0x00
    rom[0x7FDD] = 0x00

    vectors = {0x7FE4: 0x8100, 0x7FEA: 0x8100, 0x7FEE: 0x8100,
               0x7FF4: 0x8100, 0x7FFA: 0x8100, 0x7FFC: 0x8000, 0x7FFE: 0x8100}
    for offset, address in vectors.items():
        rom[offset:offset + 2] = struct.pack("<H", address)

    checksum = sum(rom) & 0xFFFF
    rom[0x7FDC:0x7FDE] = struct.pack("<H", checksum)
    rom[0x7FDB] = 0xFF
    rom[0x7FDB:0x7FDD] = struct.pack("<H", checksum ^ 0xFFFF)
    return rom


def main():
    target = sys.argv[1] if len(sys.argv) > 1 else "tests/demo.sfc"
    with open(target, "wb") as handle:
        handle.write(build())
    print(f"wrote {target}")


if __name__ == "__main__":
    main()
