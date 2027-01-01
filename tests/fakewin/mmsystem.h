#pragma once
// A waveOut device that does not exist. It accepts or refuses a rate on demand,
// keeps a copy of everything it was handed, and marks a buffer done only once
// its clock has walked past the end of that buffer, which is what the pump
// thread watches for.
#include "windows.h"

#include <mutex>
#include <vector>

using HWAVEOUT = void*;

struct WAVEFORMATEX {
    unsigned short wFormatTag;
    unsigned short nChannels;
    DWORD nSamplesPerSec;
    DWORD nAvgBytesPerSec;
    unsigned short nBlockAlign;
    unsigned short wBitsPerSample;
    unsigned short cbSize;
};

struct WAVEHDR {
    LPSTR lpData;
    DWORD dwBufferLength;
    DWORD dwBytesRecorded;
    DWORD_PTR dwUser;
    DWORD dwFlags;
    DWORD dwLoops;
    WAVEHDR* lpNext;
    DWORD_PTR reserved;
};

struct MMTIME {
    UINT wType;
    union {
        DWORD ms;
        DWORD sample;
        DWORD cb;
        DWORD ticks;
    } u;
};

#define WAVE_FORMAT_PCM 1
#define WAVE_MAPPER ((UINT)-1)
#define CALLBACK_NULL 0
#define TIME_BYTES 4
#define MMSYSERR_NOERROR 0
#define MMSYSERR_NOTSUPPORTED 8
#define WHDR_DONE 0x00000001
#define WHDR_PREPARED 0x00000002

struct FakeWaveDevice {
    int rejectRate = 0;  // the one rate this device will not open; 0 accepts all
    int openRate = 0;
    int openCalls = 0;
    int writes = 0;
    int starvedWrites = 0;      // a buffer handed over with fewer than dwBufferLength frames
    int bufferFrames = 0;
    std::vector<int16_t> stream;  // every frame written, in order
    std::uint64_t writtenBytes = 0;
    std::uint64_t playedBytes = 0;
    double playedFrames = 0.0;  // exact: truncating every slice would make the card run slow
    // One entry per header: the end offset of the write it is playing now. A
    // header is only handed over again once its previous write is done, so an
    // entry has to be replaced, not appended: a stale end offset would mark a
    // buffer done the moment it was written.
    std::vector<std::pair<WAVEHDR*, std::uint64_t>> pending;
    std::mutex mutex;  // waveOutWrite runs on the pump thread, Play on the caller's

    void Reset() {
        rejectRate = 0;
        openRate = 0;
        openCalls = 0;
        writes = 0;
        starvedWrites = 0;
        bufferFrames = 0;
        stream.clear();
        stream.reserve(1 << 21);
        writtenBytes = 0;
        playedBytes = 0;
        playedFrames = 0.0;
        pending.clear();
    }

    // The card's clock, moved by the caller: it can never run past what it was
    // given, and buffers whose end it has passed are done.
    // A real card keeps its own clock: if nothing was queued it plays silence
    // and the clock still moves, which is what turns a starve into an underrun
    // instead of quietly slowing the device down.
    void Play(double frames) {
        std::lock_guard<std::mutex> lock(mutex);
        playedFrames += frames;
        playedBytes = std::uint64_t(playedFrames * 4.0);
        for (auto& entry : pending) {
            if (!(entry.first->dwFlags & WHDR_DONE) && playedBytes >= entry.second) {
                entry.first->dwFlags |= WHDR_DONE;
            }
        }
    }

    int PlayedFrames() {
        std::lock_guard<std::mutex> lock(mutex);
        return int(playedBytes / 4);
    }
};

inline FakeWaveDevice& FakeDevice() {
    static FakeWaveDevice device;
    return device;
}

inline int waveOutOpen(HWAVEOUT* handle, UINT, const WAVEFORMATEX* format, DWORD_PTR, DWORD_PTR, DWORD) {
    FakeWaveDevice& device = FakeDevice();
    ++device.openCalls;
    if (device.rejectRate && int(format->nSamplesPerSec) == device.rejectRate) {
        *handle = nullptr;
        return MMSYSERR_NOTSUPPORTED;
    }
    device.openRate = int(format->nSamplesPerSec);
    device.bufferFrames = 0;
    *handle = &device;
    return MMSYSERR_NOERROR;
}

inline int waveOutPrepareHeader(HWAVEOUT, WAVEHDR* header, UINT) {
    header->dwFlags |= WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

inline int waveOutUnprepareHeader(HWAVEOUT, WAVEHDR* header, UINT) {
    header->dwFlags &= ~DWORD(WHDR_PREPARED);
    return MMSYSERR_NOERROR;
}

inline int waveOutWrite(HWAVEOUT, WAVEHDR* header, UINT) {
    FakeWaveDevice& device = FakeDevice();
    std::lock_guard<std::mutex> lock(device.mutex);
    ++device.writes;
    const int frames = int(header->dwBufferLength / 4);
    if (device.bufferFrames == 0) device.bufferFrames = frames;
    if (frames < device.bufferFrames) ++device.starvedWrites;
    const int16_t* samples = reinterpret_cast<const int16_t*>(header->lpData);
    device.stream.insert(device.stream.end(), samples, samples + frames * 2);
    device.writtenBytes += header->dwBufferLength;
    bool replaced = false;
    for (auto& entry : device.pending) {
        if (entry.first == header) {
            entry.second = device.writtenBytes;
            replaced = true;
        }
    }
    if (!replaced) device.pending.emplace_back(header, device.writtenBytes);
    header->dwFlags &= ~DWORD(WHDR_DONE);
    return MMSYSERR_NOERROR;
}

inline int waveOutGetPosition(HWAVEOUT, MMTIME* time, UINT) {
    std::lock_guard<std::mutex> lock(FakeDevice().mutex);
    time->wType = TIME_BYTES;
    time->u.cb = DWORD(FakeDevice().playedBytes);
    return MMSYSERR_NOERROR;
}

inline int waveOutReset(HWAVEOUT) {
    FakeWaveDevice& device = FakeDevice();
    std::lock_guard<std::mutex> lock(device.mutex);
    for (auto& entry : device.pending) entry.first->dwFlags |= WHDR_DONE;
    device.pending.clear();
    device.playedBytes = device.writtenBytes;
    return MMSYSERR_NOERROR;
}

inline int waveOutClose(HWAVEOUT) { return MMSYSERR_NOERROR; }
