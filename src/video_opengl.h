#pragma once
#include <GL/gl.h>

#include <algorithm>
#include <cmath>

#include "aero_theme.h"
#include "video_backend.h"

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

// Hardware path built on the plain OpenGL 1.1 that ships with Windows, so no
// extension loader (GLAD/GLEW) is required.
class VideoOpenGL final : public IVideoBackend {
    HWND m_hwnd = nullptr;
    HDC m_hdc = nullptr;
    HGLRC m_hglrc = nullptr;
    GLuint m_texId = 0;
    int m_texW = 0;
    int m_texH = 0;
    int m_clientW = 1;
    int m_clientH = 1;

    static void SetColor(COLORREF color, float alpha = 1.0f) {
        glColor4f(GetRValue(color) / 255.0f, GetGValue(color) / 255.0f,
                  GetBValue(color) / 255.0f, alpha);
    }

    static void DrawBubbleGL(int cx, int cy, int radius, COLORREF tint) {
        if (radius < 2) return;
        const int segments = 18;
        glBegin(GL_TRIANGLE_FAN);
        SetColor(aero::Mix(aero::kGlass, tint, 70), 0.55f);
        glVertex2f(float(cx), float(cy));
        for (int i = 0; i <= segments; ++i) {
            const double a = (2.0 * 3.14159265358979323846 * i) / segments;
            glVertex2f(float(cx) + float(std::cos(a) * radius),
                       float(cy) + float(std::sin(a) * radius));
        }
        glEnd();

        glBegin(GL_LINE_LOOP);
        SetColor(aero::Mix(aero::kHighlight, tint, 80), 0.85f);
        for (int i = 0; i < segments; ++i) {
            const double a = (2.0 * 3.14159265358979323846 * i) / segments;
            glVertex2f(float(cx) + float(std::cos(a) * radius),
                       float(cy) + float(std::sin(a) * radius));
        }
        glEnd();
    }

    void PaintAeroBackdrop(const aero::Layout& layout) {
        const int w = m_clientW;
        const int h = m_clientH;
        const int mid = h * 55 / 100;

        glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBegin(GL_QUADS);
        SetColor(aero::kSkyTop);
        glVertex2f(0.0f, 0.0f);
        glVertex2f(float(w), 0.0f);
        SetColor(aero::kSkyMid);
        glVertex2f(float(w), float(mid));
        glVertex2f(0.0f, float(mid));
        SetColor(aero::kSkyMid);
        glVertex2f(0.0f, float(mid));
        glVertex2f(float(w), float(mid));
        SetColor(aero::kWater);
        glVertex2f(float(w), float(h));
        glVertex2f(0.0f, float(h));
        glEnd();

        const int unit = std::max(8, std::min(w, h) / 22);
        const int sx = std::max(1, w / 100);
        const int sy = std::max(1, h / 100);
        struct Bubble { int x; int y; int r; COLORREF tint; };
        const Bubble bubbles[] = {
            {6, 8, 3, aero::kLeaf}, {16, 3, 1, aero::kGlass}, {27, 14, 2, aero::kWater},
            {82, 3, 2, aero::kLeaf}, {72, 19, 4, aero::kGlass}, {93, 10, 1, aero::kWater},
            {4, 77, 4, aero::kWater}, {19, 89, 2, aero::kLeaf}, {8, 105, 1, aero::kGlass},
            {88, 72, 3, aero::kGlass}, {75, 92, 1, aero::kLeaf}, {96, 96, 2, aero::kWater},
            {39, 94, 1, aero::kGlass}, {58, 6, 1, aero::kLeaf}, {47, 103, 2, aero::kGlass},
        };
        for (const Bubble& bubble : bubbles) {
            const int x = bubble.x * sx;
            const int y = bubble.y * sy;
            if (x >= w || y >= h) continue;
            DrawBubbleGL(x, y, std::max(2, bubble.r * unit / 8), bubble.tint);
        }

        // Glossy card and the dark well behind the framebuffer.
        glDisable(GL_BLEND);
        glBegin(GL_QUADS);
        SetColor(RGB(18, 75, 99));
        glVertex2f(float(layout.card.left + 3), float(layout.card.top + 4));
        glVertex2f(float(layout.card.right + 3), float(layout.card.top + 4));
        glVertex2f(float(layout.card.right + 3), float(layout.card.bottom + 4));
        glVertex2f(float(layout.card.left + 3), float(layout.card.bottom + 4));

        SetColor(aero::Mix(aero::kGlass, aero::kLeaf, 34));
        glVertex2f(float(layout.card.left), float(layout.card.top));
        glVertex2f(float(layout.card.right), float(layout.card.top));
        glVertex2f(float(layout.card.right), float(layout.card.bottom));
        glVertex2f(float(layout.card.left), float(layout.card.bottom));

        SetColor(RGB(4, 18, 25));
        glVertex2f(float(layout.screen.left), float(layout.screen.top));
        glVertex2f(float(layout.screen.right), float(layout.screen.top));
        glVertex2f(float(layout.screen.right), float(layout.screen.bottom));
        glVertex2f(float(layout.screen.left), float(layout.screen.bottom));

        SetColor(aero::kHighlight);
        glVertex2f(float(layout.card.left + 4), float(layout.card.top + 3));
        glVertex2f(float(layout.card.right - 4), float(layout.card.top + 3));
        glVertex2f(float(layout.card.right - 4), float(layout.card.top + 6));
        glVertex2f(float(layout.card.left + 4), float(layout.card.top + 6));

        SetColor(aero::Mix(aero::kLeaf, aero::kGlass, 80));
        glVertex2f(float(layout.card.left + 5), float(layout.card.bottom - 5));
        glVertex2f(float(layout.card.right - 5), float(layout.card.bottom - 5));
        glVertex2f(float(layout.card.right - 5), float(layout.card.bottom - 2));
        glVertex2f(float(layout.card.left + 5), float(layout.card.bottom - 2));
        glEnd();
    }

public:
    bool Init(HWND hwnd, int texWidth, int texHeight) override {
        m_hwnd = hwnd;
        m_hdc = GetDC(hwnd);
        if (!m_hdc) return false;

        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.iLayerType = PFD_MAIN_PLANE;

        int pf = ChoosePixelFormat(m_hdc, &pfd);
        if (!pf) {
            ReleaseDC(m_hwnd, m_hdc);
            m_hdc = nullptr;
            return false;
        }
        // Windows allows a window's pixel format to be set only once, so reuse
        // the one already installed on this DC when coming back from GDI.
        if (GetPixelFormat(m_hdc) == 0 && !SetPixelFormat(m_hdc, pf, &pfd)) {
            ReleaseDC(m_hwnd, m_hdc);
            m_hdc = nullptr;
            return false;
        }

        m_hglrc = wglCreateContext(m_hdc);
        if (!m_hglrc || !wglMakeCurrent(m_hdc, m_hglrc)) {
            if (m_hglrc) wglDeleteContext(m_hglrc);
            m_hglrc = nullptr;
            ReleaseDC(m_hwnd, m_hdc);
            m_hdc = nullptr;
            return false;
        }

        using SwapIntervalProc = BOOL(WINAPI*)(int);
        auto swapInterval = reinterpret_cast<SwapIntervalProc>(
            reinterpret_cast<uintptr_t>(wglGetProcAddress("wglSwapIntervalEXT")));
        if (swapInterval) {
            swapInterval(0);  // the main loop paces frames; do not also block in SwapBuffers
        }

        glDisable(GL_DEPTH_TEST);
        glEnable(GL_TEXTURE_2D);

        glGenTextures(1, &m_texId);
        glBindTexture(GL_TEXTURE_2D, m_texId);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        m_texW = texWidth;
        m_texH = texHeight;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, m_texW, m_texH, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);

