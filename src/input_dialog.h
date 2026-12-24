#pragma once
#include <windows.h>

#include <cstdio>
#include <string>

#include "aero_theme.h"
#include "config.h"

// Per-pad key mapping window (Input > Joy 1 / Joy 2). Editing happens on a
// working copy: Save/OK write the .ini, Cancel throws the copy away and Default
// only resets the rows until one of the save buttons is used.
namespace input_ui {

namespace detail {

constexpr int IDC_SAVE = 4001;
constexpr int IDC_DEFAULT = 4002;
constexpr int IDC_LIST = 4003;
constexpr int IDC_HINT = 4004;

struct State {
    int pad = 0;
    Config* config = nullptr;
    std::string iniPath;
    UINT keys[JB_COUNT] = {};
    int captureRow = -1;
    HWND list = nullptr;
    HWND hint = nullptr;
    bool applied = false;
    bool accepted = false;
};

inline void SetHint(State* st, const char* text) {
    SetWindowTextA(st->hint, text);
}

inline void RefreshList(State* st) {
    const int selected = static_cast<int>(SendMessageA(st->list, LB_GETCURSEL, 0, 0));
    SendMessageA(st->list, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < JB_COUNT; ++i) {
        char row[64];
        std::snprintf(row, sizeof(row), "%-8s %s", Config::ButtonName(i),
                      Config::KeyName(st->keys[i]).c_str());
        SendMessageA(st->list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
    }
    SendMessageA(st->list, LB_SETCURSEL, selected >= 0 ? selected : 0, 0);
}

inline void StartCapture(State* st, int row) {
    if (row < 0 || row >= JB_COUNT) return;
    st->captureRow = row;
    char text[128];
    std::snprintf(text, sizeof(text), "Press a key for %s, or Esc to cancel.", Config::ButtonName(row));
    SetHint(st, text);
    SendMessageA(st->list, LB_SETCURSEL, row, 0);
}

inline void Apply(State* st) {
    for (int i = 0; i < JB_COUNT; ++i) st->config->joyKeys[st->pad][i] = st->keys[i];
    st->applied = true;
}

inline bool HandleListKey(State* st, UINT vk) {
    if (st->captureRow >= 0) {
        if (vk == VK_ESCAPE) {
            st->captureRow = -1;
            SetHint(st, "Select a button and press Enter or double-click to rebind it.");
            return true;
        }
        // Modifier-only presses are almost never what the user meant.
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) return true;
        const int row = st->captureRow;
        const UINT previous = st->keys[row];
        for (int i = 0; i < JB_COUNT; ++i) {
            if (i != row && st->keys[i] == vk) st->keys[i] = previous;
        }
        st->keys[row] = vk;
        st->captureRow = -1;
        RefreshList(st);
        char text[128];
        std::snprintf(text, sizeof(text), "%s is now bound to %s.", Config::ButtonName(row),
                      Config::KeyName(vk).c_str());
        SetHint(st, text);
        return true;
    }

    if (vk == VK_RETURN) {
        StartCapture(st, static_cast<int>(SendMessageA(st->list, LB_GETCURSEL, 0, 0)));
        return true;
    }
    if (vk == VK_ESCAPE) {
        PostMessageA(GetParent(st->list), WM_COMMAND, IDCANCEL, 0);
        return true;
    }
    return false;
}

inline LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<State*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_GETDLGCODE:
            // Keep Enter and Esc for us instead of letting IsDialogMessage turn
            // them into IDOK/IDCANCEL.
            return DLGC_WANTALLKEYS;
        case WM_KEYDOWN:
            if (st && HandleListKey(st, static_cast<UINT>(wParam))) return 0;
            break;
        default:
            break;
    }
    return CallWindowProcA(reinterpret_cast<WNDPROC>(GetPropA(hwnd, "orig")), hwnd, msg, wParam, lParam);
}

