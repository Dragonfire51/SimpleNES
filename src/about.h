#pragma once
#include <windows.h>

#include "snes_core.h"
#include "version.h"

// Help > About: a small modal window that reports the build identity, the
// backend currently in use and what changed in this version. It is drawn by
// hand (no .rc file) so the build stays a single compiler invocation.
namespace about {

struct Info {
    const char* backend;
};

inline HFONT g_headerFont = nullptr;
inline HFONT g_bodyFont = nullptr;

inline void Append(char* out, const char* text) {
    lstrcatA(out, text);
}

inline void AppendFormat(char* out, const char* fmt, const char* arg) {
    char line[512];
    wsprintfA(line, fmt, arg);
    lstrcatA(out, line);
}

inline void BuildBody(const Info& info, char* out, int capacity) {
    out[0] = '\0';

    Append(out, "Esqueleto de emulador de SNES para Win32.\r\n"
                "C++17 sin dependencias externas: solo Win32 y OpenGL 1.1.\r\n\r\n");

    AppendFormat(out, "Backend activo : %s\r\n", info.backend ? info.backend : "ninguno");
    Append(out, "Framebuffer    : 256x224 XRGB8888\r\n");
    Append(out, "Refresco       : 60.0988 Hz (NTSC)\r\n");
    Append(out, "Compilado      : " __DATE__ "\r\n\r\n");

    char header[64];
    wsprintfA(header, "Novedades de %s\r\n", EMU_VERSION);
    Append(out, header);
    for (const version::ChangelogEntry& entry : version::kChangelog) {
        if (lstrcmpA(entry.version, EMU_VERSION) != 0) continue;
        Append(out, " - ");
        Append(out, entry.text);
        Append(out, "\r\n");
    }

    Append(out, "\r\nPendiente\r\n");
    for (const char* pending : version::kPending) {
        Append(out, " - ");
        Append(out, pending);
        Append(out, "\r\n");
    }

    (void)capacity;
}

inline void Paint(HDC dc, const RECT& client, const Info& info) {
    RECT area = client;
    HBRUSH background = GetSysColorBrush(COLOR_WINDOW);
    FillRect(dc, &area, background);
    SetBkMode(dc, TRANSPARENT);

    char title[128];
    wsprintfA(title, "SNES Emu %s \"%s\"", EMU_VERSION, EMU_CODENAME);

    SetRect(&area, 18, 14, client.right - 18, 48);
    SelectObject(dc, g_headerFont);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    DrawTextA(dc, title, -1, &area, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

    HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DSHADOW));
    HGDIOBJ oldPen = SelectObject(dc, pen);
    MoveToEx(dc, 18, 52, nullptr);
    LineTo(dc, client.right - 18, 52);
    SelectObject(dc, oldPen);
    DeleteObject(pen);

    char body[2048];
    BuildBody(info, body, static_cast<int>(sizeof(body)));

    SetRect(&area, 18, 62, client.right - 18, client.bottom - 14);
    SelectObject(dc, g_bodyFont);
    DrawTextA(dc, body, -1, &area, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
}

inline LRESULT CALLBACK AboutProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* info = reinterpret_cast<Info*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_CREATE: {
            auto* create = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT client{};
            GetClientRect(hwnd, &client);
            if (info) Paint(dc, client, *info);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE) SetFocus(hwnd);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        // IsDialogMessage turns Esc into IDCANCEL; handled here as a belt and
        // braces in case the message loop ever goes back to dialog semantics.
        case WM_COMMAND:
            if (LOWORD(wParam) == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

inline void Show(HWND parent, const Info& info) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSA wc{};
        wc.lpfnWndProc = AboutProc;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        wc.lpszClassName = "SnesEmuAboutClass";
        registered = RegisterClassA(&wc) != 0;
        if (!registered) return;
    }

    g_headerFont = CreateFontA(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    g_bodyFont = CreateFontA(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");

    RECT rc{0, 0, 470, 500};
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&rc, style, FALSE);
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;

    RECT parentRect{};
    GetWindowRect(parent, &parentRect);
    const int x = parentRect.left + ((parentRect.right - parentRect.left) - width) / 2;
    const int y = parentRect.top + ((parentRect.bottom - parentRect.top) - height) / 2;

    Info* params = const_cast<Info*>(&info);
    HWND hwnd = CreateWindowExA(WS_EX_DLGMODALFRAME, "SnesEmuAboutClass", "Acerca de SNES Emu",
                                style, x, y, width, height, parent, nullptr,
                                GetModuleHandleA(nullptr), params);
    if (!hwnd) {
        DeleteObject(g_headerFont);
        DeleteObject(g_bodyFont);
        g_headerFont = g_bodyFont = nullptr;
        return;
    }

    EnableWindow(parent, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    MSG msg{};
    bool quit = false;
    // Plain dispatch: the window has no child controls, and IsDialogMessage
    // would swallow VK_ESCAPE into a WM_COMMAND/IDCANCEL nobody asked for.
    while (IsWindow(hwnd) && GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (msg.message == WM_QUIT) {
        PostQuitMessage(static_cast<int>(msg.wParam));
        quit = true;
    }

    EnableWindow(parent, TRUE);
    if (!quit) SetActiveWindow(parent);

    DeleteObject(g_headerFont);
    DeleteObject(g_bodyFont);
    g_headerFont = g_bodyFont = nullptr;
}

}  // namespace about