        RECT rc{};
        GetClientRect(hwnd, &rc);
        Resize(rc.right - rc.left, rc.bottom - rc.top);
        return true;
    }

    void Present(const uint32_t* framebuffer, int texWidth, int texHeight) override {
        if (!m_hglrc || !framebuffer) return;
        wglMakeCurrent(m_hdc, m_hglrc);
        glBindTexture(GL_TEXTURE_2D, m_texId);

        if (texWidth != m_texW || texHeight != m_texH) {
            m_texW = texWidth;
            m_texH = texHeight;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, m_texW, m_texH, 0, GL_BGRA, GL_UNSIGNED_BYTE, framebuffer);
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m_texW, m_texH, GL_BGRA, GL_UNSIGNED_BYTE, framebuffer);
        }

        glViewport(0, 0, m_clientW, m_clientH);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0.0, double(m_clientW), double(m_clientH), 0.0, -1.0, 1.0);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glDisable(GL_DEPTH_TEST);
        glClear(GL_COLOR_BUFFER_BIT);

        const aero::Layout layout = aero::ComputeLayout(m_clientW, m_clientH);
        PaintAeroBackdrop(layout);

        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, m_texId);
        glColor3f(1.0f, 1.0f, 1.0f);
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 0.0f); glVertex2f(float(layout.screen.left), float(layout.screen.top));
        glTexCoord2f(1.0f, 0.0f); glVertex2f(float(layout.screen.right), float(layout.screen.top));
        glTexCoord2f(1.0f, 1.0f); glVertex2f(float(layout.screen.right), float(layout.screen.bottom));
        glTexCoord2f(0.0f, 1.0f); glVertex2f(float(layout.screen.left), float(layout.screen.bottom));
        glEnd();
        glDisable(GL_TEXTURE_2D);

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBegin(GL_LINE_LOOP);
        glLineWidth(2.0f);
        SetColor(aero::kBezel);
        glVertex2f(float(layout.card.left), float(layout.card.top));
        glVertex2f(float(layout.card.right), float(layout.card.top));
        glVertex2f(float(layout.card.right), float(layout.card.bottom));
        glVertex2f(float(layout.card.left), float(layout.card.bottom));
        glEnd();
        glDisable(GL_BLEND);

        SwapBuffers(m_hdc);
    }

    void Resize(int clientWidth, int clientHeight) override {
        m_clientW = clientWidth > 0 ? clientWidth : 1;
        m_clientH = clientHeight > 0 ? clientHeight : 1;
        if (!m_hglrc) return;
        wglMakeCurrent(m_hdc, m_hglrc);
        glViewport(0, 0, m_clientW, m_clientH);
    }

    void Shutdown() override {
        if (m_hglrc) {
            // The context must be current for the texture to be released.
            wglMakeCurrent(m_hdc, m_hglrc);
            if (m_texId) glDeleteTextures(1, &m_texId);
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(m_hglrc);
            m_hglrc = nullptr;
        }
        if (m_hwnd && m_hdc) {
            ReleaseDC(m_hwnd, m_hdc);
            m_hdc = nullptr;
        }
        m_hwnd = nullptr;
        m_texId = 0;
        m_texW = 0;
        m_texH = 0;
    }

    const char* GetName() const override { return "OpenGL"; }
};
