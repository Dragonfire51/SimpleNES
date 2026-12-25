#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#endif

// Linear-interpolation resampler from the DSP's fixed 32,040.5 Hz to the rate
// the sound card was opened with. It keeps one pending frame between calls so
// chunk boundaries do not reset the phase (that would click every 532 frames).
class AudioResampler {
public:
    // 24,607,104 / 768 = 32,040.5 Hz, rounded to an integer so a card
    // opened at this rate resamples one-to-one.
    static constexpr int kSourceRate = 32040;

    void Reset(int outputRate) {
        m_outputRate = outputRate > 0 ? outputRate : kSourceRate;
        m_step = double(kSourceRate) / double(m_outputRate);
        m_correction = 1.0;
        m_pos = 0.0;
        m_pending.clear();
    }

    void SetVolume(int percent) { m_volume = std::clamp(percent, 0, 200); }

    // Small feedback from the output queue: consume the 32,040 Hz source slightly
    // faster when the card is behind, slower when it is starving. Keeps latency
    // bounded without an audio thread or a pitch jump.
    void SetCorrection(double factor) {
        m_correction = std::clamp(factor, 0.95, 1.05);
        m_step = (double(kSourceRate) / double(m_outputRate)) * m_correction;
    }

    int OutputRate() const { return m_outputRate; }

    // in/out are interleaved stereo. Appends the resampled frames to out.
    void Push(const int16_t* in, int frames, std::vector<int16_t>& out) {
        if (frames <= 0) return;
        m_pending.insert(m_pending.end(), in, in + frames * 2);
        const int available = int(m_pending.size() / 2);
        while (m_pos <= double(available - 2)) {
            const int i = int(m_pos);
            const double frac = m_pos - double(i);
            const int16_t l0 = m_pending[size_t(i) * 2];
            const int16_t r0 = m_pending[size_t(i) * 2 + 1];
            const int16_t l1 = m_pending[size_t(i + 1) * 2];
            const int16_t r1 = m_pending[size_t(i + 1) * 2 + 1];
            out.push_back(Scale(l0, l1, frac));
            out.push_back(Scale(r0, r1, frac));
            m_pos += m_step;
        }
        const int drop = int(m_pos);
        if (drop > 0) {
            m_pending.erase(m_pending.begin(), m_pending.begin() + drop * 2);
            m_pos -= double(drop);
        }
    }

private:
    int16_t Scale(int16_t a, int16_t b, double frac) const {
        const double value = double(a) + (double(b) - double(a)) * frac;
        const int32_t scaled = int32_t(value * double(m_volume) / 100.0);
        return int16_t(std::clamp<int32_t>(scaled, -32768, 32767));
    }

    int m_outputRate = kSourceRate;
    int m_volume = 100;
    double m_step = 1.0;
    double m_correction = 1.0;
    double m_pos = 0.0;
    std::vector<int16_t> m_pending;
};

#ifdef _WIN32
// waveOut output with six small buffers. A dedicated pump thread polls the
// WHDR_DONE flags (CALLBACK_NULL), so painting or a slow emulated frame cannot
// leave the card without a queued buffer.
class AudioOut {
public:
    ~AudioOut() { Stop(); }

