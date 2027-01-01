#pragma once
// The handful of Win32 pieces src/audio_out.h touches, so its waveOut path can
// be exercised on the host. Only the host test build includes this: the real
// Windows build gets the SDK headers.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

using DWORD = std::uint32_t;
using UINT = unsigned int;
using HWND = void*;
using LPSTR = char*;
using DWORD_PTR = std::uintptr_t;
using LPVOID = void*;
using HANDLE = std::thread*;
#define WINAPI
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define MAX_PATH 260

// src/config.h reads the executable's directory for its .ini; the tests only
// need it to compile and return something harmless.
inline DWORD GetModuleFileNameA(HWND, char* buffer, DWORD size) {
    const char* name = "snes_emu.exe";
    DWORD i = 0;
    for (; name[i] && i + 1 < size; ++i) buffer[i] = name[i];
    buffer[i] = 0;
    return i;
}

// Virtual-key codes, for src/config.h. Only the values matter to the tests.
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_NUMPAD0 0x60
#define VK_NUMPAD9 0x69
#define VK_F1 0x70
#define VK_F24 0x87
#define VK_OEM_1 0xBA
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_PERIOD 0xBE

inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline HANDLE GetCurrentThread() { return nullptr; }
inline int SetThreadPriority(HANDLE, int) { return 1; }
inline DWORD WaitForSingleObject(HANDLE handle, DWORD) {
    if (handle && handle->joinable()) handle->join();
    return 0;
}
inline int CloseHandle(HANDLE handle) {
    delete handle;
    return 1;
}
template <typename Proc>
HANDLE CreateThread(LPVOID, size_t, Proc proc, LPVOID param, DWORD, DWORD*) {
    return new std::thread([proc, param] { proc(param); });
}
