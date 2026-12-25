#pragma once
#include <windows.h>

#include <algorithm>

// Frutiger Aero skin shared by the window chrome, the video backends and the
// hand-drawn dialogs: a sky-to-water gradient, glossy glass panels and a few
// soft bubbles. Everything is plain GDI/OpenGL 1.1, so both executables get
// the same look without adding a runtime dependency.
namespace aero {

constexpr COLORREF kSkyTop = RGB(234, 251, 255);
constexpr COLORREF kSkyMid = RGB(154, 227, 247);
constexpr COLORREF kWater = RGB(36, 137, 183);
constexpr COLORREF kLeaf = RGB(129, 219, 167);
constexpr COLORREF kGlass = RGB(244, 255, 255);
constexpr COLORREF kInk = RGB(16, 63, 86);
constexpr COLORREF kInkSoft = RGB(54, 105, 127);
constexpr COLORREF kBezel = RGB(23, 91, 118);
constexpr COLORREF kHighlight = RGB(255, 255, 255);

inline int ClampInt(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

inline COLORREF Mix(COLORREF a, COLORREF b, int amount) {
    const int r = GetRValue(a) + ((GetRValue(b) - GetRValue(a)) * amount) / 255;
    const int g = GetGValue(a) + ((GetGValue(b) - GetGValue(a)) * amount) / 255;
    const int bl = GetBValue(a) + ((GetBValue(b) - GetBValue(a)) * amount) / 255;
    return RGB(ClampInt(r, 0, 255), ClampInt(g, 0, 255), ClampInt(bl, 0, 255));
}

inline void FillGradient(HDC dc, const RECT& rect, COLORREF top, COLORREF bottom, int bands = 64) {
    const int height = rect.bottom - rect.top;
    if (height <= 0) return;
    bands = ClampInt(bands, 1, height);
    for (int i = 0; i < bands; ++i) {
        const int y0 = rect.top + (height * i) / bands;
        const int y1 = rect.top + (height * (i + 1)) / bands;
        if (y1 <= y0) continue;
        HBRUSH brush = CreateSolidBrush(Mix(top, bottom, (i * 255) / std::max(1, bands - 1)));
        RECT band{rect.left, y0, rect.right, y1};
        FillRect(dc, &band, brush);
        DeleteObject(brush);
    }
}

inline void DrawBubble(HDC dc, int cx, int cy, int radius, COLORREF tint) {
    if (radius < 2) return;
    HBRUSH fill = CreateSolidBrush(Mix(kGlass, tint, 70));
    HPEN edge = CreatePen(PS_SOLID, 1, Mix(kHighlight, tint, 85));
    HGDIOBJ oldBrush = SelectObject(dc, fill);
    HGDIOBJ oldPen = SelectObject(dc, edge);
    Ellipse(dc, cx - radius, cy - radius, cx + radius, cy + radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(edge);
    DeleteObject(fill);

    const int highlight = std::max(1, radius / 3);
    HBRUSH shine = CreateSolidBrush(kHighlight);
    HGDIOBJ oldPen2 = SelectObject(dc, GetStockObject(NULL_PEN));
    SelectObject(dc, shine);
    Ellipse(dc, cx - radius / 2 - highlight / 2, cy - radius / 2 - highlight / 2,
            cx - radius / 2 + highlight / 2, cy - radius / 2 + highlight / 2);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen2);
    DeleteObject(shine);
}

inline void PaintBubbles(HDC dc, const RECT& rect) {
    const int w = rect.right - rect.left;
    const int h = rect.bottom - rect.top;
    const int unit = std::max(8, std::min(w, h) / 22);
    struct Bubble { int x; int y; int r; COLORREF tint; };
    const Bubble bubbles[] = {
        {6, 8, 3, kLeaf}, {16, 3, 1, kGlass}, {27, 14, 2, kWater},
        {82, 3, 2, kLeaf}, {72, 19, 4, kGlass}, {93, 10, 1, kWater},
        {4, 77, 4, kWater}, {19, 89, 2, kLeaf}, {8, 105, 1, kGlass},
        {88, 72, 3, kGlass}, {75, 92, 1, kLeaf}, {96, 96, 2, kWater},
        {39, 94, 1, kGlass}, {58, 6, 1, kLeaf}, {47, 103, 2, kGlass},
    };
    const int ox = rect.left;
    const int oy = rect.top;
    const int sx = std::max(1, w / 100);
    const int sy = std::max(1, h / 100);
    for (const Bubble& bubble : bubbles) {
        int x = ox + (bubble.x * sx);
        int y = oy + (bubble.y * sy);
        int r = bubble.r * unit / 8;
        if (!PtInRect(&rect, POINT{x, y})) continue;
        DrawBubble(dc, x, y, std::max(2, r), bubble.tint);
    }
}

inline void PaintBackdrop(HDC dc, const RECT& client) {
    FillGradient(dc, client, kSkyTop, kSkyMid, 56);
    RECT lower{client.left, client.top + (client.bottom - client.top) * 55 / 100, client.right,
               client.bottom};
    FillGradient(dc, lower, kSkyMid, kWater, 48);

    // A soft, pale sun in the upper-right corner.
    const int sunR = std::max(24, int(std::min(client.right - client.left, client.bottom - client.top) / 5));
    const int sunX = client.right - sunR / 2 - 8;
    const int sunY = client.top + sunR / 2 + 4;
    for (int i = 5; i >= 1; --i) {
        HBRUSH glow = CreateSolidBrush(Mix(kGlass, RGB(255, 249, 203), 80 - i * 10));
        HGDIOBJ old = SelectObject(dc, glow);
        SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, sunX - (sunR * i) / 4, sunY - (sunR * i) / 4,
                sunX + (sunR * i) / 4, sunY + (sunR * i) / 4);
        SelectObject(dc, old);
        DeleteObject(glow);
    }
    PaintBubbles(dc, client);
}

inline RECT ComputeVideoRect(int width, int height, int texWidth = 256, int texHeight = 224) {
    RECT target{0, 0, width > 0 ? width : 1, height > 0 ? height : 1};
    if (width <= 0 || height <= 0 || texWidth <= 0 || texHeight <= 0) return target;
    const double scale = std::min(double(width) / double(texWidth),
                                  double(height) / double(texHeight));
    const int w = std::max(1, int(double(texWidth) * scale));
    const int h = std::max(1, int(double(texHeight) * scale));
    target.left = (width - w) / 2;
    target.top = (height - h) / 2;
    target.right = target.left + w;
    target.bottom = target.top + h;
    return target;
}

inline void PaintGlassPanel(HDC dc, const RECT& rect, COLORREF fill, int radius = 16) {
    HBRUSH shadowBrush = CreateSolidBrush(RGB(18, 75, 99));
    RECT shadow = rect;
    OffsetRect(&shadow, 3, 4);
    FillRect(dc, &shadow, shadowBrush);
    DeleteObject(shadowBrush);

    HBRUSH brush = CreateSolidBrush(fill);
    HPEN edge = CreatePen(PS_SOLID, 2, kHighlight);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, edge);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(edge);
    DeleteObject(brush);

