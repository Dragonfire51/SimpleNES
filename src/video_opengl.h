#pragma once
#include <GL/gl.h>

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
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        const RECT target = aero::ComputeVideoRect(m_clientW, m_clientH, texWidth, texHeight);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, m_texId);
        glColor3f(1.0f, 1.0f, 1.0f);
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 0.0f); glVertex2f(float(target.left), float(target.top));
        glTexCoord2f(1.0f, 0.0f); glVertex2f(float(target.right), float(target.top));
        glTexCoord2f(1.0f, 1.0f); glVertex2f(float(target.right), float(target.bottom));
        glTexCoord2f(0.0f, 1.0f); glVertex2f(float(target.left), float(target.bottom));
        glEnd();
        glDisable(GL_TEXTURE_2D);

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
