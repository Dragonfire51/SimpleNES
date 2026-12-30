// Host tests for the S-DSP: BRR arithmetic, envelope stages, noise, voice
// mixing, echo routing and the SPC700 -> DSP port link.
#include <cstdio>
#include <cstring>
#include <vector>

#include "apu.h"
#include "dsp.h"

namespace {
int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* what, int line, long got, long want) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL line %d  %s: got 0x%lX want 0x%lX\n", line, what, got, want);
}
#define CHECK_EQ(a, b) Report((a) == (b), #a " == " #b, __LINE__, long(a), long(b))
#define CHECK(c) Report((c), #c, __LINE__, long(c), 1)

struct Fixture {
    uint8_t aram[0x10000] = {};
    Dsp dsp;

    Fixture() { dsp.SetAram(aram); }

    void Write(uint8_t address, uint8_t value) { dsp.Write(address, value); }

    void SetupVoice(int voice, uint16_t start, uint16_t loop) {
        Write(0x5D, 0x04);  // DIR: sample table at 0x0400
        Write(uint8_t((voice << 4) + 4), 0);  // SRCN 0
        const int entry = 0x0400;
        aram[entry] = uint8_t(start);
        aram[entry + 1] = uint8_t(start >> 8);
        aram[entry + 2] = uint8_t(loop);
        aram[entry + 3] = uint8_t(loop >> 8);
        Write(uint8_t((voice << 4) + 2), 0x00);  // pitch 0x1000
        Write(uint8_t((voice << 4) + 3), 0x10);
        Write(uint8_t(voice << 4), 0x7F);        // left volume
        Write(uint8_t((voice << 4) + 1), 0x7F);  // right volume
    }

    void DirectGain(int voice, uint8_t level) {
        Write(uint8_t((voice << 4) + 5), 0x00);  // ADSR1: GAIN mode
        Write(uint8_t((voice << 4) + 7), level);  // GAIN: direct
    }

    // The KON latch, the five samples the voice spends loading its buffer and
    // the first two envelope steps, which leaves the note ready to play. The
    // latch lands on every other sample, so callers keep the count even.
    void KeyOn(int voice) {
        Write(0x4C, uint8_t(1u << voice));
        Run(8);
    }

    void Run(int samples, int16_t* lastLeft = nullptr, int16_t* lastRight = nullptr) {
        for (int i = 0; i < samples; ++i) {
            int16_t l = 0, r = 0;
            dsp.Sample(aram, l, r);
            if (lastLeft) *lastLeft = l;
            if (lastRight) *lastRight = r;
        }
    }
};

// A constant BRR block: shift 12, filter 0, End+Loop, every nibble a 7.
void FillConstantBlock(uint8_t* dest, uint8_t nibble = 0x77) {
    dest[0] = 0xC3;
    std::memset(dest + 1, nibble, 8);
}

void TestBrrFilters() {
    CHECK_EQ(Dsp::BrrSample(7, 0xC0, 0, 0), 14336);
    CHECK_EQ(Dsp::BrrSample(-8, 0xC0, 0, 0), -16384);
    CHECK_EQ(Dsp::BrrSample(7, 0x00, 0, 0), 3);
    // Reserved shifts 13..15 behave as shift 12 with the nibble shifted by 3.
    CHECK_EQ(Dsp::BrrSample(-8, 0xD0, 0, 0), -2048);
    CHECK_EQ(Dsp::BrrSample(7, 0xD0, 0, 0), 0);
    // Filter 1: p1 * 0.46875.
    CHECK_EQ(Dsp::BrrSample(0, 0xC4, 100, 0), 46);
    // Filter 2: p1*1.90625 - p2*0.9375 with p2 halved first.
    CHECK_EQ(Dsp::BrrSample(0, 0xC8, 100, 50), 71);
    // Filter 3: p1*1.796875 - p2*0.8125.
    CHECK_EQ(Dsp::BrrSample(0, 0xCC, 100, 50), 68);
}

void TestDirectGainAndRelease() {
    Fixture f;
    f.Write(0x6C, 0x00);  // no mute, no soft reset
    f.Write(0x0C, 0x7F);
    f.Write(0x1C, 0x7F);
    f.DirectGain(0, 0x7F);
    f.KeyOn(0);
    CHECK_EQ(f.dsp.EnvLevel(0), 0x7F0);
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kAttack);
    f.Write(0x5C, 0x01);  // KOFF
    f.Run(2);             // the latch and the first release step land together
    CHECK_EQ(f.dsp.EnvLevel(0), 0x7F0 - 8);
    f.Run(2);
    CHECK_EQ(f.dsp.EnvLevel(0), 0x7F0 - 3 * 8);
    f.Run(300);
    CHECK_EQ(f.dsp.EnvLevel(0), 0);
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kRelease);
}

