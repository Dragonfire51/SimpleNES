#!/usr/bin/env python3
"""Diff one frame's whole machine state between our recording and snes9x.

    tools/statecmp.py <tag> [--frame N] [--verbose]

Reads /tmp/<tag>_our and /tmp/<tag>_ref, both produced with the state dumps on
(record: VRAM_DUMP_FRAME=N RAM_DUMP_FRAME=N, refrec: REG_FRAME=N), and reports
what differs in each block of state: VRAM, CGRAM, OAM, the PPU registers, WRAM
and the DMA/HDMA registers. A picture can match while a state block does not, so
this is what says whether a difference is a drawing bug waiting to happen or
just a different picture of the same state.

Two blocks need care:

* snes9x keeps the registers it needs in FillRAM[0x2100+i] but leaves the
  write-only ones at 0 ($2104, $2116-$2119, $211B, $211E, $2121, ...), so those
  are reported apart instead of as differences.
* snes9x fills WRAM with $55 at power-on and we fill it with $00, so a byte
  that is still $55 there and $00 here is not a difference.
"""
import argparse
import os
import sys

import numpy as np

FRAME_BYTES = 256 * 224 * 2
OAM_RECORD = 0x220 + 4          # record.cpp appends the four sprite registers
CGRAM_RECORD = 0x200

# $21xx registers snes9x does not keep, so FillRAM cannot be compared there.
WRITE_ONLY = {0x04, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E,
              0x1F, 0x20, 0x21, 0x22, 0x38, 0x39, 0x3A, 0x3B}
REG_NAMES = {
    0x00: "INIDISP", 0x01: "OBSEL", 0x02: "OAMADDL", 0x03: "OAMADDH",
    0x05: "BGMODE", 0x06: "MOSAIC", 0x07: "BG1SC", 0x08: "BG2SC",
    0x09: "BG3SC", 0x0A: "BG4SC", 0x0B: "BG12NBA", 0x0C: "BG34NBA",
    0x0D: "BG1HOFS", 0x0E: "BG1VOFS", 0x0F: "BG2HOFS", 0x10: "BG2VOFS",
    0x11: "BG3HOFS", 0x12: "BG3VOFS", 0x13: "BG4HOFS", 0x14: "BG4VOFS",
    0x15: "VMAIN", 0x23: "W12SEL", 0x24: "W34SEL", 0x25: "WOBJSEL",
    0x26: "WH0", 0x27: "WH1", 0x28: "WH2", 0x29: "WH3", 0x2A: "WBGLOG",
    0x2B: "WOBJLOG", 0x2C: "TM", 0x2D: "TS", 0x2E: "TMW", 0x2F: "TSW",
    0x30: "CGWSEL", 0x31: "CGADSUB", 0x32: "COLDATA", 0x33: "SETINI",
    0x34: "MPYL", 0x35: "MPYM", 0x36: "MPYH", 0x37: "SLHV",
    0x3C: "OPHCT", 0x3D: "OPVCT", 0x3E: "STAT77", 0x3F: "STAT78",
}
IO_NAMES = {0x00: "NMITIMEN", 0x0B: "MDMAEN", 0x0C: "HDMAEN", 0x0D: "MEMSEL"}


def reg_name(index):
    return "$21%02X %s" % (index, REG_NAMES.get(index, "?"))


def io_name(index):
    return "$42%02X %s" % (index, IO_NAMES.get(index, ""))


def compare(label, ours, ref, interpret=None, limit=6, quiet_zero=False, verbose=False):
    ours = np.asarray(ours)
    ref = np.asarray(ref)
    if ours.shape != ref.shape:
        print("  %-22s SHAPE ours %s vs ref %s" % (label, ours.shape, ref.shape))
        return None
    same = ours == ref
    count = int((~same).sum())
    if count == 0:
        print("  %-22s identical (%d bytes)" % (label, ours.size))
        return 0
    zeros = 0
    if quiet_zero:
        # A byte the reference never wrote (still $55) and we left at 0 is not
        # a difference: the two cores only disagree about power-on contents.
        zeros = int(((ref == 0x55) & (ours == 0)).sum())
    print("  %-22s %d of %d differ%s"
          % (label, count, ours.size, "" if not zeros else " (%d are power-on fill)" % zeros))
    shown = 0
    for index in np.flatnonzero(~same):
        if shown >= limit:
            print("  %-22s ..." % "")
            break
        note = interpret(int(index)) if interpret else ""
        print("  %-22s [%05X] ours %s ref %s %s"
              % ("", int(index), _hex(ours[index]), _hex(ref[index]), note))
        shown += 1
    if verbose:
        return count
    return count


def _hex(value):
    return "%04X" % int(value) if int(value) > 0xFF else "%02X" % int(value)


