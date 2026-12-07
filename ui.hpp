#pragma once

#include "sprite.hpp"
#include "localization.hpp"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>

#include <algorithm>
#include <cwchar>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace ui {

constexpr COLORREF color(unsigned rgb) {
    return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}

struct Theme {
    bool dark;
    COLORREF header, panel, surface, hover, divider;
    COLORREF ink, muted, disabled, accent, accentBg, secondaryAccent, secondaryBg;
    COLORREF stage, listBg, dots, shadow, outline;
    Pixel checkerLight, checkerDark;
    bool gradientHeader = false;
    COLORREF headerEnd = 0;
};

inline constexpr Theme lightTheme{
    false,
    color(0xe4d9cb), color(0xf6f1e8), color(0xfffaf3), color(0xf1dfd0), color(0xcbb9a8),
    color(0x342c28), color(0x6a584d), color(0x8c7d70), color(0x964a34), color(0xf4ddce), color(0x426858), color(0xe4ebe2),
    color(0xe6ded1), color(0xeee6da), color(0xc8bcad), color(0xcbbcad), color(0x958272),
    0xf6ebdc, 0xddd0bf,
};

inline constexpr Theme darkTheme{
    true,
    color(0x282623), color(0x222120), color(0x2d2b28), color(0x3c3530), color(0x48423b),
    color(0xf7eee3), color(0xc4b8aa), color(0x8c8176), color(0xf5b381), color(0x49352c), color(0xacd0bb), color(0x293832),
    color(0x191817), color(0x1d1c1b), color(0x32302c), color(0x121110), color(0x74675c),
    0x5e5750, 0x46413c,
};

inline constexpr Theme spriteEditorTheme{
    true,
    color(0x22272b), color(0x292d30), color(0x343b3f), color(0x404a4e), color(0x505c60),
    color(0xf0f2f2), color(0xc0c8cc), color(0x899498), color(0x79c4df), color(0x304650), color(0xd0a6c8), color(0x493d48),
    color(0x1b1e20), color(0x23282b), color(0x343c40), color(0x111416), color(0x929fa3),
    0x626262, 0x484848,
    true, color(0x302a34),
};

inline Theme theme = spriteEditorTheme;

inline void paintCaption(HWND hwnd) {
    const BOOL dark = theme.dark;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &theme.header, sizeof(theme.header));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &theme.ink, sizeof(theme.ink));
    wchar_t kind[32]{}; GetClassNameW(hwnd, kind, static_cast<int>(std::size(kind)));
    if (_wcsicmp(kind, L"#32770") == 0) {
        wchar_t title[512]{}; GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
        SetWindowTextW(hwnd, translate(title).c_str());
        EnumChildWindows(hwnd, [](HWND child, LPARAM) -> BOOL {
            wchar_t name[32]{}; GetClassNameW(child, name, static_cast<int>(std::size(name)));
            if (_wcsicmp(name, L"Static") != 0 && _wcsicmp(name, L"Button") != 0) return TRUE;
            wchar_t text[512]{}; GetWindowTextW(child, text, static_cast<int>(std::size(text)));
            SetWindowTextW(child, translate(text).c_str());
            return TRUE;
        }, 0);
    }
}

struct DialogBrushes {
    HBRUSH panel = CreateSolidBrush(theme.panel);
    HBRUSH surface = CreateSolidBrush(theme.surface);

    ~DialogBrushes() { DeleteObject(panel); DeleteObject(surface); }

    INT_PTR background(HDC dc, bool edit) const {
        SetTextColor(dc, theme.ink);
        SetBkColor(dc, edit ? theme.surface : theme.panel);
        return reinterpret_cast<INT_PTR>(edit ? surface : panel);
    }
};

