#pragma once
#include "video_backend.h"

// Software fallback and debugging aid: blits the framebuffer with StretchDIBits.
class VideoGDI final : public IVideoBackend {
    HWND m_hwnd = nullptr;
    BITMAPINFO m_bmi{};
    int m_clientW = 1;
    int m_clientH = 1;

public:
    bool Init(HWND hwnd, int texWidth, int texHeight) override {
        m_hwnd = hwnd;

        ZeroMemory(&m_bmi, sizeof(m_bmi));
        m_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        m_bmi.bmiHeader.biWidth = texWidth;
        m_bmi.bmiHeader.biHeight = -texHeight;  // Negative: top-down rows.
        m_bmi.bmiHeader.biPlanes = 1;
        m_bmi.bmiHeader.biBitCount = 32;
        m_bmi.bmiHeader.biCompression = BI_RGB;

        RECT rc{};
        GetClientRect(hwnd, &rc);
        Resize(rc.right - rc.left, rc.bottom - rc.top);
        return true;
    }

    void Present(const uint32_t* framebuffer, int texWidth, int texHeight) override {
        if (!m_hwnd || !framebuffer) return;

        if (texWidth != m_bmi.bmiHeader.biWidth || -texHeight != m_bmi.bmiHeader.biHeight) {
            m_bmi.bmiHeader.biWidth = texWidth;
            m_bmi.bmiHeader.biHeight = -texHeight;
        }

        HDC hdc = GetDC(m_hwnd);
        // COLORONCOLOR drops pixels instead of averaging them, so the upscale
        // stays as blocky as the GL_NEAREST path in the OpenGL backend.
        SetStretchBltMode(hdc, COLORONCOLOR);
        StretchDIBits(
            hdc,
            0, 0, m_clientW, m_clientH,
            0, 0, texWidth, texHeight,
            framebuffer,
            &m_bmi,
            DIB_RGB_COLORS,
            SRCCOPY);
        ReleaseDC(m_hwnd, hdc);
    }

    void Resize(int clientWidth, int clientHeight) override {
        m_clientW = clientWidth > 0 ? clientWidth : 1;
        m_clientH = clientHeight > 0 ? clientHeight : 1;
    }

    void Shutdown() override {
        m_hwnd = nullptr;
    }

    const char* GetName() const override { return "GDI (Software)"; }
};
