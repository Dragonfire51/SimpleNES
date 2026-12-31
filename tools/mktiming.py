#!/usr/bin/env python3
"""Build LoROMs whose loop counts iterations into WRAM, so two cores can be
compared on the same frame: the bigger counter ran faster.

    tools/mktiming.py <outdir>

Each image runs `<body>` / `INC $10` / `BRA`, with the index and accumulator
widths set by the test, so the counter is the only thing the images share and a
difference in the ratio points at the body. Run both sides for the same frames
and read the counter out of WRAM:

    RAM_DUMP_FRAME=4 FRAMES_TO=5 tools/record  rom.sfc out 5
    REG_FRAME=4      FRAMES_TO=5 tools/refrec  core rom.sfc out 5

`INC $10` is a direct-page write and this core charges it two master clocks more
than the datasheet (see ROADMAP), so compare a body against `nop` inside the
same core rather than across cores: the ratio of ratios is the body's cost.
tools/mkcpu.py measures the same thing against the datasheet with the op trace.
"""
import os
import struct
import sys

# name: (index 16-bit?, accumulator 16-bit?, body)
TESTS = {
    "nop":    (True,  True,  bytes([0xEA])),
    # The pair calibrates the loop itself: two iterations of `nop` cost exactly
    # two cycles more than one, so the two counts solve for the per-iteration
    # cost and the frame budget without trusting either core's cycle table.
    "nop2":   (True,  True,  bytes([0xEA, 0xEA])),
    "phx8":   (False, True,  bytes([0xDA, 0xFA])),                # PHX; PLX
    "phx16":  (True,  True,  bytes([0xDA, 0xFA])),                # PHX; PLX
    "pha8":   (True,  False, bytes([0x48, 0x68])),                # PHA; PLA
    "pha16":  (True,  True,  bytes([0x48, 0x68])),                # PHA; PLA
    "php":    (True,  True,  bytes([0x08, 0x28])),                # PHP; PLP
    "wram":   (True,  True,  bytes([0x8F, 0x00, 0x10, 0x7E])),    # STA $7E1000
    "ppu":    (True,  True,  bytes([0x8D, 0x18, 0x21])),          # STA $2118
    "rom":    (True,  True,  bytes([0xAD, 0x00, 0x90])),          # LDA $9000
}


kLoopAddress = 0x8100


def build(index16, acc16, body):
    rom = bytearray(0xEA for _ in range(0x8000))
    code = bytearray()
    code += bytes([0x18, 0xFB])                          # CLC; XCE
    code += bytes([0xE2, 0x30])                          # SEP #$30
    code += bytes([0xA9, 0x80, 0x8D, 0x00, 0x21])        # LDA #$80; STA $2100
    code += bytes([0xA2, 0xFF, 0x9A])                    # LDX #$FF; TXS
    code += bytes([0xA9, 0x00, 0x85, 0x10, 0x85, 0x11])  # zero the counter
    if index16:
        code += bytes([0xC2, 0x10])                      # REP #$10
    if acc16:
        code += bytes([0xC2, 0x20])                      # REP #$20
    # The loop starts on a page boundary so that no body change can make the
    # BRA back cross one: a page cross costs the branch an extra cycle, and that
    # cycle lands in the measurement as if the loop itself were slower.
    while len(code) < kLoopAddress - 0x8000:
        code += b"\xEA"
    loop_at = 0x8000 + len(code)
    assert loop_at == kLoopAddress
    code += body
    # The counter is a byte plus a carry byte: INC $10 / BNE past the high
    # increment / INC $11. An 8-bit counter wraps every 256 iterations, which is
    # less than one frame, so it cannot be read back after a long run. With M=0
    # INC $10 is a 16-bit read-modify-write and carries into $11 by itself, and
    # the BNE is taken; with M=1 the wrap clears Z and falls through to INC $11.
    code += bytes([0xE6, 0x10])                          # INC $10
    code += bytes([0xD0, 0x02])                          # BNE +2
    code += bytes([0xE6, 0x11])                          # INC $11
    here = 0x8000 + len(code)
    assert (here & 0xFF00) == (loop_at & 0xFF00), "the loop must stay inside one page"
    code += bytes([0x80, (loop_at - (here + 2)) & 0xFF])  # BRA loop
    rom[0:len(code)] = code
    rom[0x7FC0:0x7FC0 + 21] = b"TIMING PROBE ROM     "
    rom[0x7FD5] = 0x30                                   # LoROM, fast capable
    rom[0x7FD7] = 0x05                                   # 32 KiB
    rom[0x7FDA] = 0x33
    for off in (0x7FE4, 0x7FE6, 0x7FE8, 0x7FEA, 0x7FEE, 0x7FF4, 0x7FF6, 0x7FF8, 0x7FFA, 0x7FFC, 0x7FFE):
        struct.pack_into("<H", rom, off, 0x8000)
    return bytes(rom)


out = sys.argv[1] if len(sys.argv) > 1 else "/tmp/timing"
os.makedirs(out, exist_ok=True)
for name, (index16, acc16, body) in TESTS.items():
    open(os.path.join(out, name + ".sfc"), "wb").write(build(index16, acc16, body))
print("wrote", len(TESTS), "roms to", out)