inline void paintEditFrame(HWND hwnd) {
    const auto dc = GetWindowDC(hwnd);
    if (!dc) return;
    RECT window{}; GetWindowRect(hwnd, &window);
    const int w = window.right - window.left, h = window.bottom - window.top;
    if (w <= 0 || h <= 0) { ReleaseDC(hwnd, dc); return; }
    const auto parent = GetParent(hwnd);
    COLORREF background = theme.panel;
    POINT origin{window.left, window.top}; ScreenToClient(parent, &origin);
    if (const auto parentDc = GetDC(parent)) {
        const auto sampled = GetPixel(parentDc, std::max(0L, origin.x - 1), std::max(0L, origin.y - 1));
        if (sampled != CLR_INVALID) background = sampled;
        ReleaseDC(parent, parentDc);
    }
    COLORREF face = theme.surface;
    if (SendMessageW(parent, WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(hwnd))) face = GetBkColor(dc);
    const COLORREF edge = !IsWindowEnabled(hwnd) ? theme.disabled : (GetFocus() == hwnd ? theme.accent : theme.divider);
    const double radius = std::min<double>(MulDiv(6, GetDpiForWindow(hwnd), 96), std::min(w, h) / 2.0);
    const double thickness = std::max(1.0, MulDiv(1, GetDpiForWindow(hwnd), 96) * 1.0);
    const auto insideRound = [&](double x, double y, double inset) {
        if (x < inset || y < inset || x >= w - inset || y >= h - inset) return false;
        const double r = std::max(0.0, radius - inset);
        const double dx = x - std::clamp(x, inset + r, w - inset - r);
        const double dy = y - std::clamp(y, inset + r, h - inset - r);
        return dx * dx + dy * dy <= r * r;
    };
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        int outer = 0, inner = 0;
        for (int sy = 0; sy < 4; ++sy) for (int sx = 0; sx < 4; ++sx) {
            const double px = x + (sx + 0.5) / 4.0, py = y + (sy + 0.5) / 4.0;
            outer += insideRound(px, py, 0.0);
            inner += insideRound(px, py, thickness);
        }
        const auto channel = [&](int back, int border, int fill) { return (back * (16 - outer) + border * (outer - inner) + fill * inner + 8) / 16; };
        const auto r = channel(GetRValue(background), GetRValue(edge), GetRValue(face));
        const auto g = channel(GetGValue(background), GetGValue(edge), GetGValue(face));
        const auto b = channel(GetBValue(background), GetBValue(edge), GetBValue(face));
        pixels[static_cast<std::size_t>(y) * w + x] = static_cast<std::uint32_t>((r << 16) | (g << 8) | b);
    }
    RECT client{}; GetClientRect(hwnd, &client);
    POINT clientOrigin{0, 0}; ClientToScreen(hwnd, &clientOrigin);
    const int saved = SaveDC(dc);
    const int x = clientOrigin.x - window.left, y = clientOrigin.y - window.top;
    ExcludeClipRect(dc, x, y, x + client.right, y + client.bottom);
    BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(info.bmiHeader); info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h; info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(dc, 0, 0, w, h, 0, 0, 0, h, pixels.data(), &info, DIB_RGB_COLORS);
    if (saved) RestoreDC(dc, saved);
    ReleaseDC(hwnd, dc);
}

inline LRESULT CALLBACK editStyleProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR limits) {
    if (limits && message == WM_GETDLGCODE) return DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTARROWS;
    if (limits && ((message == WM_KEYDOWN && (wParam == VK_UP || wParam == VK_DOWN)) || message == WM_MOUSEWHEEL)) {
        const int minimum = static_cast<int>((limits >> 16) & 0xffff) - 1;
        const int maximum = static_cast<int>(limits & 0xffff);
        wchar_t text[16]{}; GetWindowTextW(hwnd, text, static_cast<int>(std::size(text)));
        wchar_t* end = nullptr; const long current = wcstol(text, &end, 10);
        const int direction = message == WM_MOUSEWHEEL ? GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA : (wParam == VK_UP ? 1 : -1);
        if (direction) {
            const int start = end && end != text && *end == 0 ? static_cast<int>(std::clamp<long>(current, minimum, maximum)) : minimum;
            const int delta = direction * ((GetKeyState(VK_SHIFT) & 0x8000) ? 10 : 1);
            SetWindowTextW(hwnd, std::to_wstring(std::clamp(start + delta, minimum, maximum)).c_str());
            SendMessageW(hwnd, EM_SETSEL, 0, -1);
        }
        return 0;
    }
    if (message == WM_KEYDOWN && wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        SendMessageW(hwnd, EM_SETSEL, 0, -1); return 0;
    }
    if (message == WM_CHAR && wParam == 1) return 0;
    if (message == WM_NCCALCSIZE) {
        const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
        auto* bounds = wParam ? &reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0] : reinterpret_cast<RECT*>(lParam);
        const int padding = std::max(1, MulDiv(2, GetDpiForWindow(hwnd), 96));
        if (bounds->right - bounds->left > padding * 2 && bounds->bottom - bounds->top > padding * 2) InflateRect(bounds, -padding, -padding);
        return result;
    }
    if (message == WM_NCPAINT) {
        paintEditFrame(hwnd); return 0;
    }
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE) {
        const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE);
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, editStyleProc, id);
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