    HBRUSH shine = CreateSolidBrush(Mix(fill, kHighlight, 210));
    RECT top{rect.left + 4, rect.top + 3, rect.right - 4, rect.top + 6};
    FillRect(dc, &top, shine);
    DeleteObject(shine);
}

inline HFONT ButtonFont() {
    static HFONT font = CreateFontA(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    return font;
}

inline void PaintButton(HDC dc, const RECT& rect, const char* text, bool hot, bool pressed,
                        bool isDefault) {
    RECT r = rect;
    if (pressed) OffsetRect(&r, 1, 1);

    HBRUSH shadow = CreateSolidBrush(RGB(18, 75, 99));
    RECT sh = r;
    OffsetRect(&sh, 2, 2);
    FillRect(dc, &sh, shadow);
    DeleteObject(shadow);

    FillGradient(dc, r, hot ? RGB(193, 255, 220) : RGB(247, 255, 255),
                 hot ? RGB(83, 193, 191) : RGB(143, 218, 227), 18);

    HBRUSH glass = CreateSolidBrush(Mix(kHighlight, kLeaf, 65));
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    HPEN edge = CreatePen(PS_SOLID, 2, isDefault ? kBezel : Mix(kBezel, kHighlight, 70));
    HGDIOBJ oldPen = SelectObject(dc, edge);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 9, 9);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(edge);
    DeleteObject(glass);

    RECT shine{r.left + 3, r.top + 3, r.right - 3, r.top + 7};
    HBRUSH highlight = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &shine, highlight);
    DeleteObject(highlight);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, kInk);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, ButtonFont()));
    DrawTextA(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

inline HFONT CaptionFont() {
    static HFONT font = CreateFontA(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    return font;
}

inline void PaintCaptionButton(HDC dc, const RECT& rect, int kind, bool hot, bool active) {
    (void)active;
    if (kind == 2) {
        FillGradient(dc, rect, hot ? RGB(245, 143, 132) : RGB(212, 105, 103),
                     hot ? RGB(190, 45, 56) : RGB(139, 42, 54), 12);
    } else {
        FillGradient(dc, rect, hot ? RGB(157, 226, 247) : RGB(102, 180, 214),
                     hot ? RGB(62, 156, 194) : RGB(34, 105, 149), 12);
    }
    HBRUSH gloss = CreateSolidBrush(RGB(255, 255, 255));
    RECT shine{rect.left + 2, rect.top + 2, rect.right - 2, rect.top + 4};
    FillRect(dc, &shine, gloss);
    DeleteObject(gloss);

    HPEN pen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HGDIOBJ old = SelectObject(dc, pen);
    const int cx = (rect.left + rect.right) / 2;
    const int cy = (rect.top + rect.bottom) / 2;
    if (kind == 0) {
        MoveToEx(dc, cx - 5, cy + 4, nullptr);
        LineTo(dc, cx + 5, cy + 4);
    } else if (kind == 1) {
        Rectangle(dc, cx - 5, cy - 5, cx + 5, cy + 4);
    } else {
        MoveToEx(dc, cx - 4, cy - 4, nullptr);
        LineTo(dc, cx + 4, cy + 4);
        MoveToEx(dc, cx + 4, cy - 4, nullptr);
        LineTo(dc, cx - 4, cy + 4);
    }
    SelectObject(dc, old);
    DeleteObject(pen);
}

inline HFONT BodyFont() {
    static HFONT font = CreateFontA(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    return font;
}


}  // namespace aero