void TestGainIncrease() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.Write(0x05, 0x00);  // ADSR1: GAIN mode
    f.Write(0x07, 0xC0 | 31);  // mode 6 (linear increase), rate 31 = every sample
    f.KeyOn(0);
    CHECK_EQ(f.dsp.EnvLevel(0), 0x40);
    f.Run(5);
    CHECK_EQ(f.dsp.EnvLevel(0), 0xE0);
}

void TestAdsrAttack() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.Write(0x05, 0x80 | 0x0F);  // ADSR, attack rate 31 (step 0x400)
    f.Write(0x06, 0x00);         // sustain level 0, sustain rate 0
    f.Write(0x4C, 0x01);
    f.Run(6);  // latch and key-on delay: the envelope has not run yet
    CHECK_EQ(f.dsp.EnvLevel(0), 0);
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kAttack);
    f.Run(1);  // first attack step
    CHECK_EQ(f.dsp.EnvLevel(0), 0x400);
    f.Run(2);  // 0x400 + 2 * 0x400 clips, so the voice moves on to Decay
    CHECK_EQ(f.dsp.EnvLevel(0), 0x7FF);
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kDecay);
}

void TestPlaybackAndEndx() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.Write(0x0C, 0x7F);
    f.Write(0x1C, 0x7F);
    f.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&f.aram[0x0500]);
    f.DirectGain(0, 0x7F);
    f.KeyOn(0);
    int16_t l = 0, r = 0;
    int peak = 0;
    for (int i = 0; i < 40; ++i) {
        f.Run(1, &l, &r);
        if (l > peak) peak = l;
        if (l < -peak) peak = -l;
    }
    CHECK(peak > 1000);
    CHECK_EQ(l, r);
    CHECK(f.dsp.Endx() & 1);
    f.Write(0x7C, 0x00);
    CHECK_EQ(f.dsp.Endx(), 0);

    Fixture silent;
    silent.Write(0x6C, 0x00);
    silent.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&silent.aram[0x0500], 0x00);
    silent.DirectGain(0, 0x7F);
    silent.KeyOn(0);
    int16_t sl = 0, sr = 0;
    int16_t silentPeak = 0;
    for (int i = 0; i < 40; ++i) {
        silent.Run(1, &sl, &sr);
        if (sl > silentPeak) silentPeak = sl;
        if (sl < -silentPeak) silentPeak = -sl;
    }
    CHECK_EQ(silentPeak, 0);
}

void TestPanAndMute() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.Write(0x0C, 0x7F);
    f.Write(0x1C, 0x7F);
    f.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&f.aram[0x0500]);
    f.Write(0x01, 0x00);  // right volume 0
    f.DirectGain(0, 0x7F);
    f.KeyOn(0);
    int16_t l = 0, r = 0;
    int peakRight = 0, peakLeft = 0;
    for (int i = 0; i < 30; ++i) {
        f.Run(1, &l, &r);
        if (r > peakRight) peakRight = r;
        if (r < -peakRight) peakRight = -r;
        if (l > peakLeft) peakLeft = l;
        if (l < -peakLeft) peakLeft = -l;
    }
    CHECK_EQ(peakRight, 0);
    CHECK(peakLeft > 0);
    f.Write(0x6C, 0x40);  // mute
    f.Run(1, &l, &r);
    CHECK_EQ(l, 0);
    CHECK_EQ(r, 0);
}

// PMON ($2D) scales voice n's pitch counter by voice n-1's output. A silent
// modulator has to leave the carrier untouched, and a loud one has to bend it.
void TestPitchModulation() {
    struct Carrier {
        std::vector<int16_t> samples;
    };
    auto capture = [](bool pmon, uint8_t modulatorGain) {
        Fixture f;
        f.Write(0x6C, 0x00);  // no mute, no soft reset
        f.Write(0x0C, 0x7F);
        f.Write(0x1C, 0x7F);
        f.Write(0x5D, 0x04);  // DIR: sample table at $0400
        f.aram[0x0400] = 0x00;
        f.aram[0x0401] = 0x06;  // sample 0 at $0600
        f.aram[0x0402] = 0x00;
        f.aram[0x0403] = 0x06;
        f.aram[0x0404] = 0x00;
        f.aram[0x0405] = 0x07;  // sample 1 at $0700
        f.aram[0x0406] = 0x00;
        f.aram[0x0407] = 0x07;
        FillConstantBlock(f.aram + 0x0600, 0x77);  // modulator: loud and positive
        FillConstantBlock(f.aram + 0x0700, 0x35);  // carrier: quieter, still moving
        for (int voice = 0; voice < 2; ++voice) {
            f.Write(uint8_t((voice << 4) + 2), 0x00);  // pitch $1000
            f.Write(uint8_t((voice << 4) + 3), 0x10);
            f.Write(uint8_t((voice << 4) + 4), uint8_t(voice));  // SRCN
            f.DirectGain(voice, voice == 0 ? modulatorGain : 0x7F);
        }
        f.Write(0x00, 0x00);  // the modulator stays out of the mix
        f.Write(0x01, 0x00);
        f.Write(0x10, 0x7F);  // the carrier is audible
        f.Write(0x11, 0x7F);
        if (pmon) f.Write(0x2D, 0x02);  // PMON bit 1: voice 1 follows voice 0
        f.KeyOn(0);
        f.KeyOn(1);
        Carrier out;
        for (int i = 0; i < 64; ++i) {
            int16_t l = 0, r = 0;
            f.dsp.Sample(f.aram, l, r);
            out.samples.push_back(l);
        }
        return out;
    };

    const Carrier plain = capture(false, 0x7F);
    const Carrier silentModulator = capture(true, 0x00);
    const Carrier loudModulator = capture(true, 0x7F);

    int lit = 0;
    for (int16_t sample : plain.samples) lit += sample != 0 ? 1 : 0;
    CHECK_EQ(lit > 0, 1);  // the carrier really plays, so the comparisons matter
    CHECK_EQ(plain.samples == silentModulator.samples, 1);
    CHECK_EQ(plain.samples != loudModulator.samples, 1);
}