    bool Start(HWND hwnd, int sampleRate, int volume) {
        Stop();
        m_hwnd = hwnd;
        m_volume = std::clamp(volume, 0, 200);
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 2;
        format.nSamplesPerSec = DWORD(sampleRate);
        format.wBitsPerSample = 16;
        format.nBlockAlign = 4;
        format.nAvgBytesPerSec = DWORD(sampleRate) * 4;
        if (waveOutOpen(&m_handle, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) !=
            MMSYSERR_NOERROR) {
            m_handle = nullptr;
            return false;
        }
        m_rate = sampleRate;
        // Six milliseconds per buffer is enough for the pump thread to refill
        // without adding the 60 ms of delay the old 10 ms buffers caused.
        m_bufferFrames = std::clamp(sampleRate / 160, 128, kMaxBufferFrames);
        m_resampler.Reset(sampleRate);
        m_resampler.SetVolume(m_volume);
        m_ringRead = m_ringWrite = m_ringCount = 0;
        for (int i = 0; i < kBuffers; ++i) {
            WAVEHDR& header = m_headers[i];
            std::memset(&header, 0, sizeof header);
            header.lpData = reinterpret_cast<LPSTR>(m_data[i]);
            header.dwBufferLength = DWORD(m_bufferFrames * 4);
            if (waveOutPrepareHeader(m_handle, &header, sizeof header) != MMSYSERR_NOERROR) {
                Stop();
                return false;
            }
            header.dwFlags |= WHDR_DONE;  // Pump fills every buffer before its first write.
        }
        m_active = true;
        Prime(2);
        Pump();
        m_threadRun = true;
        m_thread = CreateThread(nullptr, 0, ThreadProc, this, 0, nullptr);
        return true;
    }

    void Stop() {
        if (!m_handle) return;
        m_threadRun = false;
        if (m_thread) {
            WaitForSingleObject(m_thread, 1000);
            CloseHandle(m_thread);
            m_thread = nullptr;
        }
        m_active = false;
        waveOutReset(m_handle);
        for (int i = 0; i < kBuffers; ++i) {
            if (m_headers[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(m_handle, &m_headers[i], sizeof m_headers[i]);
            }
        }
        waveOutClose(m_handle);
        m_handle = nullptr;
    }

    bool Active() const { return m_active; }
    int SampleRate() const { return m_rate; }

    void SetVolume(int percent) {
        m_volume = std::clamp(percent, 0, 200);
        m_resampler.SetVolume(m_volume);
    }

    void SetSampleRate(int sampleRate) {
        if (sampleRate == m_rate && m_active) return;
        if (m_hwnd) Start(m_hwnd, sampleRate, m_volume);
    }

    // Interleaved stereo frames at the DSP's 32,040.5 Hz.
    void Push(const int16_t* frames, int count) {
        if (!m_active) return;
        const int queued = QueuedFrames();
        // Follow the queue continuously instead of flipping between two
        // one-percent steps. A game running at 59 fps needs about 1.8 % of
        // correction; the old limit left the audio drifting against the video.
        const double target = double(m_bufferFrames) * 2.0;
        const double error = (double(queued) - target) / double(m_bufferFrames);
        m_resampler.SetCorrection(1.0 + std::clamp(error * 0.02, -0.05, 0.05));
        m_scratch.clear();
        m_resampler.Push(frames, count, m_scratch);
        std::lock_guard<std::mutex> lock(m_mutex);
        for (size_t i = 0; i + 1 < m_scratch.size(); i += 2) {
            RingPush(m_scratch[i], m_scratch[i + 1]);
        }
        PumpLocked();
    }

    int QueuedFrames() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return QueuedFramesLocked();
    }

    int QueuedFramesLocked() const {
        int queued = m_ringCount;
        for (int i = 0; i < kBuffers; ++i) {
            if (!(m_headers[i].dwFlags & WHDR_DONE)) queued += m_bufferFrames;
        }
        return queued;
    }

    void Pump() {
        std::lock_guard<std::mutex> lock(m_mutex);
        PumpLocked();
    }

