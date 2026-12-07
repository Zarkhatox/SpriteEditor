#include "slider_drag.hpp"
#include "color_picker.hpp"
#include "resource.h"
#include "ui.hpp"

#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace {

using namespace ui;

struct Hsv {
    double hue;
    double saturation;
    double value;
};

Hsv toHsv(Pixel pixel, double previousHue = 0) {
    const double r = ((pixel >> 16) & 255) / 255.0;
    const double g = ((pixel >> 8) & 255) / 255.0;
    const double b = (pixel & 255) / 255.0;
    const double high = std::max({r, g, b});
    const double range = high - std::min({r, g, b});
    if (range == 0) return {previousHue, 0, high};
    double hue = 0;
    if (high == r) hue = (g - b) / range;
    else if (high == g) hue = 2 + (b - r) / range;
    else hue = 4 + (r - g) / range;
    if (hue < 0) hue += 6;
    return {hue / 6, range / high, high};
}

Pixel toPixel(Hsv hsv, Pixel alpha = 255) {
    const auto channel = [=](double offset) {
        const double k = std::fmod(offset + hsv.hue * 6, 6);
        const double value = hsv.value * (1 - hsv.saturation * std::clamp(std::min(k, 4 - k), 0.0, 1.0));
        return static_cast<Pixel>(std::lround(value * 255));
    };
    return (alpha << 24) | (channel(5) << 16) | (channel(3) << 8) | channel(1);
}

std::optional<Pixel> parseHex(std::wstring_view text) {
    if (!text.empty() && text.front() == L'#') text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) return {};
    Pixel value = 0;
    for (wchar_t ch : text) {
        if (ch >= L'0' && ch <= L'9') value = (value << 4) | (ch - L'0');
        else if (ch >= L'A' && ch <= L'F') value = (value << 4) | (ch - L'A' + 10);
        else if (ch >= L'a' && ch <= L'f') value = (value << 4) | (ch - L'a' + 10);
        else return {};
    }
    if (text.size() == 6) return 0xff000000 | value;
    return (value >> 8) | (value << 24);
}

enum class Drag { none, saturation, hue, channel };
enum class Mode { rgb, hsv };

constexpr std::array channelFields{ID_COLOR_CHANNEL_ONE, ID_COLOR_CHANNEL_TWO, ID_COLOR_CHANNEL_THREE, ID_COLOR_ALPHA};
constexpr std::array channelLabels{ID_COLOR_LABEL_ONE, ID_COLOR_LABEL_TWO, ID_COLOR_LABEL_THREE};
constexpr std::array rgbShifts{16, 8, 0};
constexpr std::array rowPositions{42, 70, 98, 129};

struct Picker {
    Pixel initial;
    Pixel current;
    ColorTarget target;
    Hsv hsv;
    Mode mode = Mode::rgb;
    Drag drag = Drag::none;
    SliderDrag sliderDrag;
    int draggedChannel = 0;
    bool changingText = false;
    int invalidField = 0;
    double gradientHue = -1;
    int gradientWidth = 0;
    int gradientHeight = 0;
    std::vector<Pixel> gradient;
    std::vector<Pixel> spectrum;
    std::vector<Pixel> band;
    DialogBrushes brushes;

    Picker(Pixel value, ColorTarget target) : initial(value), current(value), target(target), hsv(toHsv(value)) {}
};

RECT layout(HWND hwnd, int x, int y, int w, int h) {
    auto bounds = box(x, y, w, h);
    MapDialogRect(hwnd, &bounds);
    return bounds;
}

RECT field(HWND hwnd) { return layout(hwnd, 13, 11, 194, 100); }
RECT hueBar(HWND hwnd) { return layout(hwnd, 13, 121, 194, 12); }
RECT channelBar(HWND hwnd, int index) { return layout(hwnd, 258, rowPositions[index] + 3, 54, 10); }

int channelMax(Mode mode, int index) {
    if (index == 3 || mode == Mode::rgb) return 255;
    return index == 0 ? 360 : 100;
}

int channelValue(const Picker& picker, int index) {
    if (index == 3) return picker.current >> 24;
    if (picker.mode == Mode::rgb) return (picker.current >> rgbShifts[index]) & 255;
    const std::array hsv{picker.hsv.hue, picker.hsv.saturation, picker.hsv.value};
    return static_cast<int>(std::lround(hsv[index] * channelMax(picker.mode, index)));
}

