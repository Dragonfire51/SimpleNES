#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <memory>
#include <string>

#include "about.h"
#include "snes_core.h"
#include "version.h"
#include "video_backend.h"
#include "video_gdi.h"
#include "video_opengl.h"

namespace {

enum MenuID : UINT_PTR {
    ID_FILE_EXIT = 1001,
    ID_HELP_ABOUT = 3001,
    ID_VIDEO_GDI = 2001,
    ID_VIDEO_OGL = 2002,
    ID_VIDEO_DDRAW = 2003,
    ID_VIDEO_D3D = 2004,
    ID_VIDEO_VK = 2005,
};

std::unique_ptr<IVideoBackend> g_video;
HWND g_hwnd = nullptr;

void UpdateTitle() {
    const std::string name = g_video ? g_video->GetName() : "none";
    const std::string title = "SNES Emu " EMU_VERSION " - Backend: " + name;
    SetWindowTextA(g_hwnd, title.c_str());
}

bool SwitchBackend(std::unique_ptr<IVideoBackend> nextBackend) {
    if (!nextBackend) return false;

    if (g_video) {
        g_video->Shutdown();
        g_video.reset();
    }
    if (!nextBackend->Init(g_hwnd, SnesCore::WIDTH, SnesCore::HEIGHT)) {
        UpdateTitle();
        return false;
    }
    g_video = std::move(nextBackend);
    UpdateTitle();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}

HMENU CreateMainMenu() {
    HMENU menubar = CreateMenu();
    HMENU fileMenu = CreatePopupMenu();
    AppendMenuA(fileMenu, MF_STRING, ID_FILE_EXIT, "&Salir");

    HMENU videoMenu = CreatePopupMenu();
    AppendMenuA(videoMenu, MF_STRING | MF_CHECKED, ID_VIDEO_OGL, "&OpenGL");
    AppendMenuA(videoMenu, MF_STRING, ID_VIDEO_GDI, "&GDI (Software)");
    AppendMenuA(videoMenu, MF_STRING | MF_GRAYED, ID_VIDEO_DDRAW, "&DirectDraw (Pendiente)");
    AppendMenuA(videoMenu, MF_STRING | MF_GRAYED, ID_VIDEO_D3D, "Direct3D (Pendiente)");
    AppendMenuA(videoMenu, MF_STRING | MF_GRAYED, ID_VIDEO_VK, "&Vulkan (Pendiente)");

    HMENU helpMenu = CreatePopupMenu();
    AppendMenuA(helpMenu, MF_STRING, ID_HELP_ABOUT, "&Acerca de SNES Emu...");

    AppendMenuA(menubar, MF_POPUP, reinterpret_cast<UINT_PTR>(fileMenu), "&Archivo");
    AppendMenuA(menubar, MF_POPUP, reinterpret_cast<UINT_PTR>(videoMenu), "&Video");
    AppendMenuA(menubar, MF_POPUP, reinterpret_cast<UINT_PTR>(helpMenu), "A&yuda");
    return menubar;
}

void CheckMenuRadio(UINT_PTR id) {
    HMENU menubar = GetMenu(g_hwnd);
    if (!menubar) return;
    // The radio items live in the Video popup; the bar itself does not know
    // their IDs, so CheckMenuRadioItem on the bar would be a no-op.
    HMENU videoMenu = GetSubMenu(menubar, 1);
    if (!videoMenu) return;
    CheckMenuRadioItem(videoMenu, ID_VIDEO_GDI, ID_VIDEO_VK, static_cast<UINT>(id), MF_BYCOMMAND);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            if (g_video) {
                g_video->Resize(LOWORD(lParam), HIWORD(lParam));
            }
            return 0;

        // Both backends repaint every frame, so the background never needs
        // erasing and skipping it removes the grey flash on resize.
        case WM_ERASEBKGND:
            return 1;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_FILE_EXIT:
                    PostQuitMessage(0);
                    break;
                case ID_VIDEO_GDI:
                    if (SwitchBackend(std::make_unique<VideoGDI>())) CheckMenuRadio(ID_VIDEO_GDI);
                    break;
                case ID_VIDEO_OGL:
                    if (SwitchBackend(std::make_unique<VideoOpenGL>())) CheckMenuRadio(ID_VIDEO_OGL);
                    break;
                case ID_HELP_ABOUT: {
                    about::Info info{g_video ? g_video->GetName() : nullptr};
                    about::Show(g_hwnd, info);
                    break;
                }
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

}  // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    WNDCLASSA wc{};
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = "SnesEmuWin32Class";

    if (!RegisterClassA(&wc)) return -1;

    RECT rc{0, 0, SnesCore::WIDTH * 2, SnesCore::HEIGHT * 2};
    const DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&rc, style, TRUE);

    g_hwnd = CreateWindowExA(
        0, wc.lpszClassName, "SNES Emu", style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, CreateMainMenu(), hInstance, nullptr);
    if (!g_hwnd) return -1;

    ShowWindow(g_hwnd, nCmdShow);

    if (!SwitchBackend(std::make_unique<VideoOpenGL>())) {
        if (!SwitchBackend(std::make_unique<VideoGDI>())) {
            MessageBoxA(g_hwnd, "No se pudo inicializar ningun backend de video.",
                        "SNES Emu", MB_ICONERROR | MB_OK);
            DestroyWindow(g_hwnd);
            return -1;
        }
        CheckMenuRadio(ID_VIDEO_GDI);
    }

    SnesCore snes;
    LARGE_INTEGER freq{}, lastTime{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&lastTime);
    const double targetFrameSec = 1.0 / 60.0988;  // NTSC SNES frame rate.

    MSG msg{};
    bool running = true;
    while (running) {
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!running) break;

        QueryPerformanceCounter(&now);
        const double elapsed = static_cast<double>(now.QuadPart - lastTime.QuadPart) / static_cast<double>(freq.QuadPart);
        if (elapsed >= targetFrameSec) {
            lastTime = now;
            snes.RunFrame();
            if (g_video) {
                g_video->Present(snes.GetFramebuffer(), SnesCore::WIDTH, SnesCore::HEIGHT);
            }
        } else {
            Sleep(1);
        }
    }

    if (g_video) {
        g_video->Shutdown();
        g_video.reset();
    }
    return 0;
}
