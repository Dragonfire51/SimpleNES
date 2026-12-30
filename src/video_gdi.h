#pragma once
#include "aero_theme.h"
#include "video_backend.h"

// Software fallback and debugging aid: blits the framebuffer with StretchDIBits.
class VideoGDI final : public IVideoBackend {
    HWND m_hwnd = nullptr;
    BITMAPINFO m_bmi{};
    int m_clientW = 1;
    int m_clientH = 1;
    HDC m_memDc = nullptr;
    HBITMAP m_memBitmap = nullptr;
    HGDIOBJ m_oldBitmap = nullptr;
    int m_memW = 0;
    int m_memH = 0;
    HBRUSH m_black = nullptr;

    bool EnsureBuffer(int width, int height) {
        if (m_memDc && m_memW == width && m_memH == height) return true;
        if (m_memDc) {
            if (m_oldBitmap) SelectObject(m_memDc, m_oldBitmap);
            if (m_memBitmap) DeleteObject(m_memBitmap);
            DeleteDC(m_memDc);
            m_memDc = nullptr;
            m_memBitmap = nullptr;
            m_oldBitmap = nullptr;
        }
        HDC windowDc = GetDC(m_hwnd);
        if (!windowDc) return false;
        m_memDc = CreateCompatibleDC(windowDc);
        m_memBitmap = CreateCompatibleBitmap(windowDc, width, height);
        ReleaseDC(m_hwnd, windowDc);
        if (!m_memDc || !m_memBitmap) {
            if (m_memBitmap) DeleteObject(m_memBitmap);
            if (m_memDc) DeleteDC(m_memDc);
            m_memDc = nullptr;
            m_memBitmap = nullptr;
            return false;
        }
        m_oldBitmap = SelectObject(m_memDc, m_memBitmap);
        m_memW = width;
        m_memH = height;
        return true;
    }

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

        const RECT target = aero::ComputeVideoRect(m_clientW, m_clientH, texWidth, texHeight);
        if (!EnsureBuffer(m_clientW, m_clientH)) return;

        // The brush lives as long as the window: creating and deleting one per
        // frame is GDI churn for nothing.
        if (!m_black) m_black = CreateSolidBrush(RGB(0, 0, 0));
        RECT full{0, 0, m_clientW, m_clientH};
        FillRect(m_memDc, &full, m_black);

        // COLORONCOLOR drops pixels instead of averaging them, so the upscale
        // stays as blocky as the GL_NEAREST path in the OpenGL backend.
        SetStretchBltMode(m_memDc, COLORONCOLOR);
        StretchDIBits(
            m_memDc,
            target.left, target.top, target.right - target.left, target.bottom - target.top,
            0, 0, texWidth, texHeight,
            framebuffer,
            &m_bmi,
            DIB_RGB_COLORS,
            SRCCOPY);

        HDC hdc = GetDC(m_hwnd);
        if (hdc) {
            BitBlt(hdc, 0, 0, m_clientW, m_clientH, m_memDc, 0, 0, SRCCOPY);
            ReleaseDC(m_hwnd, hdc);
        }
    }

    void Resize(int clientWidth, int clientHeight) override {
        m_clientW = clientWidth > 0 ? clientWidth : 1;
        m_clientH = clientHeight > 0 ? clientHeight : 1;
    }

    void Shutdown() override {
        if (m_memDc) {
            if (m_oldBitmap) SelectObject(m_memDc, m_oldBitmap);
            if (m_memBitmap) DeleteObject(m_memBitmap);
            DeleteDC(m_memDc);
        }
        if (m_black) {
            DeleteObject(m_black);
            m_black = nullptr;
        }
        m_memDc = nullptr;
        m_memBitmap = nullptr;
        m_oldBitmap = nullptr;
        m_memW = m_memH = 0;
        m_hwnd = nullptr;
    }

    const char* GetName() const override { return "GDI (Software)"; }
};