Hsv withHsvChannel(Hsv hsv, int index, int value) {
    const double level = static_cast<double>(value) / channelMax(Mode::hsv, index);
    const std::array<double*, 3> channels{&hsv.hue, &hsv.saturation, &hsv.value};
    *channels[index] = level;
    return hsv;
}

Pixel withByte(Pixel pixel, int shift, int value) {
    return (pixel & ~(Pixel{255} << shift)) | (static_cast<Pixel>(value) << shift);
}

void setChannel(Picker& picker, int index, int value) {
    if (index == 3) {
        picker.current = withByte(picker.current, 24, value);
    } else if (picker.mode == Mode::rgb) {
        picker.current = withByte(picker.current, rgbShifts[index], value);
        picker.hsv = toHsv(picker.current, picker.hsv.hue);
    } else {
        picker.hsv = withHsvChannel(picker.hsv, index, value);
        picker.current = toPixel(picker.hsv, picker.current >> 24);
    }
}

void syncFields(HWND hwnd, Picker& picker, int editingField = 0) {
    picker.changingText = true;
    if (editingField != ID_COLOR_HEX) SetDlgItemTextW(hwnd, ID_COLOR_HEX, colorName(picker.current).c_str());
    for (int i = 0; i < static_cast<int>(channelFields.size()); ++i) {
        if (channelFields[i] != editingField) SetDlgItemInt(hwnd, channelFields[i], channelValue(picker, i), FALSE);
    }
    picker.changingText = false;
    picker.invalidField = 0;
    InvalidateRect(hwnd, nullptr, FALSE);
}

void setMode(HWND hwnd, Picker& picker, Mode mode) {
    picker.mode = mode;
    for (std::size_t i = 0; i < channelFields.size(); ++i)
        setEditStepLimits(GetDlgItem(hwnd, channelFields[i]), 0, channelMax(mode, static_cast<int>(i)));
    const auto names = mode == Mode::rgb ? std::array{L"Rouge", L"Vert", L"Bleu"} : std::array{L"Teinte", L"Satur.", L"Valeur"};
    for (std::size_t i = 0; i < channelLabels.size(); ++i) SetDlgItemTextW(hwnd, channelLabels[i], translate(names[i]).c_str());
    InvalidateRect(GetDlgItem(hwnd, ID_COLOR_RGB_MODE), nullptr, FALSE);
    InvalidateRect(GetDlgItem(hwnd, ID_COLOR_HSV_MODE), nullptr, FALSE);
    syncFields(hwnd, picker);
}

void sample(HWND hwnd, Picker& picker, POINT point) {
    const auto position = [](LONG n, LONG begin, LONG end) {
        return std::clamp(static_cast<double>(n - begin) / std::max(1L, end - begin - 1), 0.0, 1.0);
    };
    if (picker.drag == Drag::channel) {
        const auto bounds = channelBar(hwnd, picker.draggedChannel);
        const int maximum = channelMax(picker.mode, picker.draggedChannel);
        const int absolute = static_cast<int>(std::lround(position(point.x, bounds.left, bounds.right) * maximum));
        const int value = picker.sliderDrag.move(point.x, channelValue(picker, picker.draggedChannel), absolute, 0, maximum,
                                                std::max(1, width(bounds) - 1), (GetKeyState(VK_SHIFT) & 0x8000) != 0);
        setChannel(picker, picker.draggedChannel, value);
    } else if (picker.drag == Drag::hue) {
        const auto bounds = hueBar(hwnd);
        const bool fine = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const int absolute = static_cast<int>(std::lround(position(point.x, bounds.left, bounds.right) * 360));
        const int value = picker.sliderDrag.move(point.x, static_cast<int>(std::lround(picker.hsv.hue * 360)), absolute,
                                                 0, 360, std::max(1, width(bounds) - 1), fine);
        picker.hsv.hue = value / 360.0;
    } else {
        const auto bounds = field(hwnd);
        picker.hsv.saturation = position(point.x, bounds.left, bounds.right);
        picker.hsv.value = 1 - position(point.y, bounds.top, bounds.bottom);
    }
    if (picker.drag != Drag::channel) picker.current = toPixel(picker.hsv, picker.current >> 24);
    syncFields(hwnd, picker);
}