void TestNoise() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.Write(0x0C, 0x7F);
    f.Write(0x1C, 0x7F);
    f.Write(0x00, 0x7F);
    f.Write(0x01, 0x7F);
    f.Write(0x3D, 0x01);  // NON: voice 0 noise
    f.Write(0x6C, 0x1F);  // noise clock = 32 kHz, no mute, echo writes disabled
    f.DirectGain(0, 0x7F);
    f.KeyOn(0);
    const int16_t first = f.dsp.NoiseLevel();
    int changed = 0, peak = 0;
    for (int i = 0; i < 30; ++i) {
        int16_t l = 0, r = 0;
        f.Run(1, &l, &r);
        if (f.dsp.NoiseLevel() != first) ++changed;
        if (l > peak) peak = l;
        if (l < -peak) peak = -l;
    }
    CHECK(changed > 0);
    CHECK(peak > 0);
}

void TestMasterVolume() {
    Fixture muted;
    muted.Write(0x6C, 0x00);
    muted.Write(0x0C, 0x00);  // MVOLL = 0
    muted.Write(0x1C, 0x00);
    muted.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&muted.aram[0x0500]);
    muted.DirectGain(0, 0x7F);
    muted.KeyOn(0);
    int16_t l = 1, r = 1;
    muted.Run(40, &l, &r);
    CHECK_EQ(l, 0);
    CHECK_EQ(r, 0);

    Fixture loud;
    loud.Write(0x6C, 0x00);
    loud.Write(0x0C, 0x7F);
    loud.Write(0x1C, 0x7F);
    loud.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&loud.aram[0x0500]);
    loud.DirectGain(0, 0x7F);
    loud.KeyOn(0);
    loud.Run(40, &l, &r);
    CHECK(l != 0 || r != 0);
}

void TestEchoRouting() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&f.aram[0x0500]);
    f.Write(0x6D, 0x06);  // echo buffer at 0x0600
    f.Write(0x7D, 0x01);  // 2 KiB
    f.Write(0x4D, 0x01);  // echo voice 0
    f.Write(0x0D, 0x40);  // feedback
    f.Write(0x2C, 0x7F);
    f.Write(0x3C, 0x7F);
    f.Write(0x0F, 0x7F);  // FIR0 only
    f.DirectGain(0, 0x7F);
    f.KeyOn(0);
    f.Run(30);
    int written = 0;
    for (int i = 0; i < 128; ++i) written += f.aram[0x0600 + i] != 0;
    CHECK(written > 0);

    // With echo writes disabled the buffer must stay untouched.
    f.Write(0x6C, 0x20);
    uint8_t snapshot[128];
    std::memcpy(snapshot, &f.aram[0x0600], sizeof snapshot);
    f.Run(30);
    CHECK(std::memcmp(snapshot, &f.aram[0x0600], sizeof snapshot) == 0);
}

void TestSpcPortLink() {
    Apu apu;
    apu.spc.Poke(0xF2, 0x6C);
    apu.spc.Poke(0xF3, 0x60);
    CHECK_EQ(apu.dsp.Read(0x6C), 0x60);
    apu.spc.Poke(0xF2, 0x7C);
    CHECK_EQ(apu.spc.Peek(0xF3), apu.dsp.Read(0x7C));
}

