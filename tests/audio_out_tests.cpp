// Host tests for the waveOut path. A fake device stands in for the card, so the
// fallback when a rate is refused and the stream the card would receive at each
// rate can be checked without Windows.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "audio_out.h"
#include "config.h"

namespace {
int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* what, int line, long long got, long long want) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL line %d  %s: got %lld want %lld\n", line, what, got, want);
}

#define CHECK(cond) Report((cond), #cond, __LINE__, 0, 0)
#define CHECK_EQ(got, want) Report((got) == (want), #got " == " #want, __LINE__, (long long)(got), (long long)(want))

HWND kWindow = reinterpret_cast<HWND>(1);

// 533 source frames per emulated frame at 60.0988 frames a second: what the DSP
// hands over and what the card consumes over the same wall time.
constexpr int kSourceFrames = 533;
constexpr double kFramesPerSecond = 60.0988;
constexpr int kSlices = 8;

// The card's clock is moved in eighths of a frame with a pump between them,
// the way the pump thread sees it, instead of in one lump per emulated frame.
void PlayOneFrame(AudioOut& out, int rate) {
    for (int slice = 0; slice < kSlices; ++slice) {
        FakeDevice().Play(double(rate) / kFramesPerSecond / kSlices);
        // The pump has its own thread in the emulator; here the test thread
        // calls it so the run is deterministic.
        out.Pump();
    }
}

std::vector<int16_t> Sine(int frames, double* phase) {
    std::vector<int16_t> out(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        const int16_t value = int16_t(10000.0 * std::sin(*phase));
        out[size_t(i) * 2] = value;
        out[size_t(i) * 2 + 1] = value;
        *phase += 2.0 * 3.14159265358979 * 440.0 / 32040.0;
    }
    return out;
}

// The device refuses 48,000 Hz: the emulator must keep playing at the rate that
// works instead of going silent with the menu claiming the new one.
void TestRefusedRateFallsBack() {
    FakeDevice().Reset();
    FakeDevice().rejectRate = 48000;
    AudioOut out;
    CHECK(out.Start(kWindow, 44100, 100));
    CHECK(out.Active());
    CHECK_EQ(out.SampleRate(), 44100);

    CHECK(!out.SetSampleRate(48000));
    CHECK_EQ(out.SampleRate(), 44100);
    CHECK(out.Active());

    // A rate it does accept still switches.
    CHECK(out.SetSampleRate(32000));
    CHECK_EQ(out.SampleRate(), 32000);
    CHECK(out.Active());

    // And asking for the refused one again keeps 32,000 playing.
    CHECK(!out.SetSampleRate(48000));
    CHECK_EQ(out.SampleRate(), 32000);
    out.Stop();
}

// The startup path: a saved rate the device will not open has to fail so the
// caller can fall back, not leave the emulator mute.
void TestRefusedRateAtStartup() {
    FakeDevice().Reset();
    FakeDevice().rejectRate = 48000;
    AudioOut out;
    CHECK(!out.Start(kWindow, 48000, 100));
    CHECK(!out.Active());
    CHECK(out.Start(kWindow, 44100, 100));
    CHECK_EQ(out.SampleRate(), 44100);
    CHECK_EQ(FakeDevice().openCalls, 2);
    out.Stop();
}