void drawField(Painter p, RECT bounds, Picker& picker) {
    const int w = width(bounds);
    const int h = height(bounds);
    if (w < 2 || h < 2) return;
    if (picker.gradientHue != picker.hsv.hue || picker.gradientWidth != w || picker.gradientHeight != h) {
        picker.gradientHue = picker.hsv.hue;
        picker.gradientWidth = w;
        picker.gradientHeight = h;
        picker.gradient.resize(static_cast<std::size_t>(w) * h);
        const Pixel tint = toPixel({picker.hsv.hue, 1, 1});
        for (int y = 0; y < h; ++y) {
            const double value = 1 - static_cast<double>(y) / (h - 1);
            for (int x = 0; x < w; ++x) {
                const double saturation = static_cast<double>(x) / (w - 1);
                const auto channel = [&](int shift) {
                    const double component = (tint >> shift) & 255;
                    return static_cast<Pixel>(std::lround(value * (255 + saturation * (component - 255)))) << shift;
                };
                picker.gradient[static_cast<std::size_t>(y) * w + x] = channel(16) | channel(8) | channel(0);
            }
        }
    }
    drawPixels(p.dc, bounds, picker.gradient.data());
    auto frame = bounds;
    InflateRect(&frame, 1, 1);
    p.frame(frame, theme.divider);
    const int x = bounds.left + static_cast<int>(std::lround(picker.hsv.saturation * (w - 1)));
    const int y = bounds.top + static_cast<int>(std::lround((1 - picker.hsv.value) * (h - 1)));
    const int radius = std::max(5, w / 55);
    const auto oldPen = SelectObject(p.dc, GetStockObject(DC_PEN));
    const auto oldBrush = SelectObject(p.dc, GetStockObject(NULL_BRUSH));
    SetDCPenColor(p.dc, theme.ink);
    Ellipse(p.dc, x - radius - 1, y - radius - 1, x + radius + 2, y + radius + 2);
    SetDCPenColor(p.dc, RGB(255, 255, 255));
    Ellipse(p.dc, x - radius, y - radius, x + radius + 1, y + radius + 1);
    SelectObject(p.dc, oldBrush);
    SelectObject(p.dc, oldPen);
}

void drawHue(Painter p, RECT bounds, Picker& picker) {
    const int w = width(bounds);
    const int h = height(bounds);
    if (w < 2 || h < 2) return;
    if (picker.spectrum.size() != static_cast<std::size_t>(w) * h) {
        picker.spectrum.resize(static_cast<std::size_t>(w) * h);
        for (int x = 0; x < w; ++x) picker.spectrum[x] = toPixel({static_cast<double>(x) / (w - 1), 1, 1});
        for (int y = 1; y < h; ++y) std::copy_n(picker.spectrum.begin(), w, picker.spectrum.begin() + y * w);
    }
    drawPixels(p.dc, bounds, picker.spectrum.data());
    const int x = bounds.left + static_cast<int>(std::lround(picker.hsv.hue * (w - 1)));
    const int radius = std::max(4, w / 95);
    p.rounded(box(x - radius, bounds.top - 3, 2 * radius + 1, h + 6), color(toPixel({picker.hsv.hue, 1, 1})), theme.ink, 5);
    p.frame(box(x - radius + 2, bounds.top, 2 * radius - 3, h), RGB(255, 255, 255));
}

void drawChannel(Painter p, RECT bounds, Picker& picker, int index) {
    const int w = width(bounds);
    const int h = height(bounds);
    if (w < 2 || h < 1) return;
    const int maximum = channelMax(picker.mode, index);
    const int tile = std::max(3, h / 2);
    picker.band.resize(static_cast<std::size_t>(w) * h);
    for (int x = 0; x < w; ++x) {
        const auto level = MulDiv(x, maximum, w - 1);
        Pixel value = picker.current;
        if (index == 3) value = withByte(value, 24, level);
        else if (picker.mode == Mode::rgb) value = withByte(value | 0xff000000, rgbShifts[index], level);
        else value = toPixel(withHsvChannel(picker.hsv, index, level));
        for (int y = 0; y < h; ++y) {
            const auto background = ((x / tile + y / tile) % 2 == 0) ? theme.checkerLight : theme.checkerDark;
            picker.band[static_cast<std::size_t>(y) * w + x] = compositePixel(value, background);
        }
    }
    drawPixels(p.dc, bounds, picker.band.data());
    p.frame(bounds, theme.divider);
    const int x = bounds.left + MulDiv(channelValue(picker, index), w - 1, maximum);
    const int radius = std::max(4, h / 4);
    p.rounded(box(x - radius, bounds.top - 3, 2 * radius + 1, h + 6), theme.ink, theme.surface, 6);
}

