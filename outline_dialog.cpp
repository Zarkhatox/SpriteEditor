#include "outline_dialog.hpp"
#include "color_picker.hpp"
#include "icons.hpp"
#include "resource.h"
#include "ui.hpp"

namespace {

using namespace ui;

struct OutlineDialog {
    HINSTANCE instance;
    OutlineOptions options;
    DialogBrushes brushes;
};

constexpr wchar_t description[] = L"Le contour suit les pixels dont l’alpha est supérieur à 0.";

void drawColorButton(HWND hwnd, const DRAWITEMSTRUCT& item, Pixel pixel) {
    const auto dpi = GetDpiForWindow(hwnd);
    const auto dp = [&](int n) { return MulDiv(n, dpi, 96); };
    Painter p{item.hDC};
    const auto bounds = item.rcItem;
    p.fill(bounds, theme.panel);
    p.rounded(bounds, (item.itemState & ODS_SELECTED) ? theme.hover : theme.surface,
              showsButtonFocus(item) ? theme.accent : theme.divider, dp(8));
    const int size = dp(19);
    const auto swatch = box(bounds.left + dp(9), bounds.top + (height(bounds) - size) / 2, size, size);
    drawSwatch(p, swatch, pixel);
    p.frame(swatch, theme.divider);
    const auto font = reinterpret_cast<HFONT>(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
    p.text(box(bounds.left + dp(36), bounds.top, width(bounds) - dp(63), height(bounds)), colorName(pixel), font, theme.ink);
    drawIcon(p, Icon::editColor, bounds.right - dp(24), bounds.top + (height(bounds) - dp(15)) / 2, dp(15), theme.muted);
}

INT_PTR CALLBACK outlineProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        const auto* dialog = reinterpret_cast<const OutlineDialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        paintCaption(hwnd);
        styleDialogEdits(hwnd);
        setEditStepLimits(GetDlgItem(hwnd, ID_OUTLINE_THICKNESS), 1, maxSpriteSize);
        SendDlgItemMessageW(hwnd, ID_OUTLINE_THICKNESS, EM_SETLIMITTEXT, 5, 0);
        SetDlgItemInt(hwnd, ID_OUTLINE_THICKNESS, dialog->options.thickness, FALSE);
        SetDlgItemTextW(hwnd, ID_OUTLINE_STATUS, translate(description).c_str());
        return TRUE;
    }
    auto* dialog = reinterpret_cast<OutlineDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!dialog) return FALSE;
    switch (message) {
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return dialog->brushes.background(reinterpret_cast<HDC>(wParam), message == WM_CTLCOLOREDIT);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (item.CtlID == ID_OUTLINE_COLOR) drawColorButton(hwnd, item, dialog->options.color);
        else drawDialogButton(item, item.CtlID == IDOK ? L"Appliquer" : L"Annuler", item.CtlID == IDOK, theme.accent);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_OUTLINE_COLOR:
            if (const auto color = chooseSpriteColor(dialog->instance, hwnd, dialog->options.color, ColorTarget::outline)) {
                dialog->options.color = *color;
                InvalidateRect(GetDlgItem(hwnd, ID_OUTLINE_COLOR), nullptr, FALSE);
                SetDlgItemTextW(hwnd, ID_OUTLINE_STATUS, translate((*color >> 24) == 0 ? L"La couleur du contour doit avoir un alpha supérieur à 0." : description).c_str());
            }
            return TRUE;
        case IDCANCEL:
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        case IDOK: {
            const auto thickness = readDecimal(hwnd, ID_OUTLINE_THICKNESS, 1, maxSpriteSize);
            if (!thickness) {
                SetDlgItemTextW(hwnd, ID_OUTLINE_STATUS, translate(L"Saisissez une épaisseur entre 1 et 16 384 pixels.").c_str());
                SetFocus(GetDlgItem(hwnd, ID_OUTLINE_THICKNESS));
            } else if ((dialog->options.color >> 24) == 0) {
                SetDlgItemTextW(hwnd, ID_OUTLINE_STATUS, translate(L"La couleur du contour doit avoir un alpha supérieur à 0.").c_str());
                SetFocus(GetDlgItem(hwnd, ID_OUTLINE_COLOR));
            } else {
                dialog->options.thickness = *thickness;
                EndDialog(hwnd, IDOK);
            }
            return TRUE;
        }
        }
        break;
    }
    return FALSE;
}

} // namespace

std::optional<OutlineOptions> chooseOutline(HINSTANCE instance, HWND owner, Pixel initialColor) {
    OutlineDialog dialog{instance, {1, (initialColor >> 24) ? initialColor : 0xff000000}, {}};
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(ID_OUTLINE_DIALOG), owner, outlineProc,
                                        reinterpret_cast<LPARAM>(&dialog));
    return result == IDOK ? std::optional{dialog.options} : std::nullopt;
}
