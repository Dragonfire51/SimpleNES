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

    code = bytes([
        0x18,                    # 8000 CLC
        0xFB,                    # 8001 XCE      -> native mode
        0xE2, 0x30,              # 8002 SEP #$30 -> 8-bit A, X, Y
        0xA9, 0x8F,              # 8004 LDA #$8F
        0x8D, 0x00, 0x21,        # 8006 STA $2100 INIDISP
        0xA9, 0x09,              # 8009 LDA #$09
        0x8D, 0x05, 0x21,        # 800B STA $2105 BGMODE
        0xA9, 0x80,              # 800E LDA #$80
        0x8D, 0x00, 0x42,        # 8010 STA $4200 NMITIMEN
        0xEE, 0x00, 0x00,        # 8013 INC $0000 loop counter
        0x80, 0xFB,              # 8016 BRA $8013
    ])
    rom[0x0000:len(code)] = code

    nmi = bytes([
        0xEE, 0x01, 0x00,        # 8100 INC $0001 NMI counter
        0x40,                    # 8103 RTI
    ])
    rom[0x0100:0x0100 + len(nmi)] = nmi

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