void drawDialog(HWND hwnd, Painter p, RECT client, Picker& picker) {
    p.fill(client, theme.panel);
    drawField(p, field(hwnd), picker);
    drawHue(p, hueBar(hwnd), picker);
    const auto font = reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0));
    p.text(layout(hwnd, 115, 141, 42, 16), L"Actuelle", font, theme.muted);
    p.text(layout(hwnd, 166, 141, 42, 16), L"Nouvelle", font, theme.muted);
    const auto before = layout(hwnd, 115, 157, 41, 16);
    const auto after = layout(hwnd, 166, 157, 41, 16);
    drawSwatch(p, before, picker.initial);
    drawSwatch(p, after, picker.current);
    p.frame(before, theme.divider);
    p.frame(after, theme.divider);
    p.fill(layout(hwnd, 215, 11, 1, 162), theme.divider);
    p.fill(layout(hwnd, 223, 121, 131, 1), theme.divider);
    p.fill(layout(hwnd, 13, 182, 341, 1), theme.divider);
    for (int i = 0; i < static_cast<int>(channelFields.size()); ++i) {
        drawChannel(p, channelBar(hwnd, i), picker, i);
        if (picker.mode == Mode::hsv && i < 3) {
            p.text(layout(hwnd, 352, rowPositions[i], 11, 16), i == 0 ? L"°" : L"%", font, theme.muted);
        }
    }
    if (picker.invalidField == ID_COLOR_HEX) {
        p.text(layout(hwnd, 13, 173, 190, 9), L"Saisissez 6 ou 8 chiffres hexadécimaux.", font, theme.accent);
    } else if (picker.invalidField != 0) {
        const int index = picker.invalidField - ID_COLOR_CHANNEL_ONE;
        const auto range = L"Valeur attendue de 0 à " + std::to_wstring(channelMax(picker.mode, index)) + L".";
        p.text(layout(hwnd, 223, 153, 131, 14), range, font, theme.accent);
    }
}

