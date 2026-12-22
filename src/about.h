#pragma once
#include <windows.h>

#include "snes_core.h"
#include "version.h"

// Help > About: a small modal window that reports the build identity, the
// backend currently in use and what changed in this version. It is drawn by
// hand (no .rc file) so the build stays a single compiler invocation.
namespace about {

struct Info {
    const char* backend = nullptr;
    const char* rom = nullptr;
    const char* audio = nullptr;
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

    Append(out, "Win32 SNES emulator skeleton.\r\n"
                "C++17 with no external libraries: Win32 and OpenGL 1.1 only.\r\n\r\n");

    AppendFormat(out, "Active backend : %s\r\n", info.backend ? info.backend : "none");
    Append(out, "Framebuffer    : 256x224 XRGB8888\r\n");
    Append(out, "Refresh rate   : 60.0988 Hz (NTSC)\r\n");
    Append(out, "Built          : " __DATE__ "\r\n");
    AppendFormat(out, "Cartridge      : %s\r\n", info.rom ? info.rom : "none");
    AppendFormat(out, "Audio          : %s\r\n", info.audio ? info.audio : "n/a");
    Append(out, "Config file    : simple_snes.ini (next to the executable)\r\n");
    Append(out, "Saves/states   : same folder (.srm and .slotN.sst)\r\n");
    Append(out, "Roadmap        : ROADMAP.md (CPU, PPU, APU, extra backends)\r\n\r\n");

    char header[64];
    wsprintfA(header, "What's new in %s\r\n", EMU_VERSION);
    Append(out, header);
    for (const version::ChangelogEntry& entry : version::kChangelog) {
        if (lstrcmpA(entry.version, EMU_VERSION) != 0) continue;
        Append(out, " - ");
        Append(out, entry.text);
        Append(out, "\r\n");
    }

    Append(out, "\r\nPending\r\n");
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

    char body[4096];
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

    // Height follows the text: the changelog grows with every release and a
    // fixed window would clip the last lines.
    char body[4096];
    BuildBody(info, body, static_cast<int>(sizeof(body)));

    const int clientWidth = 560;
    HDC screen = GetDC(nullptr);
    HGDIOBJ oldFont = SelectObject(screen, g_bodyFont);
    RECT measured{0, 0, clientWidth - 36, 0};
    DrawTextA(screen, body, -1, &measured, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(screen, oldFont);
    ReleaseDC(nullptr, screen);

    RECT work{};
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
    int clientHeight = 62 + (measured.bottom - measured.top) + 16;
    if (clientHeight > work.bottom - work.top - 32) clientHeight = work.bottom - work.top - 32;

    RECT rc{0, 0, clientWidth, clientHeight};
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&rc, style, FALSE);
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;

    RECT parentRect{};
    GetWindowRect(parent, &parentRect);
    int x = parentRect.left + ((parentRect.right - parentRect.left) - width) / 2;
    int y = parentRect.top + ((parentRect.bottom - parentRect.top) - height) / 2;
    if (x < 8) x = 8;
    if (y < 8) y = 8;

    Info* params = const_cast<Info*>(&info);
    HWND hwnd = CreateWindowExA(WS_EX_DLGMODALFRAME, "SnesEmuAboutClass", "About SNES Emu",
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
