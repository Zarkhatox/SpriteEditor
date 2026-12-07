#include "appearance.hpp"
#include "icons.hpp"
#include "resource.h"
#include "ui.hpp"

namespace {

using namespace ui;
constexpr wchar_t preferencesKey[] = L"Software\\SpriteEditor";
constexpr wchar_t legacyPreferencesKey[] = L"Software\\SpriteCreator";
constexpr wchar_t themeName[] = L"Theme";
constexpr wchar_t legacyThemeName[] = L"LightTheme";
constexpr wchar_t languageName[] = L"EnglishLanguage";

enum class ThemeChoice : DWORD { spriteEditor, blackSand, light };
ThemeChoice selectedTheme = ThemeChoice::spriteEditor;

const Theme& themeFor(ThemeChoice choice) {
    switch (choice) {
    case ThemeChoice::blackSand: return darkTheme;
    case ThemeChoice::light: return lightTheme;
    default: return spriteEditorTheme;
    }
}

ThemeChoice choiceForControl(UINT id) {
    if (id == ID_THEME_DARK) return ThemeChoice::blackSand;
    if (id == ID_THEME_LIGHT) return ThemeChoice::light;
    return ThemeChoice::spriteEditor;
}

void saveAppearance(ThemeChoice choice, bool englishLanguage) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, preferencesKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    const DWORD value = static_cast<DWORD>(choice);
    RegSetValueExW(key, themeName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    const DWORD language = englishLanguage;
    RegSetValueExW(key, languageName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&language), sizeof(language));
    RegCloseKey(key);
}

struct Preferences {
    ThemeChoice choice = selectedTheme;
    bool englishLanguage = english;
    DialogBrushes brushes;
};

void drawThemeOption(HWND hwnd, const DRAWITEMSTRUCT& item, bool selected) {
    const int dpi = GetDpiForWindow(hwnd);
    const auto dp = [&](int n) { return MulDiv(n, dpi, 96); };
    const auto choice = choiceForControl(item.CtlID);
    const auto& sample = themeFor(choice);
    const wchar_t* name = choice == ThemeChoice::light ? L"Clair" :
                          choice == ThemeChoice::blackSand ? L"Black sand" : L"Sprite Editor";
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    Painter p{item.hDC};
    const auto bounds = item.rcItem;
    p.fill(bounds, theme.panel);
    const auto border = showsButtonFocus(item) ? theme.ink : (selected ? theme.accent : theme.divider);
    p.rounded(bounds, pressed ? theme.hover : sample.surface, border, dp(9));
    drawIcon(p, choice == ThemeChoice::light ? Icon::sun : Icon::moon, bounds.left + dp(9), bounds.top + (height(bounds) - dp(19)) / 2,
             dp(19), pressed ? theme.ink : sample.accent);
    p.text(box(bounds.left + dp(33), bounds.top, width(bounds) - dp(57), height(bounds)), name,
           reinterpret_cast<HFONT>(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0)), pressed ? theme.ink : sample.ink);
    if (selected) drawIcon(p, Icon::check, bounds.right - dp(26), bounds.top + (height(bounds) - dp(16)) / 2, dp(16), sample.accent);
}

void drawLanguageOption(HWND hwnd, const DRAWITEMSTRUCT& item, bool selected) {
    const int dpi = GetDpiForWindow(hwnd);
    const auto dp = [&](int n) { return MulDiv(n, dpi, 96); };
    Painter p{item.hDC};
    p.fill(item.rcItem, theme.panel);
    p.rounded(item.rcItem, selected ? theme.accentBg : theme.surface,
              selected ? theme.accent : theme.divider, dp(8));
    RECT label = item.rcItem; label.left += dp(10); label.right -= dp(27);
    p.rawText(label, item.CtlID == ID_LANG_ENGLISH ? L"English" : L"Français",
              reinterpret_cast<HFONT>(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0)), theme.ink);
    if (selected) drawIcon(p, Icon::check, item.rcItem.right - dp(23), item.rcItem.top + (height(item.rcItem) - dp(15)) / 2, dp(15), theme.accent);
}

INT_PTR CALLBACK preferencesProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        paintCaption(hwnd);
        return TRUE;
    }
    auto* settings = reinterpret_cast<Preferences*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!settings) return FALSE;
    switch (message) {
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
        return settings->brushes.background(reinterpret_cast<HDC>(wParam), false);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (item.CtlID == ID_THEME_LIGHT || item.CtlID == ID_THEME_DARK || item.CtlID == ID_THEME_SPRITE) {
            drawThemeOption(hwnd, item, settings->choice == choiceForControl(item.CtlID));
        } else if (item.CtlID == ID_LANG_ENGLISH || item.CtlID == ID_LANG_FRENCH) {
            drawLanguageOption(hwnd, item, settings->englishLanguage == (item.CtlID == ID_LANG_ENGLISH));
        } else {
            const bool apply = item.CtlID == IDOK;
            drawDialogButton(item, apply ? L"Appliquer" : L"Annuler", apply, theme.accent);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_THEME_LIGHT:
        case ID_THEME_DARK:
        case ID_THEME_SPRITE:
            settings->choice = choiceForControl(LOWORD(wParam));
            InvalidateRect(GetDlgItem(hwnd, ID_THEME_LIGHT), nullptr, FALSE);
            InvalidateRect(GetDlgItem(hwnd, ID_THEME_DARK), nullptr, FALSE);
            InvalidateRect(GetDlgItem(hwnd, ID_THEME_SPRITE), nullptr, FALSE);
            return TRUE;
        case ID_LANG_ENGLISH:
        case ID_LANG_FRENCH:
            settings->englishLanguage = LOWORD(wParam) == ID_LANG_ENGLISH;
            InvalidateRect(GetDlgItem(hwnd, ID_LANG_ENGLISH), nullptr, FALSE);
            InvalidateRect(GetDlgItem(hwnd, ID_LANG_FRENCH), nullptr, FALSE);
            return TRUE;
        case IDOK:
        case IDCANCEL:
            EndDialog(hwnd, LOWORD(wParam));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

} // namespace

void loadAppearance() {
    DWORD value = 0;
    const auto readTheme = [&](const wchar_t* path, const wchar_t* name) {
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, path, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS;
    };
    selectedTheme = ThemeChoice::spriteEditor;
    if (readTheme(preferencesKey, themeName) && value <= static_cast<DWORD>(ThemeChoice::light))
        selectedTheme = static_cast<ThemeChoice>(value);
    else if ((readTheme(preferencesKey, legacyThemeName) || readTheme(legacyPreferencesKey, legacyThemeName)) && value == 1)
        selectedTheme = ThemeChoice::light;
    theme = themeFor(selectedTheme);
    value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, preferencesKey, languageName, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) value = 1;
    english = value != 0;
}

bool openPreferences(HINSTANCE instance, HWND owner) {
    Preferences settings;
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(ID_PREFERENCES), owner, preferencesProc,
                                        reinterpret_cast<LPARAM>(&settings));
    if (result != IDOK || (settings.choice == selectedTheme && settings.englishLanguage == english)) return false;
    selectedTheme = settings.choice;
    theme = themeFor(selectedTheme);
    english = settings.englishLanguage;
    saveAppearance(selectedTheme, settings.englishLanguage);
    return true;
}