INT_PTR CALLBACK dialogProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* picker = reinterpret_cast<Picker*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        paintCaption(hwnd);
        styleDialogEdits(hwnd);
        const wchar_t* caption = L"Couleur principale · clic gauche";
        if (picker->target == ColorTarget::secondary) caption = L"Couleur secondaire · clic droit";
        if (picker->target == ColorTarget::outline) caption = L"Couleur du contour";
        if (picker->target == ColorTarget::grid) caption = L"Couleur de la grille";
        SetWindowTextW(hwnd, translate(caption).c_str());
        SendDlgItemMessageW(hwnd, ID_COLOR_HEX, EM_SETLIMITTEXT, 9, 0);
        for (int field : channelFields) SendDlgItemMessageW(hwnd, field, EM_SETLIMITTEXT, 3, 0);
        setMode(hwnd, *picker, picker->mode);
        return TRUE;
    }
    auto* picker = reinterpret_cast<Picker*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!picker) return FALSE;
    switch (message) {
    case WM_CTLCOLOREDIT: return picker->brushes.background(reinterpret_cast<HDC>(wParam), true);
    case WM_CTLCOLORSTATIC: return picker->brushes.background(reinterpret_cast<HDC>(wParam), false);
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const auto buffer = CreateCompatibleDC(dc);
        const auto bitmap = CreateCompatibleBitmap(dc, width(client), height(client));
        if (buffer && bitmap) {
            const auto previous = SelectObject(buffer, bitmap);
            drawDialog(hwnd, {buffer}, client, *picker);
            BitBlt(dc, 0, 0, width(client), height(client), buffer, 0, 0, SRCCOPY);
            SelectObject(buffer, previous);
        } else {
            drawDialog(hwnd, {dc}, client, *picker);
        }
        if (bitmap) DeleteObject(bitmap);
        if (buffer) DeleteDC(buffer);
        EndPaint(hwnd, &paint);
        return TRUE;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        const COLORREF action = picker->target == ColorTarget::secondary ? theme.secondaryAccent : theme.accent;
        if (item.CtlID == ID_COLOR_RGB_MODE || item.CtlID == ID_COLOR_HSV_MODE) {
            const bool rgb = item.CtlID == ID_COLOR_RGB_MODE;
            drawDialogButton(item, rgb ? L"RVB" : L"HSV", rgb == (picker->mode == Mode::rgb), action);
        } else {
            const bool apply = item.CtlID == IDOK;
            drawDialogButton(item, apply ? L"Appliquer" : L"Annuler", apply, action);
        }
        return TRUE;
    }
    case WM_LBUTTONDOWN: {
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (inside(field(hwnd), point)) picker->drag = Drag::saturation;
        else if (inside(hueBar(hwnd), point)) picker->drag = Drag::hue;
        else {
            for (int i = 0; i < static_cast<int>(channelFields.size()); ++i) {
                auto bounds = channelBar(hwnd, i);
                InflateRect(&bounds, 3, 4);
                if (!inside(bounds, point)) continue;
                picker->drag = Drag::channel;
                picker->draggedChannel = i;
                break;
            }
        }
        if (picker->drag == Drag::none) return FALSE;
        if (picker->drag == Drag::channel || picker->drag == Drag::hue) {
            const int value = picker->drag == Drag::channel ? channelValue(*picker, picker->draggedChannel) :
                              static_cast<int>(std::lround(picker->hsv.hue * 360));
            picker->sliderDrag.begin(point.x, value, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
        }
        SetCapture(hwnd);
        sample(hwnd, *picker, point);
        return TRUE;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (picker->drag == Drag::none) return FALSE;
        sample(hwnd, *picker, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        if (message == WM_LBUTTONUP) ReleaseCapture();
        return TRUE;
    case WM_CAPTURECHANGED: picker->drag = Drag::none; return TRUE;
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        if (id == IDOK) {
            if (picker->invalidField == 0) EndDialog(hwnd, IDOK);
            else SetFocus(GetDlgItem(hwnd, picker->invalidField));
            return TRUE;
        }
        if (id == ID_COLOR_RGB_MODE || id == ID_COLOR_HSV_MODE) {
            setMode(hwnd, *picker, id == ID_COLOR_RGB_MODE ? Mode::rgb : Mode::hsv);
            return TRUE;
        }
        if (HIWORD(wParam) != EN_CHANGE || picker->changingText) break;
        if (id == ID_COLOR_HEX) {
            wchar_t text[12]{};
            GetDlgItemTextW(hwnd, ID_COLOR_HEX, text, std::size(text));
            const auto parsed = parseHex(text);
            if (parsed) {
                picker->current = *parsed;
                picker->hsv = toHsv(*parsed, picker->hsv.hue);
                syncFields(hwnd, *picker, id);
                return TRUE;
            }
        } else {
            const auto field = std::find(channelFields.begin(), channelFields.end(), id);
            if (field == channelFields.end()) break;
            const int index = static_cast<int>(field - channelFields.begin());
            if (const auto value = readDecimal(hwnd, id, 0, channelMax(picker->mode, index))) {
                setChannel(*picker, index, *value);
                syncFields(hwnd, *picker, id);
                return TRUE;
            }
        }
        picker->invalidField = id;
        InvalidateRect(hwnd, nullptr, FALSE);
        return TRUE;
    }
    default: break;
    }
    return FALSE;
}

} // namespace

std::optional<Pixel> chooseSpriteColor(HINSTANCE instance, HWND owner, Pixel initial, ColorTarget target) {
    Picker picker(initial, target);
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(ID_COLOR_PICKER), owner, dialogProc,
                                        reinterpret_cast<LPARAM>(&picker));
    if (result != IDOK) return {};
    return (picker.current >> 24) == 0 ? 0 : picker.current;
}
