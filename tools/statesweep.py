#!/usr/bin/env python3
"""Compare the machine state at chosen checkpoints across versions and snes9x.

    tools/statesweep.py --frames 300 900 --tags v0.6.65 v0.6.72 HEAD

For every ROM, checkpoint frame and version this records a window of frames
around the checkpoint (record: STATE_FROM/STATE_TO) and compares each frame of
that window against the reference frame, so the comparison does not assume the
two emulators are in phase. It reports, at the best matching frame offset:

* VRAM, CGRAM, OAM and WRAM byte differences, plus the number of PPU registers
  that differ (skipping the write-only ones snes9x does not keep),
* how many of the 256x224 pixels differ from snes9x.

That is the savestate comparison: a version whose VRAM and CGRAM are already
clean but whose picture is not is a renderer problem, and one whose WRAM differs
is a CPU/bus problem that will show up later.
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import verscmp  # build_tag, run, WORK, CORE, ROOT

W, H = 256, 224
FRAME_BYTES = W * H * 2
OAM_RECORD = 0x220 + 4
CGRAM_RECORD = 0x200
WRITE_ONLY = {0x04, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E,
              0x1F, 0x20, 0x21, 0x22, 0x38, 0x39, 0x3A, 0x3B}


def slug(path):
    return "".join(c if c.isalnum() else "_" for c in os.path.basename(path))[:24]


def ref_state(rom, frame):
    out = os.path.join(verscmp.WORK, "refstate__%s" % slug(rom))
    os.makedirs(out, exist_ok=True)
    marker = os.path.join(out, "fillram.bin")
    binary = os.path.join(verscmp.WORK, "refrec")
    if not os.path.exists(binary):
        verscmp.run(["g++", "-std=c++17", "-O2", os.path.join(verscmp.ROOT, "tools", "refrec.cpp"),
                     "-o", binary, "-ldl"])
    env = dict(os.environ, FRAMES_FROM="0", FRAMES_TO=str(frame + 2), REG_FRAME=str(frame))
    verscmp.run([binary, verscmp.CORE, rom, out, str(frame + 2)], env=env)
    return out


def our_state(binary, rom, tag, frame, window):
    out = os.path.join(verscmp.WORK, "state_%s__%s__%d"
                       % (tag.replace("/", "_"), slug(rom), frame))
    os.makedirs(out, exist_ok=True)
    for name in os.listdir(out):
        os.unlink(os.path.join(out, name))
    env = dict(os.environ, FRAMES_FROM="0", FRAMES_TO=str(frame + window + 1),
               STATE_FROM=str(max(0, frame - window)), STATE_TO=str(frame + window))
    verscmp.run([binary, rom, out, str(frame + window + 1)], env=env)
    return out


def load565(directory, frame, count=1 << 30):
    path = os.path.join(directory, "frames565.raw")
    if not os.path.exists(path):
        return None
    data = np.fromfile(path, dtype=np.uint8)
    frames = data.size // FRAME_BYTES
    if frame >= frames:
        return None
    block = data[frame * FRAME_BYTES:(frame + 1) * FRAME_BYTES].reshape(H, W, 2)
    return (block[:, :, 0].astype(np.uint16) | (block[:, :, 1].astype(np.uint16) << 8))


def stream(directory, name, record, frame):
    path = os.path.join(directory, name)
    if not os.path.exists(path):
        return None
    data = np.fromfile(path, dtype=np.uint8)
    if data.size < (frame + 1) * record:
        return None
    return data[frame * record:(frame + 1) * record]


def compare(our_dir, our_frame, ref_dir, ref_frame):
    """Differences per state block plus the picture, at one pair of frames."""
    result = {}
    vram_our = os.path.join(our_dir, "vram_%04d.bin" % our_frame)
    vram_ref = os.path.join(ref_dir, "vram.bin")
    if os.path.exists(vram_our) and os.path.exists(vram_ref):
        a = np.fromfile(vram_our, dtype=np.uint8)
        b = np.fromfile(vram_ref, dtype=np.uint8)
        result["vram"] = int((a != b).sum())
    ram_our = os.path.join(our_dir, "ram_%04d.bin" % our_frame)
    ram_ref = os.path.join(ref_dir, "ram.bin")
    if os.path.exists(ram_our) and os.path.exists(ram_ref):
        a = np.fromfile(ram_our, dtype=np.uint8)
        b = np.fromfile(ram_ref, dtype=np.uint8)
        written = b != 0x55
        result["wram"] = int(((a != b) & written).sum())
    regs_our = os.path.join(our_dir, "ppu_%04d.bin" % our_frame)
    fill = os.path.join(ref_dir, "fillram.bin")
    if os.path.exists(regs_our) and os.path.exists(fill):
        a = np.fromfile(regs_our, dtype=np.uint8)
        b = np.fromfile(fill, dtype=np.uint8)[0x2100:0x2140]
        bad = 0
        for index in range(0x40):
            if index in WRITE_ONLY:
                continue
            if int(b[index]) == 0 and int(a[index]) != 0:
                continue
            if int(a[index]) != int(b[index]):
                bad += 1
        result["regs"] = bad
    our_cgram = stream(our_dir, "cgram.bin", CGRAM_RECORD, our_frame)
    ref_cgram = os.path.join(ref_dir, "cgram.bin")
    if our_cgram is not None and os.path.exists(ref_cgram):
        b = np.fromfile(ref_cgram, dtype=np.uint8)
        a = our_cgram.reshape(-1, 2).astype(np.uint16)
        a = a[:, 0] * 4 + a[:, 1]
        b = b[0::2].astype(np.uint16) * 4 + b[1::2].astype(np.uint16)
        result["cgram"] = int((a != b).sum())
    our_oam = stream(our_dir, "oam.bin", OAM_RECORD, our_frame)
    ref_oam = os.path.join(ref_dir, "oam.bin")
    if our_oam is not None and os.path.exists(ref_oam):
        b = np.fromfile(ref_oam, dtype=np.uint8)
        result["oam"] = int((our_oam[:0x220] != b[:0x220]).sum())
    a = load565(our_dir, our_frame)
    b = load565(ref_dir, ref_frame)
    if a is not None and b is not None:
        result["pixels"] = 100.0 * float((a != b).mean())
    return result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--roms", nargs="*", default=verscmp.DEFAULT_ROMS)
    ap.add_argument("--frames", nargs="*", type=int, default=[300, 900])
    ap.add_argument("--tags", nargs="*", default=None)
    ap.add_argument("--window", type=int, default=6)
    args = ap.parse_args()

    tags = args.tags
    if not tags:
        result = verscmp.run(["git", "tag", "--sort=v:refname"], cwd=verscmp.ROOT)
        tags = [t for t in result.stdout.split() if t.startswith("v0.6.")][-5:]
    tags = list(tags) + ["HEAD"]
    os.makedirs(verscmp.WORK, exist_ok=True)

    print("%-16s %-22s %5s %4s %6s %6s %5s %5s %5s %7s"
          % ("version", "rom", "frame", "lag", "vram", "cgram", "oam", "wram", "regs", "pixels%"))
    for rom in args.roms:
        for frame in args.frames:
            ref_dir = ref_state(rom, frame)
            for tag in tags:
                built = verscmp.build_tag(tag)
                binary = built[0] if isinstance(built, tuple) else built
                window = built[1] if isinstance(built, tuple) else True
                if not binary:
                    print("%-16s %-22s %5d  build failed" % (tag, slug(rom), frame))
                    continue
                our_dir = our_state(binary, rom, tag, frame, args.window if window else 0)
                best = None
                for lag in range(-(args.window if window else 0),
                                 (args.window if window else 0) + 1):
                    our_frame = frame + lag
                    if our_frame < 0:
                        continue
                    stats = compare(our_dir, our_frame, ref_dir, frame)
                    if "vram" not in stats:
                        continue
                    # The picture decides the offset: state can tie between two
                    # neighbouring frames while only one of them is the frame the
                    # reference is showing.
                    state = sum(stats.get(k, 0) for k in ("vram", "cgram", "oam", "wram"))
                    score = (round(stats.get("pixels", 101.0), 2), state)
                    if best is None or score < best[0]:
                        best = (score, lag, stats)
                if not best:
                    print("%-16s %-22s %5d  no state" % (tag, slug(rom), frame))
                    continue
                _, lag, stats = best
                print("%-16s %-22s %5d %+4d %6d %6d %5d %5d %5d %7.2f"
                      % (tag, slug(rom), frame, lag, stats.get("vram", -1),
                         stats.get("cgram", -1), stats.get("oam", -1),
                         stats.get("wram", -1), stats.get("regs", -1),
                         stats.get("pixels", -1.0)), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