    void PumpLocked() {
        if (!m_active || !m_handle) return;
        bool queued = false;
        for (int i = 0; i < kBuffers; ++i) {
            if (!(m_headers[i].dwFlags & WHDR_DONE)) {
                queued = true;
                break;
            }
        }
        // If the card has nothing left, send the partial ring padded with
        // silence. Waiting for a full buffer would leave a hole until the next
        // emulated frame, which is the audible stutter.
        if (!queued && m_ringCount > 0) {
            int slot = -1;
            for (int i = 0; i < kBuffers; ++i) {
                if (m_headers[i].dwFlags & WHDR_DONE) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0) return;
            WAVEHDR& header = m_headers[slot];
            int16_t* dst = m_data[slot];
            int filled = 0;
            while (filled < m_bufferFrames && m_ringCount > 0) {
                int16_t left = 0, right = 0;
                RingPop(left, right);
                dst[filled * 2] = left;
                dst[filled * 2 + 1] = right;
                ++filled;
            }
            std::memset(dst + filled * 2, 0, size_t(m_bufferFrames - filled) * 4);
            header.dwBufferLength = DWORD(m_bufferFrames * 4);
            header.dwFlags &= ~DWORD(WHDR_DONE);
            if (waveOutWrite(m_handle, &header, sizeof header) != MMSYSERR_NOERROR) {
                header.dwFlags |= WHDR_DONE;
            }
            return;
        }
        while (m_ringCount >= m_bufferFrames) {
            int slot = -1;
            for (int i = 0; i < kBuffers; ++i) {
                if (m_headers[i].dwFlags & WHDR_DONE) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0) break;

            WAVEHDR& header = m_headers[slot];
            int16_t* dst = m_data[slot];
            for (int filled = 0; filled < m_bufferFrames; ++filled) {
                int16_t left = 0, right = 0;
                RingPop(left, right);
                dst[filled * 2] = left;
                dst[filled * 2 + 1] = right;
            }
            header.dwBufferLength = DWORD(m_bufferFrames * 4);
            header.dwFlags &= ~DWORD(WHDR_DONE);
            if (waveOutWrite(m_handle, &header, sizeof header) != MMSYSERR_NOERROR) {
                header.dwFlags |= WHDR_DONE;
            }
        }
    }

private:
    static DWORD WINAPI ThreadProc(LPVOID param) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        AudioOut* self = static_cast<AudioOut*>(param);
        while (self->m_threadRun) {
            self->Pump();
            Sleep(1);
        }
        return 0;
    }

    void Prime(int count) {
        for (int i = 0; i < count && i < kBuffers; ++i) {
            WAVEHDR& header = m_headers[i];
            std::memset(m_data[i], 0, size_t(m_bufferFrames) * 4);
            header.dwBufferLength = DWORD(m_bufferFrames * 4);
            header.dwFlags &= ~DWORD(WHDR_DONE);
            if (waveOutWrite(m_handle, &header, sizeof header) != MMSYSERR_NOERROR) {
                header.dwFlags |= WHDR_DONE;
            }
        }
    }

    static constexpr int kBuffers = 4;
    static constexpr int kMaxBufferFrames = 2048;
    mutable std::mutex m_mutex;
    std::atomic<bool> m_active{false};
    std::atomic<bool> m_threadRun{false};
    HANDLE m_thread = nullptr;
    static constexpr int kRingFrames = 32768;

    void RingPush(int16_t left, int16_t right) {
        if (m_ringCount == kRingFrames) {
            m_ringRead = (m_ringRead + 1) % kRingFrames;
            --m_ringCount;
        }
        m_ringLeft[m_ringWrite] = left;
        m_ringRight[m_ringWrite] = right;
        m_ringWrite = (m_ringWrite + 1) % kRingFrames;
        ++m_ringCount;
    }

    bool RingPop(int16_t& left, int16_t& right) {
        if (!m_ringCount) return false;
        left = m_ringLeft[m_ringRead];
        right = m_ringRight[m_ringRead];
        m_ringRead = (m_ringRead + 1) % kRingFrames;
        --m_ringCount;
        return true;
    }

    HWND m_hwnd = nullptr;
    HWAVEOUT m_handle = nullptr;
    int m_rate = AudioResampler::kSourceRate;
    int m_volume = 100;
    int m_bufferFrames = 1024;
    AudioResampler m_resampler;
    std::vector<int16_t> m_scratch;
    WAVEHDR m_headers[kBuffers] = {};
    int16_t m_data[kBuffers][kMaxBufferFrames * 2] = {};
    int16_t m_ringLeft[kRingFrames] = {};
    int16_t m_ringRight[kRingFrames] = {};
    int m_ringRead = 0;
    int m_ringWrite = 0;
    int m_ringCount = 0;
};
#endif