void TestApuGeneratesSamples() {
    Apu apu;
    apu.spc.Poke(0xF2, 0x6C);
    apu.spc.Poke(0xF3, 0x00);
    apu.spc.Poke(0xF2, 0x5D);
    apu.spc.Poke(0xF3, 0x04);
    apu.spc.Poke(0xF2, 0x04);  // SRCN 0
    apu.spc.Poke(0xF3, 0x00);
    apu.spc.Poke(0xF2, 0x02);  // pitch 0x1000
    apu.spc.Poke(0xF3, 0x00);
    apu.spc.Poke(0xF2, 0x03);
    apu.spc.Poke(0xF3, 0x10);
    apu.spc.Poke(0xF2, 0x00);  // volume
    apu.spc.Poke(0xF3, 0x7F);
    apu.spc.Poke(0xF2, 0x01);
    apu.spc.Poke(0xF3, 0x7F);
    apu.spc.Poke(0xF2, 0x0C);
    apu.spc.Poke(0xF3, 0x7F);
    apu.spc.Poke(0xF2, 0x1C);
    apu.spc.Poke(0xF3, 0x7F);
    apu.spc.Poke(0xF2, 0x05);
    apu.spc.Poke(0xF3, 0x00);
    apu.spc.Poke(0xF2, 0x07);
    apu.spc.Poke(0xF3, 0x7F);
    const int entry = 0x0400;
    apu.spc.aram[entry] = 0x00;
    apu.spc.aram[entry + 1] = 0x05;
    apu.spc.aram[entry + 2] = 0x00;
    apu.spc.aram[entry + 3] = 0x05;
    FillConstantBlock(&apu.spc.aram[0x0500]);
    apu.spc.Poke(0xF2, 0x4C);
    apu.spc.Poke(0xF3, 0x01);  // KON voice 0

    apu.Run(32 * 20);
    CHECK_EQ(apu.AvailableSamples(), 20);
    int peak = 0;
    int16_t l = 0, r = 0;
    while (apu.PopSample(l, r)) {
        if (l > peak) peak = l;
        if (l < -peak) peak = -l;
    }
    CHECK(peak > 1000);
}

// $4C is read by the DSP once every other sample, so a key-on reaches the voice
// a sample or two after the write and no sooner. Writing straight through used
// to start the note on the same sample the driver wrote the register.
void TestKeyOnWaitsForTheLatch() {
    Fixture f;
    f.Write(0x6C, 0x00);
    f.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&f.aram[0x0500]);
    f.DirectGain(0, 0x7F);
    f.Write(0x4C, 0x01);
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kRelease);
    f.Run(1);  // nothing is latched on the first sample after the write
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kRelease);
    f.Run(1);  // the latch lands here and voice 0 is clocked after it
    CHECK_EQ(f.dsp.EnvelopeMode(0), Dsp::kAttack);
}

// V3c tests the header of the block the voice is on now, so an end block with
// the mute bit silences the voice on the sample it reaches it. Keeping the
// header of the last decode instead left the voice muted for six samples after
// a loop back to a clean block, which is what made notes drop out.
void TestEndMuteHeaderSilencesTheVoice() {
    Fixture muted;
    muted.Write(0x6C, 0x00);
    muted.Write(0x0C, 0x7F);
    muted.Write(0x1C, 0x7F);
    muted.SetupVoice(0, 0x0500, 0x0500);
    muted.aram[0x0500] = 0x01;  // end block, mute
    std::memset(&muted.aram[0x0501], 0x77, 8);
    muted.DirectGain(0, 0x7F);
    muted.KeyOn(0);
    int16_t l = 0, r = 0;
    int peak = 0;
    for (int i = 0; i < 20; ++i) {
        muted.Run(1, &l, &r);
        if (l > peak) peak = l;
        if (l < -peak) peak = -l;
    }
    CHECK_EQ(peak, 0);
    CHECK_EQ(muted.dsp.EnvLevel(0), 0);

    Fixture clean;
    clean.Write(0x6C, 0x00);
    clean.Write(0x0C, 0x7F);
    clean.Write(0x1C, 0x7F);
    clean.SetupVoice(0, 0x0500, 0x0500);
    FillConstantBlock(&clean.aram[0x0500]);
    clean.DirectGain(0, 0x7F);
    clean.KeyOn(0);
    peak = 0;
    for (int i = 0; i < 20; ++i) {
        clean.Run(1, &l, &r);
        if (l > peak) peak = l;
        if (l < -peak) peak = -l;
    }
    CHECK(peak > 1000);
}
}  // namespace

int main() {
    TestBrrFilters();
    TestDirectGainAndRelease();
    TestGainIncrease();
    TestAdsrAttack();
    TestPlaybackAndEndx();
    TestPanAndMute();
    TestPitchModulation();
    TestKeyOnWaitsForTheLatch();
    TestEndMuteHeaderSilencesTheVoice();
    TestNoise();
    TestEchoRouting();
    TestMasterVolume();
    TestSpcPortLink();
    TestApuGeneratesSamples();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