def load_stream(path, record, frame):
    if not os.path.exists(path):
        return None
    data = np.fromfile(path, dtype=np.uint8)
    if data.size < record:
        return None
    frames = data.size // record
    index = min(frame, frames - 1)
    return data[index * record:(index + 1) * record]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tag")
    ap.add_argument("--frame", type=int, default=0)
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()
    our_dir = "/tmp/%s_our" % args.tag
    ref_dir = "/tmp/%s_ref" % args.tag
    frame = args.frame
    total = 0

    print("%s, state at frame %d" % (args.tag, frame))

    # Timing first: a state that matches while the clock does not means the
    # difference will show up later, in whatever the game counts.
    state_path = os.path.join(our_dir, "state.txt")
    if os.path.exists(state_path):
        with open(state_path) as handle:
            lines = handle.read().splitlines()
        regs = [line for line in lines if line.startswith("regs ")]
        frames = [line for line in lines if not line.startswith("regs ")]
        if len(frames) >= 2:
            def cycles(index):
                return int(frames[min(index, len(frames) - 1)].split()[4])
            per_frame = (cycles(len(frames) - 1) - cycles(0)) / max(1, len(frames) - 1)
            print("  %-22s %.1f cycles/frame (%.1f at the dump frame)"
                  % ("timing", per_frame,
                     cycles(frame) - cycles(frame - 1) if frame else 0))
        if frame < len(regs):
            our_regs = np.array([int(regs[frame][5 + 2 * i:7 + 2 * i], 16)
                                 for i in range(0x40)], dtype=np.uint8)
        else:
            our_regs = None
    else:
        our_regs = None

    ref_fill = np.fromfile(os.path.join(ref_dir, "fillram.bin"), dtype=np.uint8) \
        if os.path.exists(os.path.join(ref_dir, "fillram.bin")) else None

    if our_regs is not None and ref_fill is not None:
        ref_regs = ref_fill[0x2100:0x2140]
        bad = 0
        for index in range(0x40):
            if index in WRITE_ONLY:
                continue
            if int(ref_regs[index]) == 0 and int(our_regs[index]) != 0:
                print("  %-22s ref keeps 0 (write-only?) ours %02X"
                      % (reg_name(index), int(our_regs[index])))
                continue
            if int(ref_regs[index]) != int(our_regs[index]):
                print("  %-22s ours %02X ref %02X" % (reg_name(index),
                                                      int(our_regs[index]), int(ref_regs[index])))
                bad += 1
        print("  %-22s %d registers differ" % ("PPU registers", bad))
        total += bad
        print("  %-22s MDMAEN %02X HDMAEN %02X"
              % ("DMA enable (ref)", int(ref_fill[0x0B]), int(ref_fill[0x0C])))

    vram_our = os.path.join(our_dir, "vram.bin")
    vram_ref = os.path.join(ref_dir, "vram.bin")
    if os.path.exists(vram_our) and os.path.exists(vram_ref):
        ours = np.fromfile(vram_our, dtype=np.uint8)
        ref = np.fromfile(vram_ref, dtype=np.uint8)
        count = compare("VRAM", ours, ref, verbose=args.verbose,
                        interpret=lambda i: "word $%04X" % (i // 2))
        total += count or 0

    our_cgram = load_stream(os.path.join(our_dir, "cgram.bin"), CGRAM_RECORD, frame)
    ref_cgram = os.path.join(ref_dir, "cgram.bin")
    if our_cgram is not None and os.path.exists(ref_cgram):
        ref = np.fromfile(ref_cgram, dtype=np.uint8)
        words_our = our_cgram.reshape(-1, 2).astype(np.uint16)
        words_our = (words_our[:, 0] | (words_our[:, 1] << 8)).astype(np.uint16)
        words_ref = (ref[0::2].astype(np.uint16) | (ref[1::2].astype(np.uint16) << 8))
        count = compare("CGRAM", words_our, words_ref, verbose=args.verbose,
                        interpret=lambda i: "entry %d" % i)
        total += count or 0

    our_oam = load_stream(os.path.join(our_dir, "oam.bin"), OAM_RECORD, frame)
    ref_oam = os.path.join(ref_dir, "oam.bin")
    if our_oam is not None and os.path.exists(ref_oam):
        ref = np.fromfile(ref_oam, dtype=np.uint8)
        count = compare("OAM", our_oam[:0x220], ref[:0x220], verbose=args.verbose,
                        interpret=lambda i: "sprite %d" % (i // 4) if i < 0x200 else "high table")
        total += count or 0
        if our_oam is not None and len(our_oam) >= OAM_RECORD:
            extra = our_oam[0x220:0x224]
            print("  %-22s OBSEL %02X BGMODE %02X TM %02X OAMADD %02X (ours)"
                  % ("sprite registers", int(extra[0]), int(extra[1]),
                     int(extra[2]), int(extra[3])))

    our_ram = os.path.join(our_dir, "ram.bin")
    ref_ram = os.path.join(ref_dir, "ram.bin")
    if os.path.exists(our_ram) and os.path.exists(ref_ram):
        ours = np.fromfile(our_ram, dtype=np.uint8)
        ref = np.fromfile(ref_ram, dtype=np.uint8)
        count = compare("WRAM", ours, ref, verbose=args.verbose, quiet_zero=True,
                        interpret=lambda i: "$7E%04X" % i)
        total += count or 0

    print("  %-22s %d" % ("state blocks differing", total))
    return 0


if __name__ == "__main__":
    sys.exit(main())