inline void styleEdit(HWND hwnd) {
    if (!hwnd) return;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~static_cast<LONG_PTR>(WS_EX_CLIENTEDGE));
    SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_BORDER);
    SetWindowSubclass(hwnd, editStyleProc, 9901, 0);
    const int margin = MulDiv(8, GetDpiForWindow(hwnd), 96);
    SendMessageW(hwnd, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE);
}

inline void setEditStepLimits(HWND hwnd, int minimum, int maximum) {
    if (hwnd && minimum >= 0 && maximum <= 65535 && maximum >= minimum) {
        SetWindowSubclass(hwnd, editStyleProc, 9901, (static_cast<DWORD_PTR>(minimum + 1) << 16) | static_cast<DWORD_PTR>(maximum));
    }
}

inline void styleDialogEdits(HWND dialog) {
    EnumChildWindows(dialog, [](HWND child, LPARAM) -> BOOL {
        wchar_t name[16]{}; GetClassNameW(child, name, static_cast<int>(std::size(name)));
        if (_wcsicmp(name, L"Edit") == 0) styleEdit(child);
        return TRUE;
    }, 0);
}

inline RECT box(int x, int y, int w, int h) { return {x, y, x + w, y + h}; }
inline int width(RECT rect) { return rect.right - rect.left; }
inline int height(RECT rect) { return rect.bottom - rect.top; }
inline bool inside(RECT rect, POINT point) { return PtInRect(&rect, point) != FALSE; }

inline std::optional<int> readDecimal(HWND dialog, int field, int minimum, int maximum) {
    wchar_t text[12];
    const int length = GetDlgItemTextW(dialog, field, text, std::size(text));
    if (length == 0 || length == static_cast<int>(std::size(text)) - 1) return {};
    int number = 0;
    for (int i = 0; i < length; ++i) {
        if (text[i] < L'0' || text[i] > L'9') return {};
        if (number > maximum / 10) return {};
        number = number * 10 + (text[i] - L'0');
    }
    if (number < minimum || number > maximum) return {};
    return number;
}

struct Painter {
    HDC dc;

    void fill(RECT rect, COLORREF tint) const {
        SetDCBrushColor(dc, tint);
        FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }

    void header(RECT rect) const {
        if (!theme.gradientHeader || width(rect) <= 0 || height(rect) <= 0) {
            fill(rect, theme.header);
            return;
        }
        const auto vertex = [](LONG x, LONG y, COLORREF tint) {
            return TRIVERTEX{x, y, static_cast<COLOR16>(GetRValue(tint) << 8),
                             static_cast<COLOR16>(GetGValue(tint) << 8),
                             static_cast<COLOR16>(GetBValue(tint) << 8), 0xffff};
        };
        TRIVERTEX vertices[] = {vertex(rect.left, rect.top, theme.header),
                                vertex(rect.right, rect.bottom, theme.headerEnd)};
        GRADIENT_RECT gradient{0, 1};
        GradientFill(dc, vertices, 2, &gradient, 1, GRADIENT_FILL_RECT_H);
    }

