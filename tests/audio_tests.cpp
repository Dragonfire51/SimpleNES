// Host tests for the 32,040.5 Hz -> output-rate resampler. waveOut itself needs
// Windows; the resampling and volume maths live here and are tested directly.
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
    TestVolume();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
