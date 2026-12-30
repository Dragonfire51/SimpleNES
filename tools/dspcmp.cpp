// Sample by sample comparison of src/dsp.h against snes9x's S-DSP.
//
//   dspcmp [seed] [random|fixed]
//
// Both cores are stepped in lockstep with the same register program and the
// same 64 KiB of ARAM, and every output sample is diffed, so a difference is
// reported at the sample it happens on. "fixed" uses one voice on a constant
// BRR block with plain ADSR; "random" gives every register and the whole of
// ARAM a seeded random value, which is what catches the order of the internal
// clocks. The seed also picks the program, so a failing case can be replayed.
//
// Build it against an unmodified snes9x tree: the reference pushes every
// sample through its resampler, so the harness owns one and drains it.
//
//   SNES9X=/path/to/snes9x
//   g++ -std=c++17 -O2 -I src -I "$SNES9X" -I "$SNES9X/apu/bapu/dsp" -include "$SNES9X/apu/resampler.h" -D'S9xMSU1Generate(n)=' tools/dspcmp.cpp "$SNES9X/apu/bapu/dsp/SPC_DSP.cpp" -o /tmp/dspcmp
//
// The -D is needed because the output hook references S9xMSU1Generate even
// when Settings.MSU1 is clear, and snes9x.h does not declare it.
//
// Exit status is 0 when every sample matches.
#define private public
#include "dsp.h"
#undef private

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "snes9x.h"
#include "SPC_DSP.h"

SSettings Settings;

static unsigned gSeed = 1;

static unsigned Rnd() {
    gSeed = gSeed * 1103515245u + 12345u;
    return (gSeed >> 16) & 0x7FFF;
}

static int RndRange(int lo, int hi) { return lo + int(Rnd() % unsigned(hi - lo + 1)); }

static void FillAram(uint8_t* aram) {
    for (int i = 0; i < 0x10000; ++i) aram[i] = uint8_t(Rnd());
    // A real sample directory, so the voices decode from the same places.
    for (int n = 0; n < 8; ++n) {
        const int start = 0x1000 + n * 0x100;
        const int loop = start + 0x40;
        aram[0x0400 + n * 4 + 0] = uint8_t(start);
        aram[0x0400 + n * 4 + 1] = uint8_t(start >> 8);
        aram[0x0400 + n * 4 + 2] = uint8_t(loop);
        aram[0x0400 + n * 4 + 3] = uint8_t(loop >> 8);
    }
}

int main(int argc, char** argv) {
    const int kSamples = 6000;
    if (argc > 1) gSeed = unsigned(std::strtoul(argv[1], nullptr, 10));
    const bool randomise = argc > 2 && std::strcmp(argv[2], "random") == 0;
    const unsigned seed = gSeed;

    Settings.InterpolationMethod = 2;
    Settings.SeparateEchoBuffer = 0;
    Settings.MSU1 = 0;

    uint8_t* ramRef = static_cast<uint8_t*>(std::calloc(0x10000, 1));
    uint8_t ramOurs[0x10000] = {};
    FillAram(ramRef);
    std::memcpy(ramOurs, ramRef, sizeof ramOurs);

    // Static: soft_reset() leaves the echo history alone, so it has to start
    // zeroed on both sides.
    static SPC_DSP ref;
    ref.init(ramRef);
    // The reference hands every sample to a resampler; a 1:1 one is a plain
    // ring we drain after each DSP frame. The resampler owns the buffer.
    static Resampler sink;
    sink.buffer_size = (kSamples + 8) * 2;
    sink.buffer = new int16_t[sink.buffer_size]();
    sink.end = 0;
    sink.start = 0;
    ref.set_output(&sink);
    std::vector<short> out;
    out.reserve(kSamples * 2);

    Dsp ours;
    ours.SetAram(ramOurs);

    auto Write = [&](int reg, int value) {
        ref.write(reg & 0x7F, uint8_t(value));
        ours.Write(uint8_t(reg & 0x7F), uint8_t(value));
    };

    Write(0x5D, 0x04);  // DIR
    Write(0x6C, 0x00);  // FLG: unmuted, echo writes on
    Write(0x0C, randomise ? RndRange(0, 0x7F) : 0x7F);
    Write(0x1C, randomise ? RndRange(0, 0x7F) : 0x7F);
    Write(0x2C, randomise ? RndRange(0, 0x7F) : 0x40);
    Write(0x3C, randomise ? RndRange(0, 0x7F) : 0x40);
    Write(0x0D, randomise ? RndRange(-0x80, 0x7F) : 0x30);
    Write(0x3D, randomise ? RndRange(0, 0xFF) : 0x00);
    Write(0x4D, randomise ? RndRange(0, 0xFF) : 0x01);
    Write(0x2D, randomise ? RndRange(0, 0xFE) : 0x00);
    Write(0x6D, 0x30);
    Write(0x7D, 0x04);
    for (int i = 0; i < 8; ++i) Write(0x0F + i * 0x10, randomise ? RndRange(-0x80, 0x7F) : 0x20);
    for (int v = 0; v < 8; ++v) {
        const int b = v << 4;
        Write(b + 0, randomise ? RndRange(0, 0x7F) : 0x60);
        Write(b + 1, randomise ? RndRange(0, 0x7F) : 0x60);
        Write(b + 2, randomise ? RndRange(0, 0xFF) : 0x00);
        Write(b + 3, randomise ? RndRange(0, 0x3F) : 0x20);
        Write(b + 4, uint8_t(v));
        if (randomise && (Rnd() & 1)) {
            Write(b + 5, RndRange(0x80, 0xFF));
            Write(b + 6, RndRange(0, 0xFF));
            Write(b + 7, 0);
        } else if (randomise) {
            Write(b + 5, RndRange(0, 0x7F));
            Write(b + 6, 0);
            Write(b + 7, RndRange(0, 0xFF));
        } else {
            Write(b + 5, 0x8F);
            Write(b + 6, 0xE0);
            Write(b + 7, 0x00);
        }
    }

    std::vector<int16_t> mine(kSamples * 2, 0);
    for (int s = 0; s < kSamples; ++s) {
        if (s == 2) Write(0x4C, 0xFF);   // key every voice on
        if (s == 3000) Write(0x5C, 0x55);  // and release the odd ones later
        ref.run(32);
        int16_t l = 0, r = 0;
        ours.Sample(ramOurs, l, r);
        mine[s * 2] = l;
        mine[s * 2 + 1] = r;
        int16_t pair[2] = {0, 0};
        sink.pull(pair, 2);
        out.push_back(pair[0]);
        out.push_back(pair[1]);
    }
    out.resize(kSamples * 2 + 8, 0);

    int diffs = 0, exact = 0, first = -1, maxDiff = 0;
    long sum = 0;
    for (int s = 0; s < kSamples; ++s) {
        const int dl = std::abs(int(mine[s * 2]) - int(out[s * 2]));
        const int dr = std::abs(int(mine[s * 2 + 1]) - int(out[s * 2 + 1]));
        const int d = dl > dr ? dl : dr;
        sum += dl + dr;
        if (d == 0) {
            ++exact;
            continue;
        }
        ++diffs;
        if (first < 0) first = s;
        if (d > maxDiff) maxDiff = d;
    }
    std::printf("seed %u %s: %d exact, %d differ, max %d, mean %.2f, first at %d\n", seed,
                randomise ? "random" : "fixed", exact, diffs, maxDiff,
                sum / double(2 * kSamples), first);
    return diffs == 0 ? 0 : 1;
}