// One minute of audio into a card at every rate: the stream has to come out
// whole (no dropped blocks, no silence in the middle) and the cost per emulated
// frame has to stay small, which is the claim that 48 kHz is not slower.
void TestStreamAtEveryRate() {
    std::printf("\n  rate  buffer  written  expected  pad  us/frame  max step\n");
    for (int rate : Config::kSampleRates) {
        FakeDevice().Reset();
        AudioOut out;
        CHECK(out.Start(kWindow, rate, 100));
        const int bufferFrames = std::clamp(rate / 160, 128, 2048);

        double phase = 0.0;
        const int frames = 3600;
        double total = 0.0;
        int worstRing = 0;
        int warmupPads = 0;
        for (int frame = 0; frame < frames; ++frame) {
            PlayOneFrame(out, rate);
            const std::vector<int16_t> chunk = Sine(kSourceFrames, &phase);
            const auto start = std::chrono::steady_clock::now();
            out.Push(chunk.data(), kSourceFrames);
            total += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
            worstRing = std::max(worstRing, out.RingFrames());
            if (frame == 60) warmupPads = out.PadWrites();
        }
        out.Stop();

        const long long written = (long long)FakeDevice().stream.size() / 2;
        const long long expected = (long long)(double(rate) * frames / kFramesPerSecond);
        // The two priming buffers of silence plus what is left in the ring.
        Report(std::llabs(written - expected) <= 4LL * bufferFrames, "frames written", __LINE__, written,
               expected);
        CHECK_EQ(FakeDevice().openRate, rate);
        // Silence in the middle of the music is what the padding path writes
        // when this side has fallen behind the card. The first pushes do pad,
        // while the two priming buffers are still all the card has; after the
        // first second there must be none.
        Report(out.PadWrites() == warmupPads, "no padding after the first second", __LINE__,
               out.PadWrites(), warmupPads);
        // The backlog has to sit near the target instead of growing until the
        // 32,768-frame ring starts throwing the oldest samples away.
        Report(worstRing < 8 * bufferFrames, "ring backlog stays bounded", __LINE__, worstRing,
               8 * bufferFrames);

        // A sine has to stay a sine: a dropped or duplicated block shows up as a
        // step much larger than the waveform's own slope.
        const double slew = 10000.0 * 2.0 * 3.14159265358979 * 440.0 / double(rate) * 1.5;
        int worstStep = 0;
        const std::vector<int16_t>& stream = FakeDevice().stream;
        for (size_t i = std::max<size_t>(size_t(rate) * 2, 2); i + 1 < stream.size(); i += 2) {
            worstStep = std::max(worstStep, std::abs(int(stream[i]) - int(stream[i - 2])));
        }
        Report(double(worstStep) <= slew, "stream stays continuous", __LINE__, worstStep, (long long)slew);
        std::printf("  %5d  %6d  %7lld  %8lld  %3d  %8.2f  %8d\n", rate, bufferFrames, written, expected,
                    out.PadWrites(), total / frames, worstStep);
    }
}

// A card whose crystal runs 0.3 % slow has to be absorbed by the trim, not by
// the queue growing until the ring throws the oldest samples away.
void TestSlowCardAbsorbed() {
    const int rate = 48000;
    FakeDevice().Reset();
    AudioOut out;
    CHECK(out.Start(kWindow, rate, 100));
    const std::vector<int16_t> chunk(kSourceFrames * 2, 1000);
    int worstQueued = 0;
    int worstRing = 0;
    for (int frame = 0; frame < 1800; ++frame) {
        for (int slice = 0; slice < kSlices; ++slice) {
            FakeDevice().Play(double(rate) / kFramesPerSecond / kSlices * 0.997);
            out.Pump();
        }
        out.Push(chunk.data(), kSourceFrames);
        if (frame > 300) {
            worstQueued = std::max(worstQueued, out.QueuedFrames());
            worstRing = std::max(worstRing, out.RingFrames());
        }
    }
    out.Stop();
    // Four buffers plus what one push hands over, and a ring that is draining
    // rather than filling: the 0.3 % has to come out of the trim.
    Report(worstQueued < 4800, "queue stays bounded on a slow card", __LINE__, worstQueued, 4800);
    Report(worstRing < 4800, "ring stays bounded on a slow card", __LINE__, worstRing, 4800);
}
}  // namespace

int main() {
    TestRefusedRateFallsBack();
    TestRefusedRateAtStartup();
    TestStreamAtEveryRate();
    TestSlowCardAbsorbed();
    std::printf("\naudio_out_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
