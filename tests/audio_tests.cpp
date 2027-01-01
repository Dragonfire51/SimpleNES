// Host tests for the 32,040.5 Hz -> output-rate resampler. waveOut itself needs
// Windows; the resampling and volume maths live here and are tested directly.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "audio_out.h"

namespace {
int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* what, int line, long long got, long long want) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL line %d  %s: got %lld want %lld\n", line, what, got, want);
}
#define CHECK_EQ(a, b) Report((a) == (b), #a " == " #b, __LINE__, (long long)(a), (long long)(b))
#define CHECK_NEAR(a, b, tol) \
    Report(std::llabs((long long)(a) - (long long)(b)) <= (tol), #a " ~= " #b, __LINE__, (long long)(a), (long long)(b))

std::vector<int16_t> Ramp(int frames, int phase = 0) {
    std::vector<int16_t> out(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        out[size_t(i) * 2] = int16_t((phase + i) % 1000);
        out[size_t(i) * 2 + 1] = int16_t(-((phase + i) % 1000));
    }
    return out;
}

void TestPassThroughAtSourceRate() {
    AudioResampler r;
    r.Reset(AudioResampler::kSourceRate);
    const auto input = Ramp(100);
    std::vector<int16_t> out;
    r.Push(input.data(), 100, out);
    CHECK_EQ(out.size() / 2, 99);  // the last frame waits for its neighbour
    for (size_t i = 0; i < out.size(); ++i) CHECK_EQ(out[i], input[i]);
}

void TestChunkBoundaryKeepsPhase() {
    AudioResampler r;
    r.Reset(AudioResampler::kSourceRate);
    const auto first = Ramp(100, 0);
    const auto second = Ramp(100, 100);
    std::vector<int16_t> out;
    r.Push(first.data(), 100, out);
    r.Push(second.data(), 100, out);
    CHECK_EQ(out.size() / 2, 199);
    CHECK_EQ(out[99 * 2], 99);  // no duplicated or skipped frame at the seam
    CHECK_EQ(out[100 * 2], 100);
}

void TestDownsample16k() {
    AudioResampler r;
    r.Reset(16000);
    const auto input = Ramp(1000);
    std::vector<int16_t> out;
    r.Push(input.data(), 1000, out);
    CHECK_NEAR(out.size() / 2, 500, 2);
    CHECK_EQ(out[0], input[0]);
    CHECK_EQ(out[2], input[4]);  // every other input frame
}

void TestUpsample48k() {
    AudioResampler r;
    r.Reset(48000);
    const auto input = Ramp(1000);
    std::vector<int16_t> out;
    r.Push(input.data(), 1000, out);
    CHECK_NEAR(out.size() / 2, 1500, 4);
    CHECK_EQ(out[0], input[0]);
}

void TestUpsample44100() {
    AudioResampler r;
    r.Reset(44100);
    const auto input = Ramp(1000);
    std::vector<int16_t> out;
    r.Push(input.data(), 1000, out);
    CHECK_NEAR(out.size() / 2, 1378, 4);
}

// 8,000 Hz is the rate where a chunk of 533 source frames is worth 133
// output frames and the resampler's position can land past the end of the
// chunk. Erasing from there used to corrupt the heap; the frame it dropped
// also showed as a jump in the output.
void TestDownsample8kStaysInsideTheChunk() {
    AudioResampler r;
    r.Reset(8000);
    const int chunk = 533;
    std::vector<int16_t> in(size_t(chunk) * 2);
    std::vector<int16_t> out;
    const int chunks = 200;
    for (int c = 0; c < chunks; ++c) {
        for (int i = 0; i < chunk; ++i) {
            const int value = (c * chunk + i) % 30000;
            in[size_t(i) * 2] = int16_t(value);
            in[size_t(i) * 2 + 1] = int16_t(value);
        }
        r.Push(in.data(), chunk, out);
    }
    CHECK_NEAR(out.size() / 2, (chunks * chunk) * 8000 / 32040, 4);
    int worst = 0;
    for (size_t i = 2; i < out.size(); i += 2) {
        const int step = (out[i] - out[i - 2] + 30000) % 30000;
        if (step > worst) worst = step;
    }
    CHECK_EQ(worst <= 5, true);  // one output frame is four source frames
}

// The trim that keeps the output queue bounded has to move in tiny steps: at
// 32,040 Hz a 6 ms buffer is 0.2 % of a second of audio, so counting the queue
// in whole buffers made the trim swing two percent per buffer and the pitch
// with it. This plays one minute of the 32,040.5 Hz DSP stream at 60.0988 fps
// into a 32,040 Hz card and watches both the trim and the queue.
void TestRateControlHoldsSteadyTrim() {
    AudioRateControl control;
    control.Reset(200, 32040.0);  // 6 ms output buffers
    double queued = 400.0;        // frames in the card, target is two buffers
    double lastTrim = 0.0, worstStep = 0.0, lo = 1.0, hi = 1.0;
    int minSample = 1 << 30, maxSample = 0;
    for (int frame = 0; frame < 3600; ++frame) {
        queued -= 32040.0 / 60.0988;  // the card played one frame's worth
        const int sample = int(queued);  // what the frontend measures per frame
        const double trim = control.Step(sample);
        queued += 533.125 / trim;  // the DSP handed over one frame's worth
        if (frame > 600) {  // the queue starts empty, so skip the start-up
            if (lastTrim > 0.0) {
                const double step = std::abs(trim - lastTrim);
                if (step > worstStep) worstStep = step;
            }
            lo = std::min(lo, trim);
            hi = std::max(hi, trim);
            if (sample < minSample) minSample = sample;
            if (sample > maxSample) maxSample = sample;
        }
        lastTrim = trim;
    }
    CHECK_NEAR(worstStep * 1e6, 0, 200);   // <= 0.02 % per frame (the old code: 2 %)
    CHECK_NEAR((hi - 1.0) * 1e6, 9, 40);   // 32,040.5 Hz on a 32,040 Hz card: 9 ppm
    CHECK_NEAR((1.0 - lo) * 1e6, 0, 40);
    CHECK_NEAR(minSample, 400, 40);        // the queue sits on its 2-buffer target
    CHECK_NEAR(maxSample, 400, 40);
}

// One 6 ms buffer appearing in the queue is 0.31 % of a second: the old rule
// answered it with a two percent pitch jump on the spot. The trim has to creep
// up to that value instead.
void TestRateControlBufferStepIsSmall() {
    AudioRateControl control;
    control.Reset(200, 32040.0);
    double trim = 1.0;
    for (int i = 0; i < 600; ++i) trim = control.Step(400);  // sitting on target
    const double first = control.Step(600);                 // one buffer shows up
    CHECK_NEAR((first - trim) * 1e6, 157, 40);              // a twentieth of the target
    for (int i = 0; i < 600; ++i) trim = control.Step(600);
    CHECK_NEAR((trim - 1.0) * 1e6, 3125, 100);              // 200 frames / 32,040 Hz / 2 s
}

// A queue that stays far from the target has to pull the trim to the clamp and
// no further: 0.5 % is about 8.6 cents, the most that goes unnoticed.
void TestRateControlClampsTrim() {
    AudioRateControl control;
    control.Reset(200, 32040.0);
    double trim = 1.0;
    for (int i = 0; i < 1200; ++i) trim = control.Step(8000);
    CHECK_NEAR(trim * 1e6, 1005000, 20);
    for (int i = 0; i < 1200; ++i) trim = control.Step(0);
    CHECK_NEAR(trim * 1e6, 995000, 20);
    CHECK_EQ(control.Trim(), trim);
}

// A timeline jump (state load, the burst a fast-forward frame hands over)
// throws the queued samples away; the resampler must not keep the frame it was
// holding from the old timeline, or the next Push splices two moments and
// clicks. Reset is what DropQueued uses, so pin that it clears the pending
// sample and the phase.
void TestResetDropsPendingSamples() {
    AudioResampler r;
    r.Reset(AudioResampler::kSourceRate);
    const auto before = Ramp(50, 20000);
    std::vector<int16_t> out;
    r.Push(before.data(), 50, out);
    CHECK_EQ(out.size() / 2, 49);  // the last frame of the old timeline is pending

    r.Reset(AudioResampler::kSourceRate);
    out.clear();
    const auto after = Ramp(50, 0);
    r.Push(after.data(), 50, out);
    CHECK_EQ(out.size() / 2, 49);
    CHECK_EQ(out[0], 0);  // no sample of the old timeline survives the Reset
    CHECK_EQ(out[2], 1);
}

void TestVolume() {
    AudioResampler r;
    r.Reset(AudioResampler::kSourceRate);
    r.SetVolume(0);
    const auto input = Ramp(100);
    std::vector<int16_t> out;
    r.Push(input.data(), 100, out);
    for (int16_t sample : out) CHECK_EQ(sample, 0);

    r.Reset(AudioResampler::kSourceRate);
    r.SetVolume(200);
    out.clear();
    r.Push(input.data(), 100, out);
    CHECK_EQ(out[0], 0);
    CHECK_EQ(out[2], 2);  // frame 1 doubled
    CHECK_EQ(out[4], 4);
}

}  // namespace

int main() {
    TestPassThroughAtSourceRate();
    TestChunkBoundaryKeepsPhase();
    TestDownsample16k();
    TestUpsample48k();
    TestUpsample44100();
    TestDownsample8kStaysInsideTheChunk();
    TestRateControlHoldsSteadyTrim();
    TestRateControlBufferStepIsSmall();
    TestRateControlClampsTrim();
    TestResetDropsPendingSamples();
    TestVolume();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