inline LRESULT CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<State*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_CREATE: {
            auto* create = reinterpret_cast<CREATESTRUCTA*>(lParam);
            st = static_cast<State*>(create->lpCreateParams);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            HFONT uiFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            st->list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
                                       WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,
                                       14, 14, 412, 236, hwnd,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LIST)),
                                       create->hInstance, nullptr);
            st->hint = CreateWindowExA(0, "STATIC",
                                       "Select a button and press Enter or double-click to rebind it.",
                                       WS_CHILD | WS_VISIBLE, 14, 256, 412, 36, hwnd, nullptr,
                                       create->hInstance, nullptr);

            HFONT monoFont = CreateFontA(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                         FIXED_PITCH | FF_MODERN, "Consolas");
            SendMessageA(st->list, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont), TRUE);
            SendMessageA(st->hint, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);

            struct ButtonSpec {
                const char* text;
                int id;
                int x;
                DWORD style;
            };
            const ButtonSpec buttons[] = {
                {"Default", IDC_DEFAULT, 14, BS_OWNERDRAW},
                {"Save", IDC_SAVE, 134, BS_OWNERDRAW},
                {"OK", IDOK, 234, BS_OWNERDRAW},
                {"Cancel", IDCANCEL, 334, BS_OWNERDRAW},
            };
            for (const ButtonSpec& spec : buttons) {
                HWND button = CreateWindowExA(0, "BUTTON", spec.text,
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | spec.style, spec.x,
                                              300, 92, 30, hwnd,
                                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(spec.id)),
                                              create->hInstance, nullptr);
                SendMessageA(button, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);
            }

            RefreshList(st);
            SetWindowLongPtrA(st->list, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            SetPropA(st->list, "orig",
                     reinterpret_cast<HANDLE>(SetWindowLongPtrA(
                         st->list, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ListProc))));
            return 0;
        }

        case WM_COMMAND:
            if (!st) break;
            switch (LOWORD(wParam)) {
                case IDC_SAVE:
                    Apply(st);
                    if (!st->config->Save(st->iniPath)) {
                        SetHint(st, "Could not write simple_snes.ini.");
                    } else {
                        SetHint(st, "Settings saved to simple_snes.ini.");
                    }
                    return 0;
                case IDOK:
                    Apply(st);
                    st->config->Save(st->iniPath);
                    st->accepted = true;
                    DestroyWindow(hwnd);
                    return 0;
                case IDCANCEL:
                    DestroyWindow(hwnd);
                    return 0;
                case IDC_DEFAULT:
                    st->config->SetJoyDefaults(st->pad);
                    for (int i = 0; i < JB_COUNT; ++i) st->keys[i] = st->config->joyKeys[st->pad][i];
                    RefreshList(st);
                    SetHint(st, "Default bindings restored. Use Save or OK to keep them.");
                    return 0;
                case IDC_LIST:
                    if (HIWORD(wParam) == LBN_DBLCLK) {
                        StartCapture(st, static_cast<int>(SendMessageA(st->list, LB_GETCURSEL, 0, 0)));
                        return 0;
                    }
                    break;
                default:
                    break;
            }
            break;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT client{};
            GetClientRect(hwnd, &client);
            aero::PaintBackdrop(dc, client);
            RECT panel{8, 8, client.right - 8, client.bottom - 8};
            aero::PaintGlassPanel(dc, panel, RGB(246, 255, 255), 14);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, aero::kInkSoft);
            static HBRUSH panel = CreateSolidBrush(RGB(246, 255, 255));
            return reinterpret_cast<LRESULT>(panel);
        }

        case WM_CTLCOLORLISTBOX: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkColor(dc, RGB(250, 255, 255));
            SetTextColor(dc, aero::kInk);
            static HBRUSH list = CreateSolidBrush(RGB(250, 255, 255));
            return reinterpret_cast<LRESULT>(list);
        }

        case WM_DRAWITEM: {
            auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (!item) break;
            const UINT id = item->CtlID;
            const char* text = id == IDC_DEFAULT ? "Default"
                               : id == IDC_SAVE  ? "Save"
                               : id == IDOK      ? "OK"
                               : id == IDCANCEL  ? "Cancel"
                                                 : nullptr;
            if (!text) break;
            aero::PaintButton(item->hDC, item->rcItem, text,
                              (item->itemState & ODS_SELECTED) != 0,
                              (item->itemState & ODS_SELECTED) != 0,
                              id == IDOK);
            return TRUE;
        }

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        default:
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

}  // namespace detail

// Returns true when the bindings were applied (Save or OK), so the caller can
// refresh whatever shows them.
inline bool Show(HWND parent, int pad, Config& config, const std::string& iniPath) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSA wc{};
        wc.lpfnWndProc = detail::DialogProc;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = "SnesEmuInputClass";
        registered = RegisterClassA(&wc) != 0;
        if (!registered) return false;
    }

    detail::State st;
    st.pad = pad;
    st.config = &config;
    st.iniPath = iniPath;
    for (int i = 0; i < JB_COUNT; ++i) st.keys[i] = config.joyKeys[pad][i];

    RECT rc{0, 0, 440, 360};
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&rc, style, FALSE);

    RECT parentRect{};
    GetWindowRect(parent, &parentRect);
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    const int x = parentRect.left + ((parentRect.right - parentRect.left) - width) / 2;
    const int y = parentRect.top + ((parentRect.bottom - parentRect.top) - height) / 2;

    char title[64];
    std::snprintf(title, sizeof(title), "Input - Joy %d", pad + 1);

    HWND hwnd = CreateWindowExA(WS_EX_DLGMODALFRAME, "SnesEmuInputClass", title, style, x, y, width,
                                height, parent, nullptr, GetModuleHandleA(nullptr), &st);
    if (!hwnd) return false;

    EnableWindow(parent, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(st.list);

    MSG msg{};
    bool quit = false;
    while (IsWindow(hwnd) && GetMessageA(&msg, nullptr, 0, 0) > 0) {
        // While capturing a key, bypass the dialog handling so Esc reaches the
        // list instead of closing the window.
        if (st.captureRow < 0 && IsDialogMessageA(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (msg.message == WM_QUIT) {
        PostQuitMessage(static_cast<int>(msg.wParam));
        quit = true;
    }

    EnableWindow(parent, TRUE);
    if (!quit) SetActiveWindow(parent);
    return st.applied;
}

}  // namespace input_ui
