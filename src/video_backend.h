#pragma once
#include <windows.h>

#include <cstdint>

// Framebuffer pixel format is XRGB8888 (0x00RRGGBB). In memory the bytes are
// B, G, R, X, which matches BITMAPINFO with BI_RGB, GL_BGRA and
// DXGI_FORMAT_B8G8R8A8_UNORM, so no per-pixel conversion is ever needed.
class IVideoBackend {
public:
    virtual ~IVideoBackend() = default;

    virtual bool Init(HWND hwnd, int texWidth, int texHeight) = 0;
    virtual void Present(const uint32_t* framebuffer, int texWidth, int texHeight) = 0;
    virtual void Resize(int clientWidth, int clientHeight) = 0;
    virtual void Shutdown() = 0;
    virtual const char* GetName() const = 0;
};
