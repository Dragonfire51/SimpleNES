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

struct Layout {
    RECT client{};
    RECT card{};
    RECT screen{};
};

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

inline Layout ComputeLayout(int width, int height) {
    Layout layout{};
    layout.client = RECT{0, 0, width, height};
    if (width <= 0 || height <= 0) return layout;

    const int inset = ClampInt(std::min(width, height) / 24, 8, 22);
    const int cardW = std::max(1, width - inset * 2);
    const int cardH = std::max(1, height - inset * 2);
    layout.card = RECT{inset, inset, inset + cardW, inset + cardH};

    const int innerPad = std::max(4, inset / 2);
    const int availW = std::max(1, cardW - innerPad * 2);
    const int availH = std::max(1, cardH - innerPad * 2);
    const double scale = std::min(double(availW) / 256.0, double(availH) / 224.0);
    const int screenW = ClampInt(int(256.0 * scale), 1, availW);
    const int screenH = ClampInt(int(224.0 * scale), 1, availH);
    const int x = (width - screenW) / 2;
    const int y = (height - screenH) / 2;
    layout.screen = RECT{x, y, x + screenW, y + screenH};
    return layout;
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

inline void PaintCard(HDC dc, const Layout& layout) {
    // Drop shadow, glass edge, then the dark well that the framebuffer fills.
    RECT shadow = layout.card;
    OffsetRect(&shadow, 3, 4);
    HBRUSH shadowBrush = CreateSolidBrush(RGB(18, 75, 99));
    FillRect(dc, &shadow, shadowBrush);
    DeleteObject(shadowBrush);

    HBRUSH glass = CreateSolidBrush(Mix(kGlass, kLeaf, 34));
    HPEN edge = CreatePen(PS_SOLID, 2, kHighlight);
    HGDIOBJ oldBrush = SelectObject(dc, glass);
    HGDIOBJ oldPen = SelectObject(dc, edge);
    RoundRect(dc, layout.card.left, layout.card.top, layout.card.right, layout.card.bottom, 16, 16);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(edge);
    DeleteObject(glass);

    HBRUSH well = CreateSolidBrush(RGB(4, 18, 25));
    FillRect(dc, &layout.screen, well);
    DeleteObject(well);
}

inline void PaintBezel(HDC dc, const Layout& layout) {
    HPEN dark = CreatePen(PS_SOLID, 2, kBezel);
    HGDIOBJ oldPen = SelectObject(dc, dark);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, layout.card.left, layout.card.top, layout.card.right, layout.card.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(dark);

    // Glossy top-left reflection and a cool rim along the bottom.
    HBRUSH shine = CreateSolidBrush(kHighlight);
    RECT top{layout.card.left + 4, layout.card.top + 3, layout.card.right - 4,
             layout.card.top + 6};
    FillRect(dc, &top, shine);
    DeleteObject(shine);

    HBRUSH rim = CreateSolidBrush(Mix(kLeaf, kGlass, 80));
    RECT bottom{layout.card.left + 5, layout.card.bottom - 5, layout.card.right - 5,
                layout.card.bottom - 2};
    FillRect(dc, &bottom, rim);
    DeleteObject(rim);
}

inline HFONT TitleFont() {
    static HFONT font = CreateFontA(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    return font;
}

inline HFONT BodyFont() {
    static HFONT font = CreateFontA(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    return font;
}

inline void PaintBrand(HDC dc, const RECT& client) {
    RECT text{12, 5, client.right - 12, 22};
    if (text.bottom >= client.bottom) return;
    SetBkMode(dc, TRANSPARENT);
    HFONT old = static_cast<HFONT>(SelectObject(dc, TitleFont()));
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextA(dc, "SimpleNES  \xB7  Aero", -1, &text, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

}  // namespace aero