    void frame(RECT rect, COLORREF tint) const {
        SetDCBrushColor(dc, tint);
        FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }

    void rounded(RECT rect, COLORREF face, COLORREF edge, int diameter) const {
        const auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
        const auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCPenColor(dc, edge);
        SetDCBrushColor(dc, face);
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, diameter, diameter);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
    }

    void rawText(RECT rect, const std::wstring& label, HFONT font, COLORREF tint, UINT flags = DT_LEFT | DT_END_ELLIPSIS) const {
        const auto oldFont = SelectObject(dc, font);
        SetTextColor(dc, tint);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, label.c_str(), static_cast<int>(label.size()), &rect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | flags);
        SelectObject(dc, oldFont);
    }

    void text(RECT rect, const std::wstring& label, HFONT font, COLORREF tint, UINT flags = DT_LEFT | DT_END_ELLIPSIS) const {
        rawText(rect, translate(label), font, tint, flags);
    }
};

inline bool showsButtonFocus(const DRAWITEMSTRUCT& item) {
    return (item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS;
}

inline void drawDialogButton(const DRAWITEMSTRUCT& item, const wchar_t* label, bool primary, COLORREF tint) {
    Painter p{item.hDC};
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const COLORREF background = primary ? tint : (pressed ? theme.hover : theme.surface);
    const COLORREF border = showsButtonFocus(item) ? (primary ? theme.ink : tint) : (primary ? tint : theme.divider);
    const auto font = reinterpret_cast<HFONT>(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
    p.fill(item.rcItem, theme.panel);
    p.rounded(item.rcItem, background, border, 8);
    p.text(item.rcItem, label, font, primary ? theme.surface : theme.ink, DT_CENTER);
}

inline COLORREF swatchColor(Pixel pixel, unsigned background) {
    const unsigned alpha = pixel >> 24;
    const auto mix = [=](unsigned shift) {
        return ((((pixel >> shift) & 255) * alpha) + (background * (255 - alpha)) + 127) / 255;
    };
    return RGB(mix(16), mix(8), mix(0));
}

inline Pixel compositePixel(Pixel pixel, Pixel backdrop) {
    const Pixel alpha = pixel >> 24;
    if (alpha == 0) return backdrop;
    if (alpha == 255) return pixel;
    const auto mix = [=](int shift) {
        return ((((pixel >> shift) & 255) * alpha + ((backdrop >> shift) & 255) * (255 - alpha) + 127) / 255) << shift;
    };
    return mix(16) | mix(8) | mix(0);
}

inline void drawSwatch(Painter p, RECT rect, Pixel pixel) {
    if ((pixel >> 24) == 255) {
        p.fill(rect, color(pixel));
        return;
    }
    const int midX = rect.left + width(rect) / 2;
    const int midY = rect.top + height(rect) / 2;
    p.fill(rect, swatchColor(pixel, 0xab));
    p.fill({rect.left, rect.top, midX, midY}, swatchColor(pixel, 0xe9));
    p.fill({midX, midY, rect.right, rect.bottom}, swatchColor(pixel, 0xe9));
}

inline std::wstring colorName(Pixel pixel) {
    wchar_t value[12];
    if ((pixel >> 24) == 255) swprintf(value, std::size(value), L"#%06X", pixel & 0x00ffffff);
    else swprintf(value, std::size(value), L"#%08X", (pixel << 8) | (pixel >> 24));
    return value;
}

inline void drawPixels(HDC dc, RECT bounds, const Pixel* data) {
    BITMAPINFO bitmap{};
    bitmap.bmiHeader.biSize = sizeof(bitmap.bmiHeader);
    bitmap.bmiHeader.biWidth = width(bounds);
    bitmap.bmiHeader.biHeight = -height(bounds);
    bitmap.bmiHeader.biPlanes = 1;
    bitmap.bmiHeader.biBitCount = 32;
    bitmap.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(dc, bounds.left, bounds.top, width(bounds), height(bounds), 0, 0,
                      0, height(bounds), data, &bitmap, DIB_RGB_COLORS);
}

} // namespace ui
