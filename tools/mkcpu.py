#!/usr/bin/env python3
"""Build one small LoROM per instruction so its cycle cost can be measured.

Every image runs the same frame: `LDX #$0400` / <body> / `DEX` / `BNE` / `STP`,
so 1,024 iterations. Comparing the cycles an image consumes against the empty
bodied one gives the cost of <body> per iteration, which is how 0.6.56 checked
the S-CPU's table against the 65816 datasheet.

Run it with tools/record's sibling harness or any headless runner that can count
retired instructions and their cycles (`Bus::SetOpTrace` writes one line per
instruction: bank:pc opcode cycles).

    tools/mkcpu.py <outdir>

The cart is LoROM with the fast bit set in the header, but bank $00 stays slow
until MEMSEL ($420D) is written, and these images never write it, so every
fetched byte costs 8 master clocks instead of 6: expect the datasheet cost plus
one third of a CPU cycle per byte of opcode and operand.
"""
import struct, sys, os

# (name, body bytes, extra patch) - every test loops the body 1024 times.
TESTS = [
    ("nop",        bytes([0xEA]),                     None),
    ("lda_imm",    bytes([0xA9, 0x12]),               None),
    ("lda_dp",     bytes([0xA5, 0x10]),               None),
    ("lda_dpx",    bytes([0xB5, 0x10]),               None),
    ("lda_abs",    bytes([0xAD, 0x00, 0x04]),         None),
    ("lda_absx",   bytes([0xBD, 0x00, 0x04]),         None),
    ("lda_absy",   bytes([0xB9, 0x00, 0x04]),         None),
    ("lda_dpiy",   bytes([0xB1, 0x00]),               None),
    ("lda_dpix",   bytes([0xA1, 0x00]),               None),
    ("lda_long",   bytes([0xAF, 0x00, 0x04, 0x7E]),   None),
    ("lda_longx",  bytes([0xBF, 0x00, 0x04, 0x7E]),   None),
    ("lda_rom",    bytes([0xAD, 0x00, 0x90]),         None),
    ("lda_romx",   bytes([0xBD, 0x00, 0x90]),         None),
    ("lda_rom_a",  bytes([0xAF, 0x00, 0x90, 0x00]),   None),
    ("sta_dp",     bytes([0x85, 0x12]),               None),
    ("sta_abs",    bytes([0x8D, 0x00, 0x05]),         None),
    ("sta_absx",   bytes([0x9D, 0x00, 0x05]),         None),
    ("sta_long",   bytes([0x8F, 0x00, 0x05, 0x7E]),   None),
    ("stz_dp",     bytes([0x64, 0x12]),               None),
    ("inc_dp",     bytes([0xE6, 0x10]),               None),
    ("inc_abs",    bytes([0xEE, 0x00, 0x05]),         None),
    ("inc_absx",   bytes([0xFE, 0x00, 0x05]),         None),
    ("dec_dp",     bytes([0xC6, 0x10]),               None),
    ("asl_a",      bytes([0x0A]),                     None),
    ("lsr_a",      bytes([0x4A]),                     None),
    ("rol_dp",     bytes([0x26, 0x10]),               None),
    ("adc_dp",     bytes([0x65, 0x10]),               None),
    ("sbc_abs",    bytes([0xED, 0x00, 0x05]),         None),
    ("cmp_dp",     bytes([0xC5, 0x10]),               None),
    ("bit_abs",    bytes([0x2C, 0x00, 0x05]),         None),
    ("ora_dp",     bytes([0x05, 0x10]),               None),
    ("and_dp",     bytes([0x25, 0x10]),               None),
    ("eor_abs",    bytes([0x4D, 0x00, 0x05]),         None),
    ("txa",        bytes([0x8A]),                     None),
    ("pha_pla",    bytes([0x48, 0x68]),               None),
    ("bra",        bytes([0x80, 0x00]),               None),
    ("beq",        bytes([0xF0, 0x00]),               None),
    ("tsb_abs",    bytes([0x0C, 0x00, 0x05]),         None),
    ("trb_abs",    bytes([0x1C, 0x00, 0x05]),         None),
    ("iny",        bytes([0xC8]),                     None),
    ("xba",        bytes([0xEB]),                     None),
    ("jsr_rts",    bytes([0x20, 0x00, 0x81]),         "stub"),
    ("baseline",   bytes([]),                         None),
    ("empty",      bytes([0xEA, 0xEA, 0xEA, 0xEA]),   None),
]

def build(body, extra):
    rom = bytearray(0xEA for _ in range(0x8000))
    code = bytearray()
    code += bytes([0x18, 0xFB])                     # CLC; XCE
    code += bytes([0xE2, 0x30])                     # SEP #$30
    code += bytes([0xA9, 0x80, 0x8D, 0x00, 0x21])   # LDA #$80; STA $2100
    code += bytes([0xA2, 0xFF, 0x9A])               # LDX #$FF; TXS
    code += bytes([0xA9, 0x00, 0x85, 0x00])         # LDA #$00; STA $00
    code += bytes([0xA9, 0x04, 0x85, 0x01])         # LDA #$04; STA $01
    code += bytes([0xA9, 0x5A, 0x85, 0x10])         # LDA #$5A; STA $10
    code += bytes([0xA0, 0x00])                     # LDY #$00
    code += bytes([0xC2, 0x10])                     # REP #$10 (16-bit X/Y)
    code += bytes([0xA2, 0x00, 0x04])               # LDX #$0400
    loop_at = 0x8000 + len(code)
    code += body
    code += bytes([0xCA])                           # DEX
    here = 0x8000 + len(code)
    target = loop_at
    disp = (target - (here + 2)) & 0xFF
    code += bytes([0xD0, disp])                     # BNE loop
    code += bytes([0xDB])                           # STP
    if extra == "stub":
        code += bytes([0x60])                       # RTS
    rom[0:len(code)] = code
    # LoROM header + vectors
    rom[0x7FC0:0x7FC0 + 21] = b"BENCHMARK TEST ROM   "
    rom[0x7FD5] = 0x30                              # LoROM, fast
    rom[0x7FD6] = 0x00
    rom[0x7FD7] = 0x05                              # 32 KiB
    rom[0x7FD9] = 0x00
    rom[0x7FDA] = 0x33
    rom[0x7FDB] = 0x00
    rom[0x7FDC] = 0x00
    for off in (0x7FE4, 0x7FE6, 0x7FE8, 0x7FEA, 0x7FEE, 0x7FF4, 0x7FF6, 0x7FF8, 0x7FFA, 0x7FFC, 0x7FFE):
        struct.pack_into("<H", rom, off, 0x8000)
    return bytes(rom)

for name, body, extra in TESTS:
    open("/tmp/bench/%s.sfc" % name, "wb").write(build(body, extra))
print("wrote", len(TESTS), "roms")
