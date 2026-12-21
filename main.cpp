#include "canvas_view.hpp"
#include "slider_drag.hpp"
#include "appearance.hpp"
#include "animation.hpp"
#include "color_picker.hpp"
#include "file_ops.hpp"
#include "icons.hpp"
#include "outline_dialog.hpp"
#include "png.hpp"
#include "resource.h"
#include "sprite.hpp"
#include "ui.hpp"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <set>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

using namespace ui;

constexpr wchar_t appName[] = L"SpriteEditor";
constexpr wchar_t preferencesKey[] = L"Software\\SpriteEditor";
constexpr wchar_t workingFolderName[] = L"WorkingFolder";
constexpr wchar_t favoriteFoldersName[] = L"FavoriteFolders";

std::optional<fs::path> savedWorkingFolder() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, preferencesKey, workingFolderName, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size < sizeof(wchar_t) || size > 32768 * sizeof(wchar_t)) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, preferencesKey, workingFolderName, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return {};
    value.resize(wcsnlen(value.c_str(), value.size()));
    std::error_code error;
    if (value.empty() || !fs::is_directory(fs::path(value), error)) return {};
    return fs::path(value);
}

void saveWorkingFolder(const fs::path& path) {
    std::error_code error;
    if (!fs::is_directory(path, error)) return;
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, preferencesKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    const auto value = path.native();
    RegSetValueExW(key, workingFolderName, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

std::vector<fs::path> savedFavoriteFolders() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, preferencesKey, favoriteFoldersName, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size < 2 * sizeof(wchar_t) || size > 1024 * 1024 || size % sizeof(wchar_t)) return {};
    std::wstring data(size / sizeof(wchar_t) + 2, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, preferencesKey, favoriteFoldersName, RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &size) != ERROR_SUCCESS) return {};
    std::vector<fs::path> result;
    for (std::size_t offset = 0; offset < size / sizeof(wchar_t) && data[offset];) {
        const auto length = wcsnlen(data.c_str() + offset, size / sizeof(wchar_t) - offset);
        if (!length || offset + length >= size / sizeof(wchar_t)) break;
        result.emplace_back(data.substr(offset, length));
        offset += length + 1;
    }
    return result;
}

bool saveFavoriteFolders(const std::vector<fs::path>& folders) {
    std::wstring data;
    for (const auto& folder : folders) { data += folder.native(); data.push_back(L'\0'); }
    data.push_back(L'\0');
    if (folders.empty()) data.push_back(L'\0');
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, preferencesKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const auto status = RegSetValueExW(key, favoriteFoldersName, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(data.data()), static_cast<DWORD>(data.size() * sizeof(wchar_t)));
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

constexpr std::array<Pixel, 32> palette{
    0x00000000, 0xff000000, 0xff30384b, 0xff53617a, 0xff8693a7, 0xffbac4d2, 0xffe6e9ec, 0xffffffff,
    0xff642c43, 0xffa43f50, 0xffdc5556, 0xffff8068, 0xff9f523c, 0xffe28645, 0xffffb960, 0xffffe18c,
    0xff243f3d, 0xff2e6856, 0xff3f9066, 0xff6abb75, 0xff83c85c, 0xffb5df7d, 0xff40b6a5, 0xff81ded0,
    0xff243651, 0xff365988, 0xff498ac1, 0xff7ac6e8, 0xff4b346d, 0xff7554a4, 0xffab76ca, 0xffe7a5d7,
};

constexpr std::array<Pixel, 10> gridPalette{0xff000000, 0xffffffff, 0xffff5555, 0xffffa43a, 0xffffe066,
    0xff70d878, 0xff56d9d4, 0xff5d9fff, 0xffa87de8, 0xffff7fc3};

constexpr int actualSize = 100;
constexpr int folderListId = 2000;
constexpr UINT_PTR playbackTimer = 2;
constexpr UINT_PTR selectionTimer = 3;
constexpr UINT_PTR focusTimer = 4;
constexpr UINT_PTR warningTimer = 5;
constexpr UINT_PTR gridTipTimer = 6;
constexpr UINT appWarningMessage = WM_APP + 41;
constexpr UINT appInlineRenameMessage = WM_APP + 42;
constexpr UINT appTabRenameMessage = WM_APP + 43;
constexpr UINT appLayerRenameMessage = WM_APP + 44;
constexpr std::size_t selectionHistoryLimit = 24;
constexpr std::size_t selectionsPerPage = 3;
constexpr int minFolderWidth = 188;
constexpr int minToolsWidth = 204;
constexpr int minCanvasWidth = 320;

enum Action : WORD {
    none, newSprite = 2100, openSprite, saveSprite, saveAs, saveAll, undo, redo, chooseFolder, refreshFolder,
    zoomOut, zoomActual, zoomIn, choosePrimary, chooseSecondary, selectAll, deselect, deleteSelection,
    fileMenu, toolsMenu, outlineSprite, preferences, closeTab, quitApp, previousTab, nextTab, scrollTabsLeft, scrollTabsRight,
    brushSmaller, brushLarger, brushRound, brushSquare,
    openAnimation, reloadAnimation, previousFrame, nextFrame, togglePlayback, stopPlayback, toggleLoop, fpsDown, fpsUp,
    historyPrevious, historyNext, useSelectionBrush, resetCustomBrush,
    rotateLeft, rotateRight, rotateFree, mirrorHorizontal, mirrorVertical,
    circleOutline, circleFilled, rectangleOutline, rectangleFilled,
    recenterSprite, copySelection, pasteSelection, applyRescale, applySelectionScale,
    brush = 2200, magic, eraser, eyedropper, rectangle, ellipse, hand, fill, replace, rescale, lineTool, geometryTool,
    addLayer = 2400, deleteLayer, addFrame, favoriteFolders, gridMenu, toggleCenter, brushMirrorH, brushMirrorV, toggleShiftColor, gridToggleVisible, gridToggleSnap, gridPanel, toggleSpritePreviews,
    firstLayer = 2420, firstLayerVisibility = 2440, firstGridColor = 2500,
    firstHistory = 2240,
    firstSwatch = 2300,
};

struct ToolInfo {
    Action action;
    Icon icon;
    const wchar_t* name;
    wchar_t key;
    const wchar_t* hint;
};

constexpr std::array toolList{
    ToolInfo{brush, Icon::brush, L"Pinceau", L'B', L"Clic gauche pour la couleur principale. Clic droit pour la seconde."},
    ToolInfo{magic, Icon::wand, L"Sélection magique", L'W', L"Cliquez une zone de couleur  ·  Maj ajoute  ·  Alt retire"},
    ToolInfo{eraser, Icon::eraser, L"Gomme", L'E', L"Rend les pixels transparents."},
    ToolInfo{eyedropper, Icon::dropper, L"Pipette", L'I', L"Prélevez une couleur avec le clic gauche ou droit."},
    ToolInfo{rectangle, Icon::rectangle, L"Sélection rectangle", L'M', L"Glissez dans la sélection pour la déplacer  ·  Maj ajoute  ·  Alt retire"},
    ToolInfo{ellipse, Icon::ellipse, L"Sélection ellipse", L'O', L"Glissez dans la sélection pour la déplacer  ·  Maj ajoute  ·  Alt retire  ·  Ctrl pendant le tracé dessine un cercle"},
    ToolInfo{hand, Icon::hand, L"Main", L'H', L"Glissez une sélection pour déplacer ses pixels, ou le fond pour déplacer le canevas."},
    ToolInfo{fill, Icon::fill, L"Remplir une zone", L'G', L"Remplit les pixels contigus de la même couleur."},
    ToolInfo{replace, Icon::replace, L"Remplacer la couleur", L'R', L"Remplace partout la couleur du pixel cliqué."},
    ToolInfo{rescale, Icon::square, L"Redimensionner", L'T', L"Modifiez les dimensions ou glissez les poignées du sprite."},
    ToolInfo{lineTool, Icon::minus, L"Ligne", L'L', L"Glissez pour tracer une ligne  ·  Maj : 8 directions  ·  Échap pour annuler"},
    ToolInfo{geometryTool, Icon::square, L"Géométrie", L'P', L"Cliquez pour placer les sommets, puis sur le premier pour fermer  ·  Maj : 8 directions  ·  Glissez un sommet pour le déplacer  ·  Échap annule"},
};

enum class PointerButton { left, middle, right };
enum class SelectionEdit { replace, add, subtract };
enum class FileMode { open, save, folder, animation, spriteFolder };

struct Button {
    RECT rect;
    Action action;
    Icon icon;
    const wchar_t* label;
};

struct FolderEntry {
    fs::path path;
    std::wstring name;
    Icon icon;
    int depth = 0;
    bool directory = false;
    bool expanded = false;
    bool parent = false;
    bool expandable = false;
};

bool isShapeTool(Action action) { return action >= circleOutline && action <= rectangleFilled; }
bool isMarqueeTool(Action action) { return action == rectangle || action == ellipse; }
bool isSwatch(Action action) { return action >= firstSwatch && action < firstSwatch + palette.size(); }

SelectionEdit selectionEditFromKeys() {
    if (GetKeyState(VK_MENU) & 0x8000) return SelectionEdit::subtract;
    if (GetKeyState(VK_SHIFT) & 0x8000) return SelectionEdit::add;
    return SelectionEdit::replace;
}

bool sameSelection(const Selection& a, const Selection& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom && a.ellipse == b.ellipse &&
           a.mask == b.mask;
}

UINT selectionClipboardFormat() {
    // Keep selections copyable between releases under either application name.
    static const UINT format = RegisterClipboardFormatW(L"SpriteCreator.SelectionPixels.1");
    return format;
}

struct ClipboardDimensions { std::uint32_t width, height; };

bool writeSelectionClipboard(HWND owner, const SelectionPixels& selection) {
    const UINT format = selectionClipboardFormat();
    if (!format) return false;
    const auto& image = selection.image;
    const ClipboardDimensions dimensions{static_cast<std::uint32_t>(image.width), static_cast<std::uint32_t>(image.height)};
    const auto pixelBytes = image.pixels.size() * sizeof(Pixel);
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(dimensions) + pixelBytes + image.pixels.size());
    if (!memory) return false;
    auto* data = static_cast<std::uint8_t*>(GlobalLock(memory));
    if (!data) {
        GlobalFree(memory);
        return false;
    }
    std::memcpy(data, &dimensions, sizeof(dimensions));
    std::memcpy(data + sizeof(dimensions), image.pixels.data(), pixelBytes);
    auto* mask = data + sizeof(dimensions) + pixelBytes;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) mask[static_cast<std::size_t>(y) * image.width + x] = selection.shape.contains(x, y);
    }
    GlobalUnlock(memory);

    bool written = false;
    if (OpenClipboard(owner)) {
        written = EmptyClipboard() && SetClipboardData(format, memory);
        CloseClipboard();
    }
    if (!written) GlobalFree(memory);
    return written;
}

std::optional<SelectionPixels> readSelectionClipboard(HWND owner) {
    const UINT format = selectionClipboardFormat();
    if (!format || !OpenClipboard(owner)) return {};
    std::optional<SelectionPixels> selection;
    const auto memory = GetClipboardData(format);
    const auto size = memory ? GlobalSize(memory) : 0;
    if (size >= sizeof(ClipboardDimensions)) {
        if (const auto* data = static_cast<const std::uint8_t*>(GlobalLock(memory))) {
            ClipboardDimensions dimensions{};
            std::memcpy(&dimensions, data, sizeof(dimensions));
            const auto count = static_cast<std::size_t>(dimensions.width) * dimensions.height;
            if (dimensions.width > 0 && dimensions.width <= maxSpriteSize && dimensions.height > 0 &&
                dimensions.height <= maxSpriteSize && size >= sizeof(dimensions) + count * (sizeof(Pixel) + 1)) {
                Sprite image(static_cast<int>(dimensions.width), static_cast<int>(dimensions.height));
                std::memcpy(image.pixels.data(), data + sizeof(dimensions), count * sizeof(Pixel));
                const auto* begin = data + sizeof(dimensions) + count * sizeof(Pixel);
                auto mask = std::make_shared<SelectionMask>(begin, begin + count);
                if (std::ranges::any_of(*mask, [](auto pixel) { return pixel != 0; })) {
                    Selection shape{0, 0, image.width, image.height, false, std::move(mask)};
                    selection.emplace(SelectionPixels{std::move(image), std::move(shape)});
                }
            }
            GlobalUnlock(memory);
        }
    }
    CloseClipboard();
    return selection;
}

bool samePath(const fs::path& a, const fs::path& b) {
    if (a.empty() || b.empty()) return false;
    std::error_code error;
    return a.lexically_normal() == b.lexically_normal() || fs::equivalent(a, b, error);
}

struct MenuEntry {
    Action action;
    Icon icon;
    const wchar_t* label;
    const wchar_t* key;
};

constexpr std::array fileCommands{
    MenuEntry{newSprite, Icon::blank, L"Nouveau sprite…", L"Ctrl+N"},
    MenuEntry{openSprite, Icon::open, L"Ouvrir un fichier…", L"Ctrl+O"},
    MenuEntry{openAnimation, Icon::film, L"Ouvrir une animation…", L""},
    MenuEntry{saveSprite, Icon::save, L"Enregistrer", L"Ctrl+S"},
    MenuEntry{saveAs, Icon::saveCopy, L"Enregistrer sous…", L""},
    MenuEntry{saveAll, Icon::save, L"Tout enregistrer", L"Ctrl+Maj+S"},
    MenuEntry{closeTab, Icon::close, L"Fermer l’onglet", L"Ctrl+W"},
    MenuEntry{preferences, Icon::settings, L"Préférences…", L""},
    MenuEntry{quitApp, Icon::exit, L"Quitter", L"Alt+F4"},
};

constexpr std::array toolsCommands{
    MenuEntry{outlineSprite, Icon::rectangle, L"Ajouter un contour…", L""},
};

struct DocumentTab {
    std::vector<SpriteFrame> frames = std::vector<SpriteFrame>(1);
    std::vector<fs::path> deletedFramePaths;
    FrameRemovalHistory frameHistory;
    bool framesChanged = false;
    std::wstring unsavedName;
    bool nameChanged = false;
    fs::path path;
    bool animation = true;
    bool loop = true;
    int fps = 8;
    std::size_t currentFrame = 0;
    std::size_t firstFrame = 0;
    unsigned untitled = 0;
    int zoom = actualSize;
    POINT pan{};

    SpriteFrame& frame() { return frames[currentFrame]; }
    const SpriteFrame& frame() const { return frames[currentFrame]; }
    bool dirty() const {
        return framesChanged || nameChanged || std::any_of(frames.begin(), frames.end(), [](const SpriteFrame& frame) { return frame.dirty(); });
    }

    std::wstring name() const {
        if (!path.empty()) return path.filename().native();
        if (!unsavedName.empty()) return unsavedName;
        return untitled > 1 ? L"spr_new" + std::to_wstring(untitled) : L"spr_new";
    }
};

struct FrameButton {
    RECT bounds;
    std::size_t index;
};

struct TabButton {
    RECT bounds;
    RECT close;
    std::size_t index;
};

struct TabHit {
    std::size_t index;
    bool close;

    bool operator==(const TabHit&) const = default;
};

struct NewSpriteSettings {
    Point dimensions{};
    DialogBrushes brushes;
};

struct SavePrompt {
    std::wstring message;
    DialogBrushes brushes;
};

INT_PTR CALLBACK savePromptDialog(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        paintCaption(hwnd);
        styleDialogEdits(hwnd);
        const auto* prompt = reinterpret_cast<const SavePrompt*>(lParam);
        SetDlgItemTextW(hwnd, ID_SAVE_MESSAGE, translate(prompt->message).c_str());
        return TRUE;
    }
    const auto* prompt = reinterpret_cast<const SavePrompt*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!prompt) return FALSE;
    if (message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC) {
        return prompt->brushes.background(reinterpret_cast<HDC>(wParam), false);
    }
    if (message == WM_DRAWITEM) {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        const bool save = item.CtlID == IDYES;
        drawDialogButton(item, save ? L"Enregistrer" : (item.CtlID == IDNO ? L"Ignorer" : L"Annuler"), save, theme.accent);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        const auto choice = LOWORD(wParam);
        if (choice == IDYES || choice == IDNO || choice == IDCANCEL || choice == IDOK) {
            EndDialog(hwnd, choice == IDOK ? IDYES : choice);
            return TRUE;
        }
    }
    return FALSE;
}

void showDialogWarning(HWND dialog, const wchar_t* message) {
    if (const auto owner = GetWindow(dialog, GW_OWNER)) {
        SendMessageW(owner, appWarningMessage, 0, reinterpret_cast<LPARAM>(message));
        UpdateWindow(owner);
    }
}

struct GridSettings {
    bool visible = false;
    bool snap = false;
    bool center = false;
    int width = 8;
    int height = 8;
    Pixel color = 0xffc7b9a7;
    int opacity = 50;
};

struct OpacityDialog {
    unsigned value;
    bool frame;
    DialogBrushes brushes;
};

INT_PTR CALLBACK opacityDialog(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto* options = reinterpret_cast<OpacityDialog*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        paintCaption(hwnd);
        styleDialogEdits(hwnd);
        SetDlgItemTextW(hwnd, ID_OPACITY_LABEL, translate(options->frame ? L"Opacité de l’image" : L"Opacité du calque").c_str());
        setEditStepLimits(GetDlgItem(hwnd, ID_OPACITY_VALUE), 0, 100);
        SendDlgItemMessageW(hwnd, ID_OPACITY_VALUE, EM_SETLIMITTEXT, 3, 0);
        SetDlgItemInt(hwnd, ID_OPACITY_VALUE, options->value, FALSE);
        SetFocus(GetDlgItem(hwnd, ID_OPACITY_VALUE));
        SendDlgItemMessageW(hwnd, ID_OPACITY_VALUE, EM_SETSEL, 0, -1);
        return FALSE;
    }
    auto* options = reinterpret_cast<OpacityDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!options) return FALSE;
    if (message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT)
        return options->brushes.background(reinterpret_cast<HDC>(wParam), message == WM_CTLCOLOREDIT);
    if (message == WM_COMMAND) {
        if (LOWORD(wParam) == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        if (LOWORD(wParam) == IDOK) {
            BOOL valid = FALSE;
            const auto value = GetDlgItemInt(hwnd, ID_OPACITY_VALUE, &valid, FALSE);
            if (!valid || value > 100) { showDialogWarning(hwnd, L"Saisissez une valeur entre 0 et 100."); return TRUE; }
            options->value = value;
            EndDialog(hwnd, IDOK); return TRUE;
        }
    }
    return FALSE;
}

INT_PTR CALLBACK newSpriteDialog(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        paintCaption(hwnd);
        styleDialogEdits(hwnd);
        setEditStepLimits(GetDlgItem(hwnd, ID_SPRITE_WIDTH), 1, maxSpriteSize);
        setEditStepLimits(GetDlgItem(hwnd, ID_SPRITE_HEIGHT), 1, maxSpriteSize);
        SetDlgItemInt(hwnd, ID_SPRITE_WIDTH, 32, FALSE);
        SetDlgItemInt(hwnd, ID_SPRITE_HEIGHT, 32, FALSE);
        SendDlgItemMessageW(hwnd, ID_SPRITE_WIDTH, EM_SETLIMITTEXT, 5, 0);
        SendDlgItemMessageW(hwnd, ID_SPRITE_HEIGHT, EM_SETLIMITTEXT, 5, 0);
        return TRUE;
    }
    auto* settings = reinterpret_cast<NewSpriteSettings*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!settings) return FALSE;
    if (message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT) {
        return settings->brushes.background(reinterpret_cast<HDC>(wParam), message == WM_CTLCOLOREDIT);
    }
    if (message == WM_DRAWITEM) {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        const bool create = item.CtlID == IDOK;
        drawDialogButton(item, create ? L"Créer" : L"Annuler", create, theme.accent);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wParam) != IDOK) return FALSE;

    const auto dimension = [hwnd](int id) -> int {
        BOOL valid = FALSE;
        const UINT value = GetDlgItemInt(hwnd, id, &valid, FALSE);
        return valid && value >= 1 && value <= maxSpriteSize ? static_cast<int>(value) : 0;
    };
    const int w = dimension(ID_SPRITE_WIDTH);
    const int h = dimension(ID_SPRITE_HEIGHT);
    if (w == 0 || h == 0) {
        showDialogWarning(hwnd, L"Saisissez une dimension entre 1 et 16 384 pixels.");
        const auto field = GetDlgItem(hwnd, w == 0 ? ID_SPRITE_WIDTH : ID_SPRITE_HEIGHT);
        SetFocus(field);
        SendMessageW(field, EM_SETSEL, 0, -1);
        return TRUE;
    }
    settings->dimensions = {w, h};
    EndDialog(hwnd, IDOK);
    return TRUE;
}

class App {
public:
    explicit App(HINSTANCE instance) : instance_(instance), tabs_(1) {}
    ~App();
    int run();

private:
    enum class Gesture { idle, stroke, line, selection, moveSelection, rotateSelection, resizeSelection, shape, geometryVertex, pan, resizeFolder, resizeTools, resizeSprite, brushSize, shiftColor, gridOpacity, scrollTools };

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK listProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    static LRESULT CALLBACK dragImageProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK inlineRenameProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    static LRESULT CALLBACK tabRenameProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam);
    int dp(int value) const { return MulDiv(value, dpi_, 96); }
    DocumentTab& tab() { return tabs_[activeTab_]; }
    const DocumentTab& tab() const { return tabs_[activeTab_]; }
    bool usesStrokeSize() const { return tool_ == brush || tool_ == eraser || tool_ == lineTool; }
    bool overSelection(const std::optional<Point>& pixel) const {
        const auto& selection = tab().frame().selection;
        if (!pixel || !selection) return false;
        const auto& sprite = tab().frame().editor.sprite();
        const bool horizontal = brushMirrorH_ || (floatingPaste_ && floatingPaste_->mirrorH);
        const bool vertical = brushMirrorV_ || (floatingPaste_ && floatingPaste_->mirrorV);
        for (int copy = 0; copy < 4; ++copy) {
            if (((copy & 1) && !horizontal) || ((copy & 2) && !vertical)) continue;
            const int x = (copy & 1) ? sprite.width - 1 - pixel->x : pixel->x;
            const int y = (copy & 2) ? sprite.height - 1 - pixel->y : pixel->y;
            if (selection->contains(x, y)) return true;
        }
        return false;
    }
    bool showsSelectionTools() const {
        return isMarqueeTool(tool_) || tool_ == magic || tool_ == rotateFree || (tool_ == hand && tab().frame().selection.has_value());
    }
    Brush& strokeSettings() { return tool_ == eraser ? eraserSettings_ : brushSettings_; }
    const Brush& strokeSettings() const { return tool_ == eraser ? eraserSettings_ : brushSettings_; }
    void setFonts();
    void applyTheme();
    void layout();
    void layoutTabs(bool revealActive = true);
    void layoutTimeline();
    void layoutTools();
    void layoutSelectionTools(int x, int y, int available);
    void layoutHistory();
    void layoutToolsScrollbar(int contentHeight);
    void setTool(Action action);
    void scrollTools(int offset);
    void setBrushSizeFromPointer(LONG x);
    void setShiftColorFromPointer(LONG x);
    int resizeEdgesAt(POINT point) const;
    int selectionResizeEdgesAt(POINT point) const;
    std::optional<FloatingPaste> selectionResizeSource() const;
    void applySelectionResize(int width, int height);
    void applySelectionPercentage();
    void updateRescaleFields();
    void applySpriteRescale();
    Gesture splitterAt(POINT point) const;
    void resizePanel(POINT point);
    bool enabled(Action action) const;
    Action hit(POINT point) const;
    std::optional<TabHit> hitTab(POINT point) const;
    std::optional<std::size_t> hitFrame(POINT point) const;
    void paintWindow(HDC dc);
    void drawInterface(Painter p);
    void drawTools(Painter p) const;
    void drawHistory(Painter p) const;
    void drawToolsScrollbar(Painter p) const;
    void drawSplitter(Painter p, RECT bounds, Gesture side) const;
    void drawTabs(Painter p) const;
    void drawTimeline(Painter p);
    void drawSpriteThumbnail(Painter p, RECT pane, const Sprite& image);
    void drawButton(Painter p, const Button& button) const;
    void drawFiles(const DRAWITEMSTRUCT& item) const;
    void paintFolderList(HWND list);
    void drawFilePreview(Painter p);
    void updateFileHover(POINT point);
    void setFileHover(std::optional<std::size_t> index);
    void drawMenuItem(const DRAWITEMSTRUCT& item) const;
    void showCommandMenu(Action action);
    unsigned showContextMenu(POINT point, std::span<const MenuEntry> entries, unsigned disabled = 0);
    void showTabMenu(std::size_t index, POINT point);
    void renameTab(std::size_t index);
    bool finishTabRename(bool accept, bool restoreFocus);
    void layoutTabRename();
    void beginLayerRename(std::size_t index);
    bool finishLayerRename(bool accept, bool restoreFocus);
    void layoutLayerRename();
    void updateMovedPaths(const fs::path& source, const fs::path& target);
    bool moveFolderEntry(const fs::path& source, const fs::path& destination);
    std::vector<fs::path> selectedFolderPaths() const;
    void mergeFolderSelection();
    void beginFileDragImage(POINT point);
    void moveFileDragImage(POINT point);
    void endFileDragImage();
    void drawCanvas(Painter p);
    void drawCanvasOverlays(Painter p);
    void drawMultiViewTip(Painter p) const;
    bool insideSpritePreviews(POINT point) const;
    void drawGrid(Painter p, RECT image) const;
    void showGridMenu();
    void layoutGridPanel();
    void drawGridPanel(Painter p) const;
    void updateGridInputs();
    void setGridOpacityFromPointer(LONG x);
    void drawImage(Painter p, RECT image, RECT visible);
    void drawSelection(Painter p, const RECT& image, const Selection& selection, bool marquee = false) const;
    void drawSelectionEdges(Painter p, RECT image, const Selection& selection, bool clipToSelection) const;
    void drawBrushFootprint(Painter p, RECT image) const;
    void updatePreview();

    RECT imageRect() const;
    POINT canvasCenter() const;
    Point imagePixel(POINT point) const;
    std::optional<Point> canvasPixel(POINT point, bool clamp = false) const;
    void setFitZoom();
    void startFocusAnimation();
    bool prepareFocusPreview();
    void releaseFocusPreview();
    void drawFocusCanvas(Painter p);
    void stopFocusAnimation();
    double viewScale() const { return focusScale_.value_or(tab().zoom / 100.0); }
    void setZoom(int newZoom, POINT anchor, bool recenter = false);
    void pointerDown(POINT point, PointerButton button);
    void pointerMove(POINT point);
    void pointerUp(POINT point, PointerButton button);
    void finishGesture();
    void updateSelection(Point end);
    std::optional<Selection> drawingSelection() const;
    void updateShape(Point end);
    void rememberSelection();
    void restoreSelection(std::size_t index);
    void copyActiveSelection();
    void beginPaste();
    void positionPaste(Point center);
    void finishPaste(bool commit);
    void transformSelection(SelectionTransform transform, int degrees = 0);
    void perform(Action action, PointerButton button = PointerButton::left);
    void invalidate(bool preview = false);
    void updateTitle() const;

    void newDocument(const std::optional<fs::path>& destination = {});
    void loadDocument(const fs::path& path);
    void loadAnimation(const fs::path& path);
    void mergeStandaloneFrames(std::vector<SpriteFrame>& frames);
    void refreshAnimation();
    void selectFrame(std::size_t index);
    void deleteSelectedFrame();
    void setPlaying(bool playing);
    void addDocument(SpriteFrame frame);
    void activateTab(std::size_t index);
    void closeDocument(std::size_t index);
    std::optional<std::size_t> findDocument(const fs::path& path) const;
    bool confirmClose();
    bool saveDocument(bool saveCopy);
    void saveAllDocuments();
    bool saveAnimation(bool saveCopy);
    std::vector<fs::path> fileDialog(FileMode mode) const;
    void setFolder(fs::path path);
    void showFavoriteFolders();
    void refreshFiles();
    void activateFile();
    void toggleFolder(std::size_t index);
    void beginInlineRename(const fs::path& path, bool created = false);
    void layoutInlineRename();
    bool finishInlineRename(bool accept, bool retry);
    void showFolderMenu(POINT point);
    void performFolderAction(unsigned command, const std::optional<FolderEntry>& entry);
    void showLayerMenu(std::size_t index, POINT point);
    void pickColor(bool secondary);
    void addOutline();
    void alert(const std::wstring& error) const;

    HINSTANCE instance_;
    HCURSOR dropperCursor_ = nullptr;
    HCURSOR grabCursor_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND list_ = nullptr;
    HWND inlineRename_ = nullptr;
    HWND tabRename_ = nullptr;
    std::optional<std::size_t> tabRenameIndex_;
    HWND layerRename_ = nullptr;
    std::optional<std::size_t> layerRenameIndex_;
    bool inlineCreated_ = false;
    bool inlineSprite_ = false;
    bool inlinePng_ = false;
    fs::path inlinePath_;
    HWND rescaleWidth_ = nullptr;
    HWND rescaleHeight_ = nullptr;
    HWND selectionScale_ = nullptr;
    HWND gridWidthEdit_ = nullptr, gridHeightEdit_ = nullptr, gridColorEdit_ = nullptr;
    UINT dpi_ = 96;
    HFONT normal_ = nullptr;
    HFONT bold_ = nullptr;
    HFONT mono_ = nullptr;
    HBRUSH listBrush_ = nullptr;
    HDC bufferDc_ = nullptr;
    HBITMAP buffer_ = nullptr;
    HGDIOBJ originalBitmap_ = nullptr;
    int bufferWidth_ = 0;
    int bufferHeight_ = 0;

    RECT client_{};
    RECT toolsPanel_{};
    RECT toolsContent_{};
    RECT drawingPanel_{};
    RECT layersPanel_{};
    RECT historyPanel_{};
    RECT folderPanel_{};
    RECT folderSplitter_{};
    RECT toolsSplitter_{};
    RECT status_{};
    RECT workspace_{};
    RECT canvas_{};
    RECT canvasToolbar_{}, spritePreviewsRect_{};
    std::array<RECT, 4> spritePreviewCards_{};
    bool spritePreviewsVisible_ = true;
    RECT timeline_{};
    RECT addFrameRect_{};
    RECT listBounds_{};
    SliderDrag sliderDrag_;
    RECT gridPanelRect_{}, gridVisibleRect_{}, gridSnapRect_{}, gridOpacityRect_{};
    std::array<RECT, gridPalette.size()> gridColorSwatches_{};
    bool gridPanelOpen_ = false, gridUpdating_ = false, showGridTip_ = false;
    RECT brushSlider_{};
    RECT shiftColorSlider_{};
    RECT toolsScrollTrack_{};
    RECT toolsScrollThumb_{};
    std::array<RECT, 2> colorBounds_{};
    int paletteHeading_ = 0;
    int toolsHeading_ = 0;
    int brushHeading_ = 0;
    int transformHeading_ = 0;
    int folderWidth_ = 275;
    int toolsWidth_ = 249;
    int toolsScroll_ = 0;
    int toolsScrollMax_ = 0;
    int dragValue_ = 0;
    ULONGLONG lastPanelLayout_ = 0;
    std::vector<Button> buttons_;
    std::vector<Button> toolButtons_;
    std::vector<Button> historyButtons_;
    std::vector<FrameButton> frameButtons_;
    std::vector<TabButton> tabButtons_;
    std::array<Button, 2> tabArrows_{};
    bool tabsOverflow_ = false;
    Action openMenu_ = none;
    std::optional<TabHit> pressedTab_;
    std::optional<TabHit> hoveredTab_;
    std::optional<std::size_t> pressedFrame_;
    bool frameKeyboardFocus_ = false;
    bool layerKeyboardFocus_ = false;
    std::optional<std::size_t> dragLayer_;
    std::optional<std::size_t> dropLayer_;
    POINT layerDragStart_{};
    bool layerDragging_ = false;
    std::optional<std::size_t> hoveredFrame_;
    bool playing_ = false;
    std::array<RECT, palette.size()> swatches_{};
    Action hovered_ = none;
    Action pressed_ = none;

    std::vector<DocumentTab> tabs_;
    std::size_t activeTab_ = 0;
    std::size_t firstTab_ = 0;
    unsigned nextUntitled_ = 1;
    Action tool_ = brush;
    Action toolBeforeRotation_ = rectangle;
    GridSettings grid_;
    bool shiftColorEnabled_ = false;
    int shiftColorDegrees_ = 30;
    bool brushMirrorH_ = false;
    bool brushMirrorV_ = false;
    Brush brushSettings_;
    Brush eraserSettings_;
    Brush strokeBrush_;
    std::array<Pixel, 2> activeColors_{0xffffffff, 0xff000000};
    Pixel strokeColor_ = 0;
    fs::path folder_;
    std::vector<fs::path> favoriteFolders_;
    std::wstring folderButtonLabel_;
    std::vector<FolderEntry> files_;
    std::set<fs::path> expandedFolders_;
    std::set<fs::path> selectedFiles_;
    std::optional<fs::path> fileSelectionAnchor_;
    bool collapseFileSelectionOnRelease_ = false;
    std::optional<fs::path> dragFile_;
    std::optional<std::size_t> folderDropIndex_;
    POINT fileDragStart_{};
    bool fileDragging_ = false;
    HWND fileDragImage_ = nullptr;
    std::wstring fileDragLabel_;
    Icon fileDragIcon_ = Icon::blank;
    std::optional<std::size_t> fileHover_;
    std::optional<PngThumbnail> filePreview_;
    bool filePreviewReady_ = false;
    std::vector<Pixel> filePreviewPixels_;
    std::vector<Selection> selectionHistory_;
    std::size_t historyOffset_ = 0;
    int pngCount_ = 0;
    std::wstring folderError_;
    std::wstring notice_;
    mutable std::wstring errorNotice_;

    int wheelRemainder_ = 0;
    std::optional<Point> pointerPixel_;
    std::optional<Point> lastStroke_;
    Point selectionStart_{};
    SelectionEdit selectionEdit_ = SelectionEdit::replace;
    std::optional<Selection> marquee_;
    std::optional<Selection> drawingSelection_;
    std::optional<SelectionPixels> pendingPaste_;
    std::optional<Sprite> pasteBackground_;
    std::optional<FloatingPaste> floatingPaste_;
    std::optional<FloatingPaste> rotationPasteOrigin_;
    std::optional<FloatingPaste> movePasteOrigin_;
    std::optional<FloatingPaste> resizePasteOrigin_;
    std::optional<FloatingPaste> beforeSelectionResizePaste_;
    std::optional<Selection> beforePasteSelection_;
    std::optional<Point> pasteOrigin_;
    Selection moveOrigin_{};
    bool moveMirrorH_ = false, moveMirrorV_ = false;
    bool moveFromMirrorH_ = false, moveFromMirrorV_ = false;
    Point moveOffset_{};
    std::optional<Selection> shapePreview_;
    std::optional<Geometry> geometryDraft_;
    std::optional<Geometry> geometryDrag_;
    std::size_t geometryVertex_ = 0;
    bool geometryDragMirrorH_ = false, geometryDragMirrorV_ = false;
    int rotationDegrees_ = 0;
    int selectionPhase_ = 0;
    int resizeEdges_ = 0;
    Point resizeStartSize_{};
    RECT resizeStartRect_{};
    std::optional<Selection> beforeResizeSelection_;
    POINT dragStart_{};
    POINT panStart_{};
    Gesture gesture_ = Gesture::idle;
    bool selectionPanning_ = false;
    Gesture hoveredSplitter_ = Gesture::idle;
    PointerButton capturedButton_ = PointerButton::left;
    HDC focusImageDc_ = nullptr, focusStageDc_ = nullptr;
    HBITMAP focusImageBitmap_ = nullptr, focusStageBitmap_ = nullptr;
    HGDIOBJ focusImageOld_ = nullptr, focusStageOld_ = nullptr;
    int focusImageWidth_ = 0, focusImageHeight_ = 0;
    std::optional<double> focusScale_;
    double focusStartScale_ = 1;
    int focusTargetZoom_ = 0;
    POINT focusStartPan_{};
    ULONGLONG focusStartTime_ = 0;
    bool previewDirty_ = true;
    std::vector<Pixel> preview_;
    std::vector<Pixel> clippedPreview_;
    std::vector<int> projectedColumns_;
};

App::~App() {
    endFileDragImage();
    releaseFocusPreview();
    if (dropperCursor_) DestroyCursor(dropperCursor_);
    if (grabCursor_) DestroyCursor(grabCursor_);
    for (HFONT font : {normal_, bold_, mono_}) if (font) DeleteObject(font);
    if (listBrush_) DeleteObject(listBrush_);
    if (bufferDc_) {
        if (originalBitmap_) SelectObject(bufferDc_, originalBitmap_);
        if (buffer_) DeleteObject(buffer_);
        DeleteDC(bufferDc_);
    }
}

void App::setFonts() {
    const auto create = [&](int size, int weight, const wchar_t* name) {
        return CreateFontW(-dp(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    };
    const auto oldFonts = {normal_, bold_, mono_};
    normal_ = create(14, FW_NORMAL, L"Segoe UI");
    bold_ = create(14, FW_SEMIBOLD, L"Segoe UI");
    mono_ = create(13, FW_NORMAL, L"Consolas");
    SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    if (rescaleWidth_) SendMessageW(rescaleWidth_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    if (rescaleHeight_) SendMessageW(rescaleHeight_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    if (selectionScale_) SendMessageW(selectionScale_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    for (HWND field : {gridWidthEdit_, gridHeightEdit_, gridColorEdit_})
        if (field) SendMessageW(field, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, dp(24));
    for (HFONT font : oldFonts) if (font) DeleteObject(font);
}

void App::applyTheme() {
    paintCaption(hwnd_);
    if (const auto brush = CreateSolidBrush(theme.listBg)) {
        if (listBrush_) DeleteObject(listBrush_);
        listBrush_ = brush;
    }
    if (list_) RedrawWindow(list_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
    invalidate(true);
}

void App::layout() {
    GetClientRect(hwnd_, &client_);
    const int top = dp(57);
    const int bottom = std::max(top, height(client_) - dp(34));
    const int split = dp(7);
    const int folderMin = dp(minFolderWidth);
    const int toolsMin = dp(minToolsWidth);
    const int extra = std::max(0, width(client_) - folderMin - toolsMin - 2 * split - dp(minCanvasWidth));
    int folderExtra = dp(folderWidth_) - folderMin;
    int toolsExtra = dp(toolsWidth_) - toolsMin;
    if (folderExtra + toolsExtra > extra) {
        folderExtra = MulDiv(extra, folderExtra, folderExtra + toolsExtra);
        toolsExtra = extra - folderExtra;
    }
    const int folderWidth = folderMin + folderExtra;
    const int toolsWidth = toolsMin + toolsExtra;
    const int toolsX = width(client_) - toolsWidth;
    folderPanel_ = {0, top, folderWidth, bottom};
    toolsPanel_ = {toolsX, top, client_.right, bottom};
    const int historyTop = std::max(top, bottom - dp(125));
    const int layersTop = std::max(top, historyTop - dp(168));
    const int drawingTop = std::max(top, layersTop - dp(43));
    toolsContent_ = {toolsX, top, client_.right, drawingTop};
    drawingPanel_ = {toolsX, drawingTop, client_.right, layersTop};
    layersPanel_ = {toolsX, layersTop, client_.right, historyTop};
    historyPanel_ = {toolsX, historyTop, client_.right, bottom};
    folderSplitter_ = box(folderWidth, top, split, bottom - top);
    toolsSplitter_ = box(toolsX - split, top, split, bottom - top);
    status_ = {0, bottom, client_.right, client_.bottom};
    workspace_ = {folderSplitter_.right, top, toolsSplitter_.left, bottom};
    const int timelineHeight = tab().animation ? dp(84) : 0;
    timeline_ = {workspace_.left, bottom - timelineHeight, workspace_.right, bottom};
    canvas_ = {workspace_.left, top + dp(46), workspace_.right, std::max<int>(top + dp(46), timeline_.top - dp(50))};

    buttons_.clear();
    const auto add = [&](int x, int y, int w, int h, Action action, Icon icon, const wchar_t* label = L"") {
        buttons_.push_back({box(x, y, w, h), action, icon, label});
    };
    add(dp(12), dp(12), dp(88), dp(33), fileMenu, Icon::down, L"Fichier");
    add(dp(108), dp(12), dp(84), dp(33), toolsMenu, Icon::down, L"Outils");
    add(dp(210), dp(12), dp(95), dp(33), newSprite, Icon::blank, L"Nouveau");
    add(dp(313), dp(12), dp(90), dp(33), openSprite, Icon::open, L"Ouvrir");
    add(dp(411), dp(12), dp(115), dp(33), saveSprite, Icon::save, L"Enregistrer");
    add(client_.right - dp(91), dp(12), dp(33), dp(33), undo, Icon::undo);
    add(client_.right - dp(49), dp(12), dp(33), dp(33), redo, Icon::redo);

    folderButtonLabel_ = folder_.empty() ? L"Choisir un dossier" : folder_.native();
    add(dp(12), top + dp(47), folderWidth - dp(101), dp(35), chooseFolder, Icon::folder, folderButtonLabel_.c_str());
    add(folderWidth - dp(83), top + dp(47), dp(33), dp(35), favoriteFolders, Icon::down);
    add(folderWidth - dp(45), top + dp(47), dp(33), dp(35), refreshFolder, Icon::refresh);
    const RECT listBounds{dp(12), top + dp(91), folderWidth - dp(12), std::max(top + dp(91), bottom - dp(37))};
    if (!EqualRect(&listBounds_, &listBounds)) {
        listBounds_ = listBounds;
        SetWindowPos(list_, nullptr, listBounds_.left + 1, listBounds_.top + 1, std::max(0, width(listBounds_) - 2),
                     std::max(0, height(listBounds_) - 2), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOCOPYBITS);
        RedrawWindow(list_, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE);
    }
    layoutInlineRename();

    const int toolbarX = canvas_.right - dp(312);
    const int toolbarY = canvas_.top + dp(8);
    canvasToolbar_ = box(toolbarX - dp(4), toolbarY - dp(4), dp(312), dp(38));
    constexpr int buttonOffsets[] = {0, 32, 70, 102, 134, 166, 204, 236, 274};
    const Action canvasActions[] = {brushMirrorH, brushMirrorV, zoomOut, zoomActual, zoomIn,
                                    recenterSprite, gridMenu, toggleCenter, toggleSpritePreviews};
    const Icon canvasIcons[] = {Icon::mirrorH, Icon::mirrorV, Icon::minus, Icon::equal, Icon::plus,
                                Icon::focus, Icon::grid, Icon::crosshair, Icon::eye};
    for (int i = 0; i < 9; ++i)
        add(toolbarX + dp(buttonOffsets[i]), toolbarY, dp(30), dp(30), canvasActions[i], canvasIcons[i]);
    const int previewsWidth = std::min(dp(328), std::max(0, width(canvas_) - dp(20)));
    const int previewsHeight = std::min(dp(839), std::max(0, height(canvas_) - dp(55)));
    spritePreviewsRect_ = box(canvas_.left + dp(10), canvas_.bottom - dp(10) - previewsHeight,
                              previewsWidth, previewsHeight);
    const int previewGap = dp(4);
    const int smallHeight = std::min(dp(160), std::max(0, (previewsHeight - 3 * previewGap) / 4));
    for (int i = 0; i < 4; ++i) {
        const int top = spritePreviewsRect_.top + i * (smallHeight + previewGap);
        spritePreviewCards_[i] = box(spritePreviewsRect_.left, top,
            i == 3 ? previewsWidth : std::min(dp(160), previewsWidth),
            i == 3 ? std::max(0L, spritePreviewsRect_.bottom - top) : smallHeight);
    }
    if (tab().animation) {
        const int x = timeline_.left + dp(12);
        const int y = timeline_.top + dp(7);
        add(x, y, dp(23), dp(29), previousFrame, Icon::left);
        add(x + dp(28), y, dp(26), dp(29), togglePlayback, playing_ ? Icon::pause : Icon::play);
        add(x + dp(59), y, dp(23), dp(29), nextFrame, Icon::right);
        add(x + dp(87), y, dp(25), dp(29), stopPlayback, Icon::square);
        add(x + dp(117), y, dp(57), dp(29), toggleLoop, Icon::refresh, L"Boucle");
        add(x + dp(179), y, dp(27), dp(29), reloadAnimation, Icon::refresh);
        add(x, timeline_.top + dp(45), dp(23), dp(27), fpsDown, Icon::minus);
        add(x + dp(79), timeline_.top + dp(45), dp(23), dp(27), fpsUp, Icon::plus);
    }
    layoutTabs();
    layoutTimeline();
    layoutTools();
    layoutHistory();
    layoutLayerRename();
    layoutGridPanel();
}

void App::layoutTimeline() {
    frameButtons_.clear();
    addFrameRect_ = {};
    if (!tab().animation) return;
    const int cardWidth = dp(62);
    const int stride = dp(68);
    const int start = timeline_.left + dp(224);
    const auto capacity = static_cast<std::size_t>(std::max<int>(1, (timeline_.right - start - dp(38)) / stride));
    const auto count = std::min(tab().frames.size(), capacity);
    auto& first = tab().firstFrame;
    first = std::min(first, tab().frames.size() - count);
    if (tab().currentFrame < first) first = tab().currentFrame;
    if (tab().currentFrame >= first + count) first = tab().currentFrame - count + 1;
    for (std::size_t i = 0; i < count; ++i) {
        frameButtons_.push_back({box(start + static_cast<int>(i) * stride, timeline_.top + dp(8), cardWidth, dp(68)), first + i});
    }
    if (first + count == tab().frames.size()) {
        addFrameRect_ = box(start + static_cast<int>(count) * stride, timeline_.top + dp(25), dp(28), dp(32));
    }
}

void App::layoutTabs(bool revealActive) {
    const int available = std::max(dp(96), width(workspace_) - dp(190));
    const int gap = dp(4);
    tabsOverflow_ = tabs_.size() > static_cast<std::size_t>(std::max(1, (available + gap) / dp(129)));
    const int usable = std::max(dp(90), available - (tabsOverflow_ ? dp(54) : 0));
    const auto capacity = static_cast<std::size_t>(std::max(1, (usable + gap) / dp(129)));
    const auto count = std::min(tabs_.size(), capacity);
    firstTab_ = std::min(firstTab_, tabs_.size() - count);
    if (revealActive && activeTab_ < firstTab_) firstTab_ = activeTab_;
    if (revealActive && activeTab_ >= firstTab_ + count) firstTab_ = activeTab_ - count + 1;

    const int slot = std::min(dp(171), (usable + gap) / static_cast<int>(count) - gap);
    tabButtons_.clear();
    int x = workspace_.left + dp(11);
    for (std::size_t index = firstTab_; index < firstTab_ + count; ++index) {
        const auto bounds = box(x, workspace_.top + dp(7), slot, dp(32));
        tabButtons_.push_back({bounds, box(bounds.right - dp(24), bounds.top + dp(6), dp(20), dp(20)), index});
        x += slot + gap;
    }
    const int navigation = workspace_.left + dp(11) + available - dp(50);
    tabArrows_[0] = {box(navigation, workspace_.top + dp(10), dp(22), dp(26)), scrollTabsLeft, Icon::left, L""};
    tabArrows_[1] = {box(navigation + dp(25), workspace_.top + dp(10), dp(22), dp(26)), scrollTabsRight, Icon::right, L""};
    layoutTabRename();
}

void App::layoutTools() {
    const int inset = dp(13);
    const int x = toolsPanel_.left + inset;
    const int available = width(toolsPanel_) - 2 * inset;
    const int step = std::min(dp(28), available / 8);
    const int chip = std::max(1, step - dp(4));
    const int paletteY = dp(37);
    const int colorY = paletteY + 3 * step + chip + dp(9);
    const int toolsY = colorY + dp(66);
    const int firstToolY = toolsY + dp(27);
    const int row = dp(31);
    const int endOfTools = firstToolY + static_cast<int>(toolList.size() + 2) * row;
    const int settingsY = endOfTools + dp(9);
    const bool customBrush = tool_ == brush && brushSettings_.custom;
    const bool selectionTools = showsSelectionTools();
    int settingsHeight = dp(1);
    if (usesStrokeSize()) settingsHeight = dp(tool_ == brush ? (customBrush ? 145 : 187) : 70);
    if (selectionTools) settingsHeight = dp(165);
    if (tool_ == rescale) settingsHeight = dp(130);
    const int contentHeight = settingsY + settingsHeight;
    const LONG drawingTop = std::min(toolsContent_.top + contentHeight, std::max(toolsContent_.top, historyPanel_.top - dp(168)));
    toolsContent_.bottom = drawingTop;
    drawingPanel_.top = drawingTop;
    drawingPanel_.bottom = drawingTop;
    layersPanel_.top = drawingPanel_.bottom;
    layersPanel_.bottom = std::min(historyPanel_.top, layersPanel_.top + dp(168));
    layoutToolsScrollbar(contentHeight);
    const int top = toolsContent_.top - toolsScroll_;
    paletteHeading_ = top + dp(11);
    toolsHeading_ = top + toolsY;
    brushHeading_ = top + settingsY;

    for (std::size_t i = 0; i < swatches_.size(); ++i) {
        swatches_[i] = box(x + static_cast<int>(i % 8) * step, top + paletteY + static_cast<int>(i / 8) * step, chip, chip);
    }
    const int cardGap = dp(6);
    const int cardWidth = (available - cardGap) / 2;
    colorBounds_[0] = box(x, top + colorY, cardWidth, dp(53));
    colorBounds_[1] = box(x + cardWidth + cardGap, top + colorY, available - cardWidth - cardGap, dp(53));

    toolButtons_.clear();
    for (std::size_t i = 0; i < toolList.size(); ++i) {
        const auto& tool = toolList[i];
        const auto* label = tool.name;
        if (available < dp(180)) {
            if (tool.action == rectangle) label = L"Sélect. rectangle";
            if (tool.action == ellipse) label = L"Sélect. ellipse";
            if (tool.action == fill) label = L"Remplir";
            if (tool.action == replace) label = L"Remplacer";
        }
        toolButtons_.push_back({box(x, top + firstToolY + static_cast<int>(i) * row, available, row - dp(3)),
                                tool.action, tool.icon, label});
    }

    constexpr std::array shapes{
        ToolInfo{circleOutline, Icon::circle, L"Vide", 0, L""},
        ToolInfo{circleFilled, Icon::circle, L"Pleine", 0, L""},
        ToolInfo{rectangleOutline, Icon::square, L"Vide", 0, L""},
        ToolInfo{rectangleFilled, Icon::square, L"Plein", 0, L""},
    };
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const auto& shape = shapes[i];
        const int shapeX = x + static_cast<int>(i % 2) * (cardWidth + cardGap);
        const int shapeWidth = i % 2 == 0 ? cardWidth : available - cardWidth - cardGap;
        toolButtons_.push_back({box(shapeX, top + firstToolY + static_cast<int>(toolList.size() + i / 2) * row, shapeWidth, row - dp(3)),
                                shape.action, shape.icon, shape.name});
    }

    brushSlider_ = {};
    shiftColorSlider_ = {};
    if (tool_ == rescale) {
        toolButtons_.push_back({box(x, brushHeading_ + dp(91), available, dp(30)), applyRescale, Icon::check, L"Appliquer"});
    } else if (selectionTools) {
        layoutSelectionTools(x, top + settingsY, available);
    } else if (customBrush) {
        toolButtons_.push_back({box(x, brushHeading_ + dp(32), available, dp(29)), resetCustomBrush, Icon::brush, L"Pinceau normal"});
    } else if (usesStrokeSize()) {
        const int sizeY = brushHeading_ + dp(33);
        const int sizeButton = dp(27);
        brushSlider_ = box(x + dp(36), sizeY, available - dp(72), sizeButton);
        toolButtons_.push_back({box(x, sizeY, sizeButton, sizeButton), brushSmaller, Icon::minus, L""});
        toolButtons_.push_back({box(x + available - sizeButton, sizeY, sizeButton, sizeButton), brushLarger, Icon::plus, L""});
        if (tool_ == brush) {
            const int shapeY = brushHeading_ + dp(148);
            toolButtons_.push_back({box(x, shapeY, cardWidth, dp(30)), brushRound, Icon::ellipse, L"Rond"});
            toolButtons_.push_back({box(x + cardWidth + cardGap, shapeY, available - cardWidth - cardGap, dp(30)),
                                    brushSquare, Icon::rectangle, L"Carré"});
        }
    }
    if (tool_ == brush) {
        const int shiftY = brushHeading_ + dp(customBrush ? 70 : 72);
        toolButtons_.push_back({box(x, shiftY, available, dp(29)), toggleShiftColor, Icon::editColor, L"Shift color"});
        shiftColorSlider_ = box(x + dp(5), shiftY + dp(34), available - dp(70), dp(27));
    }
    if (rescaleWidth_ && rescaleHeight_) {
        const int half = (available - dp(8)) / 2;
        const RECT fields[] = {box(x, brushHeading_ + dp(53), half, dp(27)),
                               box(x + half + dp(8), brushHeading_ + dp(53), available - half - dp(8), dp(27))};
        const HWND edits[] = {rescaleWidth_, rescaleHeight_};
        for (int i = 0; i < 2; ++i) {
            const bool visible = tool_ == rescale && fields[i].top >= toolsContent_.top && fields[i].bottom <= toolsContent_.bottom;
            SetWindowPos(edits[i], nullptr, fields[i].left, fields[i].top, width(fields[i]), height(fields[i]),
                         SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        }
    }
    if (selectionScale_) {
        const auto bounds = box(x, brushHeading_ + dp(130), dp(58), dp(27));
        const bool visible = selectionTools && bounds.top >= toolsContent_.top && bounds.bottom <= toolsContent_.bottom;
        EnableWindow(selectionScale_, tab().frame().selection.has_value());
        SetWindowPos(selectionScale_, nullptr, bounds.left, bounds.top, width(bounds), height(bounds),
                     SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
}

void App::layoutToolsScrollbar(int contentHeight) {
    toolsScrollMax_ = std::max(0, contentHeight - height(toolsContent_));
    toolsScroll_ = std::clamp(toolsScroll_, 0, toolsScrollMax_);
    toolsScrollTrack_ = {};
    toolsScrollThumb_ = {};
    if (toolsScrollMax_ > 0 && height(toolsContent_) > dp(12)) {
        toolsScrollTrack_ = box(toolsContent_.right - dp(10), toolsContent_.top + dp(6), dp(10), std::max(dp(1), height(toolsContent_) - dp(12)));
        const int trackHeight = height(toolsScrollTrack_);
        const int thumbHeight = std::clamp(MulDiv(trackHeight, height(toolsContent_), contentHeight), std::min(dp(27), trackHeight), trackHeight);
        const int thumbTop = toolsScrollTrack_.top + MulDiv(toolsScroll_, trackHeight - thumbHeight, toolsScrollMax_);
        toolsScrollThumb_ = box(toolsScrollTrack_.left, thumbTop, width(toolsScrollTrack_), thumbHeight);
    }
}

void App::layoutSelectionTools(int x, int y, int available) {
    const int gap = dp(6);
    transformHeading_ = y + dp(5);
    const auto add = [&](int left, int top, int w, int h, Action action, Icon icon, const wchar_t* name = L"") {
        toolButtons_.push_back({box(left, top, w, h), action, icon, name});
    };
    const int third = (available - 2 * gap) / 3;
    add(x, y + dp(25), third, dp(45), rotateRight, Icon::rotateCw, L"+90°");
    add(x + third + gap, y + dp(25), third, dp(45), rotateLeft, Icon::rotateCcw, L"−90°");
    add(x + 2 * (third + gap), y + dp(25), available - 2 * (third + gap), dp(45), rotateFree, Icon::rotateCw, L"Libre");
    const int half = (available - gap) / 2;
    add(x, y + dp(76), half, dp(31), mirrorHorizontal, Icon::mirrorH, L"Horiz.");
    add(x + half + gap, y + dp(76), available - half - gap, dp(31), mirrorVertical, Icon::mirrorV, L"Vert.");
    add(x + dp(64), y + dp(129), available - dp(64), dp(29), applySelectionScale, Icon::check, L"Appliquer");
}

void App::layoutHistory() {
    const int x = historyPanel_.left + dp(13);
    const int y = historyPanel_.top;
    const int available = width(historyPanel_) - dp(26);
    const int gap = dp(6);
    const auto add = [&](int left, int top, int w, int h, Action action, Icon icon, const wchar_t* name = L"") {
        historyButtons_.push_back({box(left, top, w, h), action, icon, name});
    };
    historyButtons_.clear();
    if (selectionHistory_.size() > selectionsPerPage) {
        add(x + available - dp(41), y + dp(5), dp(19), dp(20), historyPrevious, Icon::left);
        add(x + available - dp(19), y + dp(5), dp(19), dp(20), historyNext, Icon::right);
    }
    const auto end = std::min(historyOffset_ + selectionsPerPage, selectionHistory_.size());
    const int third = (available - 2 * gap) / 3;
    for (auto i = historyOffset_; i < end; ++i) {
        const int column = static_cast<int>(i - historyOffset_);
        add(x + column * (third + gap), y + dp(31), third, dp(51), static_cast<Action>(firstHistory + i), Icon::rectangle);
    }
    add(x, y + dp(88), available, dp(28), useSelectionBrush, Icon::brush, L"Comme pinceau");
}

void App::scrollTools(int offset) {
    const int next = std::clamp(offset, 0, toolsScrollMax_);
    if (toolsScroll_ == next) return;
    toolsScroll_ = next;
    layoutTools();
    invalidate();
}

void App::setTool(Action action) {
    const bool hadSelectionTools = showsSelectionTools();
    if (action != tool_) geometryDraft_.reset();
    tool_ = action;
    if (hadSelectionTools && !showsSelectionTools()) toolsScroll_ = 0;
    layoutTools();
    if (tool_ == magic) scrollTools(0);
    else if (showsSelectionTools() || tool_ == rescale || tool_ == lineTool) scrollTools(toolsScrollMax_);
    if (tool_ == rescale) updateRescaleFields();
}

void App::setBrushSizeFromPointer(LONG x) {
    const LONG start = brushSlider_.left + dp(5);
    const LONG end = brushSlider_.right - dp(5);
    const int absolute = 1 + MulDiv(std::clamp(x, start, end) - start, maxBrushSize - 1, end - start);
    strokeSettings().size = sliderDrag_.move(x, strokeSettings().size, absolute, 1, maxBrushSize, end - start, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
    invalidate();
}

void App::setShiftColorFromPointer(LONG x) {
    const LONG start = shiftColorSlider_.left + dp(5);
    const LONG end = shiftColorSlider_.right - dp(5);
    const int absolute = -180 + MulDiv(std::clamp(x, start, end) - start, 360, end - start);
    shiftColorDegrees_ = sliderDrag_.move(x, shiftColorDegrees_, absolute, -180, 180, end - start, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
    invalidate();
}

int App::resizeEdgesAt(POINT point) const {
    if (tool_ != rescale || !inside(canvas_, point)) return 0;
    const RECT image = imageRect();
    const int margin = dp(7);
    if (point.x < image.left - margin || point.x > image.right + margin ||
        point.y < image.top - margin || point.y > image.bottom + margin) return 0;
    int edges = 0;
    if (std::abs(point.x - image.left) <= margin) edges |= 1;
    if (std::abs(point.x - image.right) <= margin) edges |= 2;
    if ((edges & 3) == 3) edges &= point.x - image.left <= image.right - point.x ? ~2 : ~1;
    if (std::abs(point.y - image.top) <= margin) edges |= 4;
    if (std::abs(point.y - image.bottom) <= margin) edges |= 8;
    if ((edges & 12) == 12) edges &= point.y - image.top <= image.bottom - point.y ? ~8 : ~4;
    return edges;
}

int App::selectionResizeEdgesAt(POINT point) const {
    if ((!isMarqueeTool(tool_) && tool_ != hand) || !tab().frame().selection || !inside(canvas_, point)) return 0;
    const auto& selection = *tab().frame().selection;
    const auto& sprite = tab().frame().editor.sprite();
    const auto image = imageRect();
    const int left = image.left + MulDiv(selection.left, width(image), sprite.width);
    const int right = image.left + MulDiv(selection.right, width(image), sprite.width);
    const int top = image.top + MulDiv(selection.top, height(image), sprite.height);
    const int bottom = image.top + MulDiv(selection.bottom, height(image), sprite.height);
    const int xs[] = {left, (left + right) / 2, right};
    const int ys[] = {top, (top + bottom) / 2, bottom};
    int best = 0;
    int bestDistance = dp(8) * dp(8) * 2 + 1;
    for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) {
        if (x == 1 && y == 1) continue;
        const int dx = std::abs(point.x - xs[x]);
        const int dy = std::abs(point.y - ys[y]);
        const int distance = dx * dx + dy * dy;
        if (dx <= dp(7) && dy <= dp(7) && distance < bestDistance) {
            bestDistance = distance;
            best = (x == 0 ? 1 : x == 2 ? 2 : 0) | (y == 0 ? 4 : y == 2 ? 8 : 0);
        }
    }
    return best;
}

std::optional<FloatingPaste> App::selectionResizeSource() const {
    const auto& frame = tab().frame();
    if (!frame.selection) return {};
    if (floatingPaste_) return floatingPaste_;
    auto pixels = copyPixels(frame.editor.sprite(), *frame.selection);
    if (!pixels) return {};
    Sprite background = frame.editor.sprite();
    const auto clipped = frame.selection->clippedTo(background.width, background.height);
    if (!clipped) return {};
    for (int y = clipped->top; y < clipped->bottom; ++y)
        for (int x = clipped->left; x < clipped->right; ++x)
            if (clipped->contains(x, y)) background.pixels[static_cast<std::size_t>(y) * background.width + x] = 0;
    return FloatingPaste{std::move(background), std::move(*pixels), {clipped->left, clipped->top}};
}

void App::applySelectionResize(int width, int height) {
    const auto source = selectionResizeSource();
    if (!source) return;
    auto result = resizePaste(*source, width, height, source->origin);
    if (!result) {
        notice_ = L"Impossible de redimensionner cette sélection.";
        invalidate();
        return;
    }
    auto& frame = tab().frame();
    const auto previousSelection = frame.selection;
    const auto previousRevision = frame.editor.revision();
    frame.editor.beginEdit();
    frame.editor.previewPasteOn(result->background, result->pixels, result->origin, result->mirrorH, result->mirrorV);
    frame.selection = result->pixels.shape.translated(result->origin).clippedTo(result->background.width, result->background.height);
    if (frame.editor.finishEdit()) {
        if (frame.selectionRevisions.size() > 128) frame.selectionRevisions.clear();
        frame.selectionRevisions[previousRevision] = previousSelection;
        frame.selectionRevisions[frame.editor.revision()] = frame.selection;
        updateTitle();
    }
    floatingPaste_ = std::move(result);
    if (selectionScale_) SetWindowTextW(selectionScale_, L"100");
    rememberSelection();
    invalidate(true);
}

void App::applySelectionPercentage() {
    const auto percent = readDecimal(hwnd_, ID_SELECTION_SCALE, 1, 1600);
    const auto source = selectionResizeSource();
    if (!percent || !source) {
        notice_ = L"Saisissez un pourcentage entre 1 et 1 600.";
        invalidate();
        return;
    }
    const int width = std::max(1, MulDiv(source->pixels.image.width, *percent, 100));
    const int height = std::max(1, MulDiv(source->pixels.image.height, *percent, 100));
    if (width > maxSpriteSize || height > maxSpriteSize) {
        notice_ = L"La sélection ne peut pas dépasser 16 384 pixels par côté.";
        invalidate();
        return;
    }
    applySelectionResize(width, height);
}

void App::updateRescaleFields() {
    if (!rescaleWidth_ || !rescaleHeight_) return;
    const auto& sprite = tab().frame().editor.sprite();
    SetWindowTextW(rescaleWidth_, std::to_wstring(sprite.width).c_str());
    SetWindowTextW(rescaleHeight_, std::to_wstring(sprite.height).c_str());
}

void App::applySpriteRescale() {
    const auto w = readDecimal(hwnd_, ID_RESCALE_WIDTH, 1, maxSpriteSize);
    const auto h = readDecimal(hwnd_, ID_RESCALE_HEIGHT, 1, maxSpriteSize);
    if (!w || !h) {
        notice_ = L"Saisissez des dimensions entre 1 et 16 384 pixels.";
        invalidate();
        return;
    }
    auto& frame = tab().frame();
    if (*w == frame.editor.sprite().width && *h == frame.editor.sprite().height) return;
    floatingPaste_.reset();
    frame.selection.reset();
    frame.beginResize();
    frame.previewResize(*w, *h);
    if (frame.finishResize()) updateTitle();
    updateRescaleFields();
    notice_ = L"Sprite redimensionné.";
    invalidate(true);
}

App::Gesture App::splitterAt(POINT point) const {
    if (inside(folderSplitter_, point)) return Gesture::resizeFolder;
    if (inside(toolsSplitter_, point)) return Gesture::resizeTools;
    return Gesture::idle;
}

void App::resizePanel(POINT point) {
    const int oldFolderWidth = folderWidth_, oldToolsWidth = toolsWidth_;
    const int delta = point.x - dragStart_.x;
    const auto available = width(client_) - width(folderSplitter_) - width(toolsSplitter_) - dp(minCanvasWidth);
    if (gesture_ == Gesture::resizeFolder) {
        const int limit = std::max(dp(minFolderWidth), available - dp(toolsWidth_));
        folderWidth_ = MulDiv(std::clamp(dragValue_ + delta, dp(minFolderWidth), limit), 96, dpi_);
    } else {
        const int limit = std::max(dp(minToolsWidth), available - dp(folderWidth_));
        toolsWidth_ = MulDiv(std::clamp(dragValue_ - delta, dp(minToolsWidth), limit), 96, dpi_);
    }
    if (folderWidth_ == oldFolderWidth && toolsWidth_ == oldToolsWidth) return;
    layout();
    pointerPixel_.reset();
    invalidate();
}

bool App::enabled(Action action) const {
    if (action == addLayer) return tab().frame().layers.size() < 5;
    if (action == deleteLayer) return tab().frame().layers.size() > 1;
    if (action == undo) return tab().frameHistory.canUndo(tab().frames) || tab().frame().canRestoreMerge(true) || tab().frame().editor.canUndo();
    if (action == redo) return tab().frameHistory.canRedo(tab().frames) || tab().frame().canRestoreMerge(false) || tab().frame().editor.canRedo();
    if (action == zoomOut) return tab().zoom > canvas_view::minZoom;
    if (action == zoomIn) return tab().zoom < canvas_view::maxZoom;
    if (action == brushSmaller) return usesStrokeSize() && strokeSettings().size > 1;
    if (action == brushLarger) return usesStrokeSize() && strokeSettings().size < maxBrushSize;
    if (action == copySelection || action == useSelectionBrush || action == applySelectionScale || (action >= rotateLeft && action <= mirrorVertical)) {
        return tab().frame().selection.has_value();
    }
    if (action == togglePlayback || action == stopPlayback || action == previousFrame || action == nextFrame) return tab().frames.size() > 1;
    if (action == fpsDown) return tab().fps > 1;
    if (action == fpsUp) return tab().fps < 60;
    if (action == scrollTabsLeft) return firstTab_ > 0;
    if (action == scrollTabsRight) return firstTab_ + tabButtons_.size() < tabs_.size();
    if (action == historyPrevious) return historyOffset_ > 0;
    if (action == historyNext) return historyOffset_ + selectionsPerPage < selectionHistory_.size();
    return true;
}

Action App::hit(POINT point) const {
    if (gridPanelOpen_ && inside(gridPanelRect_, point)) {
        if (inside(gridVisibleRect_, point)) return gridToggleVisible;
        if (inside(gridSnapRect_, point)) return gridToggleSnap;
        for (std::size_t i = 0; i < gridColorSwatches_.size(); ++i)
            if (inside(gridColorSwatches_[i], point)) return static_cast<Action>(firstGridColor + i);
        return gridPanel;
    }
    for (const auto& button : buttons_) {
        if (inside(button.rect, point)) return button.action;
    }
    if (tabsOverflow_) {
        for (const auto& button : tabArrows_) if (inside(button.rect, point)) return button.action;
    }
    if (height(addFrameRect_) > 0 && inside(addFrameRect_, point)) return addFrame;
    if (inside(layersPanel_, point)) {
        const int right = layersPanel_.right - dp(13);
        if (inside(box(right - dp(54), layersPanel_.top + dp(3), dp(24), dp(23)), point)) return addLayer;
        if (inside(box(right - dp(26), layersPanel_.top + dp(3), dp(24), dp(23)), point)) return deleteLayer;
        const int row = (point.y - layersPanel_.top - dp(30)) / dp(26);
        if (point.y >= layersPanel_.top + dp(30) && row >= 0 && row < static_cast<int>(tab().frame().layers.size())) {
            const auto index = tab().frame().layers.size() - 1 - static_cast<std::size_t>(row);
            const auto eye = box(right - dp(32), layersPanel_.top + dp(30) + row * dp(26), dp(32), dp(23));
            const auto layer = box(layersPanel_.left + dp(13), layersPanel_.top + dp(30) + row * dp(26), width(layersPanel_) - dp(64), dp(23));
            if (inside(eye, point)) return static_cast<Action>(firstLayerVisibility + index);
            if (inside(layer, point)) return static_cast<Action>(firstLayer + index);
            return none;
        }
        return none;
    }
    if (inside(historyPanel_, point)) {
        for (const auto& button : historyButtons_) if (inside(button.rect, point)) return button.action;
    }
    if (!inside(toolsContent_, point)) return none;
    for (const auto& button : toolButtons_) if (inside(button.rect, point)) return button.action;
    for (std::size_t i = 0; i < swatches_.size(); ++i) {
        if (inside(swatches_[i], point)) return static_cast<Action>(firstSwatch + i);
    }
    if (inside(colorBounds_[0], point)) return choosePrimary;
    if (inside(colorBounds_[1], point)) return chooseSecondary;
    return none;
}

std::optional<TabHit> App::hitTab(POINT point) const {
    for (const auto& tab : tabButtons_) {
        if (inside(tab.bounds, point)) return TabHit{tab.index, inside(tab.close, point)};
    }
    return {};
}

std::optional<std::size_t> App::hitFrame(POINT point) const {
    for (const auto& button : frameButtons_) if (inside(button.bounds, point)) return button.index;
    return {};
}

void App::drawButton(Painter p, const Button& button) const {
    const bool active = (button.action == gridToggleVisible && grid_.visible) || (button.action == gridToggleSnap && grid_.snap) || (button.action == toggleShiftColor && shiftColorEnabled_) || (button.action == brushMirrorH && brushMirrorH_) || (button.action == brushMirrorV && brushMirrorV_) || (button.action == gridMenu && grid_.visible) || (button.action == toggleCenter && grid_.center) || (button.action == toggleSpritePreviews && spritePreviewsVisible_) || button.action == tool_ || (button.action == zoomActual && tab().zoom == actualSize) ||
                        (button.action == toggleLoop && tab().loop) ||
                        (button.action == openMenu_) ||
                        (button.action == brushRound && brushSettings_.shape == BrushShape::round) ||
                        (button.action == brushSquare && brushSettings_.shape == BrushShape::square);
    const bool over = hovered_ == button.action && enabled(button.action);
    const bool toolButton = (button.action >= brush && button.action <= geometryTool) || isShapeTool(button.action);
    const COLORREF background = active ? theme.accentBg : (over ? theme.hover : theme.surface);
    const COLORREF edge = active ? theme.accent : (over ? theme.disabled : theme.divider);
    if (!toolButton || active || over) p.rounded(button.rect, background, edge, dp(8));
    if (pressed_ == button.action && over) {
        RECT inner = button.rect;
        InflateRect(&inner, -1, -1);
        p.rounded(inner, active ? theme.accentBg : theme.panel, edge, dp(7));
    }
    const COLORREF tint = !enabled(button.action) ? theme.disabled : (active ? theme.accent : theme.ink);
    if (button.action == toggleLoop) {
        p.text(button.rect, L"Boucle", normal_, tint, DT_CENTER);
        return;
    }
    if (button.action == stopPlayback) {
        const int size = dp(11);
        p.fill(box(button.rect.left + (width(button.rect) - size) / 2,
                   button.rect.top + (height(button.rect) - size) / 2, size, size), tint);
        return;
    }
    if (button.action >= rotateLeft && button.action <= rotateFree) {
        drawIcon(p, button.icon, button.rect.left + (width(button.rect) - dp(18)) / 2, button.rect.top + dp(5), dp(18), tint);
        p.text(box(button.rect.left, button.rect.top + dp(24), width(button.rect), dp(18)), button.label, normal_, tint, DT_CENTER);
        return;
    }

    if (button.action == fileMenu || button.action == toolsMenu) {
        p.text(box(button.rect.left + dp(12), button.rect.top, dp(53), height(button.rect)), button.label, bold_, tint);
        drawIcon(p, button.icon, button.rect.right - dp(23), button.rect.top + (height(button.rect) - dp(15)) / 2, dp(15), tint);
        return;
    }
    const int iconSize = dp(19);
    const bool hasLabel = button.label[0] != L'\0';
    const int iconX = button.rect.left + (hasLabel ? dp(9) : (width(button.rect) - iconSize) / 2);
    const int iconY = button.rect.top + (height(button.rect) - iconSize) / 2;
    if (button.action == circleFilled || button.action == rectangleFilled) {
        const auto mark = box(iconX + dp(2), iconY + dp(2), dp(15), dp(15));
        if (button.action == circleFilled) p.rounded(mark, tint, tint, dp(15)); else p.fill(mark, tint);
    } else drawIcon(p, button.icon, iconX, iconY, iconSize, tint);
    if (hasLabel) {
        RECT textBounds = button.rect;
        textBounds.left += dp(32);
        textBounds.right -= dp(toolButton && !isShapeTool(button.action) ? 22 : 5);
        p.text(textBounds, button.label, active ? bold_ : normal_, tint, button.action == chooseFolder ? DT_PATH_ELLIPSIS : (DT_LEFT | DT_END_ELLIPSIS));
    }
    if (button.action >= brush && button.action <= geometryTool) {
        const auto& tool = toolList[button.action - brush];
        p.text(box(button.rect.right - dp(22), button.rect.top, dp(15), height(button.rect)),
               std::wstring(1, tool.key), mono_, active ? theme.accent : theme.muted, DT_CENTER);
    }
}

void App::drawFiles(const DRAWITEMSTRUCT& item) const {
    if (item.itemID >= files_.size()) return;
    const auto& file = files_[item.itemID];
    Painter p{item.hDC};
    const bool selected = selectedFiles_.contains(file.path);
    const bool dropping = fileDragging_ && folderDropIndex_ && *folderDropIndex_ == item.itemID;
    p.fill(item.rcItem, dropping ? theme.accentBg : (selected ? theme.surface : (fileHover_ == item.itemID ? theme.hover : theme.panel)));
    if (selected) p.fill(box(item.rcItem.left, item.rcItem.top + dp(3), dp(2), height(item.rcItem) - dp(6)), theme.accent);
    const int indent = dp(15 * file.depth);
    if (file.expandable) drawIcon(p, file.expanded ? Icon::down : Icon::right,
                                  item.rcItem.left + indent + dp(3), item.rcItem.top + (height(item.rcItem) - dp(12)) / 2, dp(12), theme.muted);
    drawIcon(p, file.icon, item.rcItem.left + indent + dp(19), item.rcItem.top + (height(item.rcItem) - dp(16)) / 2, dp(16), file.icon == Icon::file ? theme.muted : theme.accent);
    RECT textBounds = item.rcItem;
    textBounds.left += indent + dp(42);
    textBounds.right -= dp(7);
    if (file.parent) p.text(textBounds, file.name, normal_, theme.ink);
    else p.rawText(textBounds, file.name, normal_, theme.ink);
}

void App::paintFolderList(HWND list) {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(list, &paint);
    RECT bounds{};
    GetClientRect(list, &bounds);
    const auto buffer = CreateCompatibleDC(dc);
    const auto bitmap = CreateCompatibleBitmap(dc, width(bounds), height(bounds));
    const auto previous = buffer && bitmap ? SelectObject(buffer, bitmap) : nullptr;
    const auto target = previous ? buffer : dc;
    Painter{target}.fill(bounds, theme.panel);
    const auto start = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    for (auto index = start; index >= 0 && static_cast<std::size_t>(index) < files_.size(); ++index) {
        DRAWITEMSTRUCT item{};
        if (SendMessageW(list, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&item.rcItem)) == LB_ERR ||
            item.rcItem.top >= bounds.bottom) break;
        item.hDC = target;
        item.itemID = static_cast<UINT>(index);
        item.itemState = 0;
        drawFiles(item);
    }
    if (previous) {
        BitBlt(dc, 0, 0, width(bounds), height(bounds), buffer, 0, 0, SRCCOPY);
        SelectObject(buffer, previous);
    }
    if (bitmap) DeleteObject(bitmap);
    if (buffer) DeleteDC(buffer);
    EndPaint(list, &paint);
}

void App::setFileHover(std::optional<std::size_t> index) {
    if (fileHover_ == index) return;
    fileHover_ = index;
    filePreview_.reset();
    filePreviewReady_ = false;
    if (index && *index < files_.size()) {
        auto source = files_[*index].path;
        if (files_[*index].icon == Icon::film) {
            std::wstring error;
            const auto paths = animationPaths(source, error);
            if (!paths.empty()) source = paths.front();
            else source.clear();
        }
        if (!source.empty()) filePreview_ = readPngThumbnail(source, dp(166));
        filePreviewReady_ = true;
    }
    if (list_) InvalidateRect(list_, nullptr, FALSE);
    invalidate();
}

void App::updateFileHover(POINT point) {
    const auto hit = SendMessageW(list_, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
    const std::size_t index = LOWORD(hit);
    RECT row{};
    if (HIWORD(hit) == 0 && index < files_.size() && (files_[index].icon == Icon::file || files_[index].icon == Icon::film) &&
        SendMessageW(list_, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) != LB_ERR && inside(row, point)) {
        setFileHover(index);
    } else {
        setFileHover({});
    }
}


void App::drawFilePreview(Painter p) {
    if (!fileHover_ || !filePreviewReady_) return;
    RECT row{};
    if (SendMessageW(list_, LB_GETITEMRECT, *fileHover_, reinterpret_cast<LPARAM>(&row)) == LB_ERR) return;
    MapWindowPoints(list_, hwnd_, reinterpret_cast<POINT*>(&row), 2);
    const int cardWidth = dp(194);
    const int cardHeight = dp(filePreview_ ? 203 : 67);
    const int top = std::clamp<int>(row.top, workspace_.top + dp(5),
                                   std::max<int>(workspace_.top + dp(5), workspace_.bottom - cardHeight - dp(6)));
    const int x = workspace_.left + dp(7);
    const auto card = box(x, top, cardWidth, cardHeight);
    p.rounded(box(x + dp(3), top + dp(4), cardWidth, cardHeight), theme.shadow, theme.shadow, dp(12));
    p.rounded(card, theme.surface, theme.divider, dp(12));
    drawIcon(p, Icon::file, x + dp(10), top + dp(8), dp(15), theme.accent);
    p.rawText(box(x + dp(31), top + dp(4), cardWidth - dp(41), dp(23)), files_[*fileHover_].name, bold_, theme.ink);
    if (!filePreview_) {
        p.text(box(x + dp(11), top + dp(31), cardWidth - dp(22), dp(25)), L"Aperçu indisponible", normal_, theme.muted);
        return;
    }

    const auto pane = box(x + dp(9), top + dp(32), cardWidth - dp(18), dp(140));
    p.fill(pane, theme.stage);
    p.frame(pane, theme.divider);
    drawSpriteThumbnail(p, pane, filePreview_->image);
    p.text(box(x + dp(10), top + dp(174), cardWidth - dp(20), dp(24)),
           std::to_wstring(filePreview_->width) + L" × " + std::to_wstring(filePreview_->height) + L" px", mono_, theme.muted, DT_CENTER);
}

void App::drawSpriteThumbnail(Painter p, RECT pane, const Sprite& image) {
    const double fit = std::min(static_cast<double>(width(pane) - 2) / image.width,
                                static_cast<double>(height(pane) - 2) / image.height);
    const double scale = fit < 1 ? fit : std::floor(fit);
    const int w = std::max(1, static_cast<int>(image.width * scale));
    const int h = std::max(1, static_cast<int>(image.height * scale));
    filePreviewPixels_.resize(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        for (int col = 0; col < w; ++col) {
            const int sx = static_cast<int>(static_cast<std::int64_t>(col) * image.width / w);
            const int sy = static_cast<int>(static_cast<std::int64_t>(y) * image.height / h);
            const auto back = canvas_view::checkerLight(sx, sy) ? theme.checkerLight : theme.checkerDark;
            filePreviewPixels_[static_cast<std::size_t>(y) * w + col] = compositePixel(image.at({sx, sy}), back);
        }
    }
    drawPixels(p.dc, box(pane.left + (width(pane) - w) / 2, pane.top + (height(pane) - h) / 2, w, h), filePreviewPixels_.data());
}

void App::showCommandMenu(Action action) {
    const auto anchorButton = std::find_if(buttons_.begin(), buttons_.end(), [action](const Button& button) { return button.action == action; });
    if (anchorButton == buttons_.end()) return;
    const auto commands = action == fileMenu ? std::span<const MenuEntry>(fileCommands) : std::span<const MenuEntry>(toolsCommands);
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    MENUINFO menuInfo{};
    menuInfo.cbSize = sizeof(menuInfo);
    menuInfo.fMask = MIM_STYLE | MIM_BACKGROUND;
    menuInfo.dwStyle = MNS_NOCHECK;
    menuInfo.hbrBack = listBrush_;
    SetMenuInfo(menu, &menuInfo);
    for (UINT i = 0; i < commands.size(); ++i) {
        const auto& command = commands[i];
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_DATA | MIIM_STRING;
        item.fType = MFT_OWNERDRAW;
        item.wID = command.action;
        item.dwItemData = reinterpret_cast<ULONG_PTR>(&command);
        item.dwTypeData = const_cast<PWSTR>(command.label);
        InsertMenuItemW(menu, i, TRUE, &item);
    }
    const auto bounds = anchorButton->rect;
    POINT anchor{bounds.left, bounds.bottom + dp(5)};
    ClientToScreen(hwnd_, &anchor);
    openMenu_ = action;
    invalidate();
    UpdateWindow(hwnd_);
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
                                        anchor.x, anchor.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    openMenu_ = none;
    if (command) perform(static_cast<Action>(command));
}

unsigned App::showContextMenu(POINT point, std::span<const MenuEntry> entries, unsigned disabled) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    MENUINFO info{};
    info.cbSize = sizeof(info); info.fMask = MIM_STYLE | MIM_BACKGROUND;
    info.dwStyle = MNS_NOCHECK; info.hbrBack = listBrush_;
    SetMenuInfo(menu, &info);
    for (UINT i = 0; i < entries.size(); ++i) {
        const auto& command = entries[i];
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_DATA | MIIM_STRING | MIIM_STATE;
        item.fType = MFT_OWNERDRAW; item.wID = command.action;
        item.dwItemData = reinterpret_cast<ULONG_PTR>(&command);
        item.dwTypeData = const_cast<PWSTR>(command.label);
        item.fState = command.action == disabled ? MFS_DISABLED : MFS_ENABLED;
        InsertMenuItemW(menu, i, TRUE, &item);
    }
    const auto selected = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    return selected;
}

void App::showTabMenu(std::size_t index, POINT point) {
    if (index >= tabs_.size()) return;
    constexpr std::array entries{
        MenuEntry{static_cast<Action>(1), Icon::editColor, L"Renommer…", L"F2"},
        MenuEntry{static_cast<Action>(2), Icon::close, L"Fermer l’onglet", L""},
    };
    ClientToScreen(hwnd_, &point);
    const auto selected = showContextMenu(point, entries);
    if (selected == 1) renameTab(index);
    else if (selected == 2) closeDocument(index);
}

void App::drawMenuItem(const DRAWITEMSTRUCT& item) const {
    const auto& command = *reinterpret_cast<const MenuEntry*>(item.itemData);
    Painter p{item.hDC};
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool separator = command.action == preferences || command.action == quitApp;
    auto content = item.rcItem;
    p.fill(content, theme.listBg);
    if (separator) {
        p.fill(box(content.left + dp(7), content.top + dp(3), width(content) - dp(14), 1), theme.divider);
        content.top += dp(7);
    }
    if (selected) {
        auto selection = content;
        InflateRect(&selection, -dp(3), -1);
        p.rounded(selection, theme.accentBg, theme.accentBg, dp(7));
    }
    drawIcon(p, command.icon, content.left + dp(10), content.top + (height(content) - dp(17)) / 2,
             dp(17), selected ? theme.accent : theme.muted);
    const bool disabled = (item.itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
    const int reserved = command.key[0] ? dp(115) : dp(44);
    p.text(box(content.left + dp(36), content.top, width(content) - reserved, height(content)), command.label, normal_, disabled ? theme.disabled : theme.ink);
    if (command.key[0]) p.text(box(content.right - dp(92), content.top, dp(78), height(content)), command.key, mono_, theme.muted, DT_RIGHT);
}

void App::drawTabs(Painter p) const {
    p.header({workspace_.left, workspace_.top, workspace_.right, canvas_.top});
    for (const auto& button : tabButtons_) {
        const bool current = button.index == activeTab_;
        const bool over = hoveredTab_ && hoveredTab_->index == button.index;
        const auto& doc = tabs_[button.index];
        const RECT bounds = button.bounds;
        const int centerY = bounds.top + height(bounds) / 2;
        const auto face = current ? theme.surface : (over ? theme.hover : theme.panel);
        p.rounded(bounds, face, theme.divider, dp(8));
        if (current) p.fill(box(bounds.left + dp(6), bounds.bottom - dp(2), width(bounds) - dp(12), dp(2)), theme.accent);
        drawIcon(p, doc.animation ? Icon::folder : Icon::file, bounds.left + dp(8), centerY - dp(8), dp(16), current ? theme.accent : theme.muted);
        const int textX = bounds.left + dp(30);
        if (doc.dirty()) {
            p.rounded(box(button.close.left - dp(9), centerY - dp(3), dp(6), dp(6)), theme.accent, theme.accent, dp(6));
        }
        p.rawText(box(textX, bounds.top, button.close.left - textX - dp(doc.dirty() ? 13 : 3), height(bounds)),
               doc.name(), current ? bold_ : normal_, current ? theme.ink : theme.muted);
        const bool closeOver = over && hoveredTab_->close;
        if (closeOver) p.rounded(button.close, theme.accentBg, theme.accentBg, dp(5));
        drawIcon(p, Icon::close, button.close.left + dp(3), button.close.top + dp(3), dp(14), closeOver ? theme.accent : theme.muted);
    }
    if (tabsOverflow_) {
        for (const auto& button : tabArrows_) drawButton(p, button);
    }
    const auto& sprite = tab().frame().editor.sprite();
    p.text(box(workspace_.right - dp(175), workspace_.top, dp(161), dp(46)),
           std::to_wstring(sprite.width) + L" × " + std::to_wstring(sprite.height) + L" px", mono_, theme.muted, DT_RIGHT);
}

void App::drawTimeline(Painter p) {
    if (!tab().animation) return;
    p.header(timeline_);
    p.fill(box(timeline_.left, timeline_.top, width(timeline_), 1), theme.divider);
    p.text(box(timeline_.left + dp(36), timeline_.top + dp(45), dp(55), dp(27)),
           std::to_wstring(tab().fps) + L" FPS", mono_, theme.ink, DT_CENTER);
    const auto position = std::to_wstring(tab().currentFrame) + L" / " + std::to_wstring(tab().frames.size() - 1);
    p.text(box(timeline_.left + dp(118), timeline_.top + dp(45), dp(100), dp(27)), position, mono_, theme.muted, DT_CENTER);
    if (height(addFrameRect_) > 0) drawButton(p, {addFrameRect_, addFrame, Icon::plus, L""});
    for (const auto& button : frameButtons_) {
        const auto bounds = button.bounds;
        const bool current = button.index == tab().currentFrame;
        const auto& frame = tab().frames[button.index];
        p.rounded(bounds, current ? theme.accentBg : (hoveredFrame_ == button.index ? theme.hover : theme.surface),
                  current ? theme.accent : theme.divider, dp(7));
        const auto inset = dp(5);
        const auto thumb = box(bounds.left + inset, bounds.top + inset, width(bounds) - 2 * inset, dp(43));
        p.fill(thumb, theme.stage);
        drawSpriteThumbnail(p, thumb, frame.thumbnail(width(thumb), height(thumb)));
        p.text(box(bounds.left, bounds.top + dp(48), width(bounds), dp(17)),
               frame.path.empty() ? L"0" : frame.path.stem().native(), mono_, current ? theme.accent : theme.muted, DT_CENTER);
        if (frame.dirty()) {
            const auto dot = box(bounds.right - dp(12), bounds.bottom - dp(12), dp(5), dp(5));
            p.rounded(dot, theme.accent, theme.accent, dp(5));
        }
    }
}

void App::paintWindow(HDC dc) {
    if (width(client_) <= 0 || height(client_) <= 0) return;
    if (!bufferDc_) bufferDc_ = CreateCompatibleDC(dc);
    if (width(client_) != bufferWidth_ || height(client_) != bufferHeight_) {
        const auto next = CreateCompatibleBitmap(dc, width(client_), height(client_));
        if (next && bufferDc_) {
            const auto previous = SelectObject(bufferDc_, next);
            if (buffer_) DeleteObject(buffer_);
            else originalBitmap_ = previous;
            buffer_ = next;
            bufferWidth_ = width(client_);
            bufferHeight_ = height(client_);
        }
    }
    if (!buffer_ || width(client_) != bufferWidth_ || height(client_) != bufferHeight_) {
        drawInterface(Painter{dc});
        return;
    }
    drawInterface(Painter{bufferDc_});
    BitBlt(dc, 0, 0, bufferWidth_, bufferHeight_, bufferDc_, 0, 0, SRCCOPY);
}

void App::drawSplitter(Painter p, RECT bounds, Gesture side) const {
    const bool active = hoveredSplitter_ == side || gesture_ == side;
    const int x = bounds.left + width(bounds) / 2;
    const int y = bounds.top + height(bounds) / 2;
    p.fill(bounds, active ? theme.accentBg : theme.header);
    p.fill(box(x, bounds.top, 1, height(bounds)), active ? theme.accent : theme.divider);
    p.rounded(box(x - dp(2), y - dp(16), dp(5), dp(32)), active ? theme.accent : theme.disabled,
              active ? theme.accent : theme.disabled, dp(5));
}

void App::drawTools(Painter p) const {
    const int saved = SaveDC(p.dc);
    IntersectClipRect(p.dc, toolsContent_.left, toolsContent_.top, toolsContent_.right, toolsContent_.bottom);
    const int x = toolsPanel_.left + dp(13);
    const int available = width(toolsPanel_) - dp(26);
    p.text(box(x, paletteHeading_, available, dp(23)), L"Palette", bold_, theme.ink);
    for (std::size_t i = 0; i < palette.size(); ++i) {
        const bool primary = activeColors_[0] == palette[i];
        const bool secondary = activeColors_[1] == palette[i];
        const bool over = hovered_ == static_cast<Action>(firstSwatch + i);
        RECT ring = swatches_[i];
        InflateRect(&ring, dp(2), dp(2));
        if (primary || secondary || over) p.frame(ring, primary ? theme.accent : (secondary ? theme.secondaryAccent : theme.ink));
        if (primary && secondary) p.fill(box(ring.left, ring.bottom - 1, width(ring), 1), theme.secondaryAccent);
        drawSwatch(p, swatches_[i], palette[i]);
        p.frame(swatches_[i], theme.divider);
    }
    for (std::size_t slot = 0; slot < colorBounds_.size(); ++slot) {
        const auto bounds = colorBounds_[slot];
        const bool secondary = slot == 1;
        const auto tint = secondary ? theme.secondaryAccent : theme.accent;
        const bool over = hovered_ == (secondary ? chooseSecondary : choosePrimary);
        p.rounded(bounds, over ? theme.hover : (secondary ? theme.secondaryBg : theme.accentBg), tint, dp(8));
        const bool compact = width(bounds) < dp(88);
        p.text(box(bounds.left + dp(7), bounds.top + dp(4), width(bounds) - dp(24), dp(18)),
               secondary ? (compact ? L"Droit" : L"Clic droit") : (compact ? L"Gauche" : L"Clic gauche"), normal_, tint);
        const auto pixel = activeColors_[slot];
        const int swatch = dp(compact ? 13 : 17);
        const auto sample = box(bounds.left + dp(7), bounds.top + dp(28), swatch, dp(16));
        drawSwatch(p, sample, pixel);
        p.frame(sample, theme.divider);
        auto code = pixel == 0 ? L"Alpha 0" : colorName(pixel);
        if (pixel != 0 && (pixel >> 24) < 255) code.erase(0, 1);
        const int codeLeft = dp(11) + swatch;
        p.text(box(bounds.left + codeLeft, bounds.top + dp(26), width(bounds) - codeLeft - dp(4), dp(20)),
               code, mono_, theme.ink);
        drawIcon(p, Icon::editColor, bounds.right - dp(14), bounds.top + dp(7), dp(10), tint);
    }

    p.fill(box(x, toolsHeading_ - dp(6), available, 1), theme.divider);
    p.text(box(x, toolsHeading_, available, dp(23)), L"Outils", bold_, theme.ink);

    if (tool_ == rescale) {
        p.fill(box(x, brushHeading_, available, 1), theme.divider);
        p.text(box(x, brushHeading_ + dp(5), available, dp(23)), L"Taille du sprite", bold_, theme.ink);
        const int half = (available - dp(8)) / 2;
        p.text(box(x, brushHeading_ + dp(29), half, dp(20)), L"Largeur (px)", normal_, theme.muted);
        p.text(box(x + half + dp(8), brushHeading_ + dp(29), half, dp(20)), L"Hauteur (px)", normal_, theme.muted);
    } else if (showsSelectionTools()) {
        p.fill(box(x, transformHeading_ - dp(5), available, 1), theme.divider);
        p.text(box(x, transformHeading_, available, dp(20)), L"Sélection", bold_, theme.ink);
        p.text(box(x, brushHeading_ + dp(108), available, dp(20)), L"Redimensionner (%)", normal_, theme.muted);
    } else if (tool_ == brush && brushSettings_.custom) {
        const auto& brushMask = *brushSettings_.custom;
        p.fill(box(x, brushHeading_, available, 1), theme.divider);
        p.text(box(x, brushHeading_ + dp(5), available, dp(23)),
               L"Pinceau " + std::to_wstring(brushMask.right - brushMask.left) + L" × " +
               std::to_wstring(brushMask.bottom - brushMask.top) + L" px", bold_, theme.ink);
    } else if (usesStrokeSize()) {
        p.fill(box(x, brushHeading_, available, 1), theme.divider);
        const auto name = tool_ == eraser ? L"Taille de la gomme" : (tool_ == lineTool ? L"Épaisseur de la ligne" : L"Taille du pinceau");
        p.text(box(x, brushHeading_ + dp(5), available - dp(54), dp(23)),
               available < dp(180) ? L"Taille" : name, bold_, theme.ink);
        const auto size = strokeSettings().size;
        p.text(box(x + available - dp(52), brushHeading_ + dp(5), dp(52), dp(23)),
               std::to_wstring(size) + L" px", mono_, theme.accent, DT_RIGHT);
        const int left = brushSlider_.left + dp(5);
        const int span = width(brushSlider_) - dp(5) * 2;
        const int y = brushSlider_.top + height(brushSlider_) / 2;
        const int knob = left + MulDiv(size - 1, span, maxBrushSize - 1);
        p.rounded(box(left, y - dp(2), span, dp(4)), theme.divider, theme.divider, dp(4));
        p.fill(box(left, y - 1, knob - left, 2), theme.accent);
        p.rounded(box(knob - dp(5), y - dp(7), dp(11), dp(14)), theme.accent, theme.accent, dp(6));
    }
    if (tool_ == brush) {
        const int left = shiftColorSlider_.left + dp(5);
        const int span = width(shiftColorSlider_) - dp(10);
        const int y = shiftColorSlider_.top + height(shiftColorSlider_) / 2;
        const int knob = left + MulDiv(shiftColorDegrees_ + 180, span, 360);
        p.rounded(box(left, y - dp(2), span, dp(4)), theme.divider, theme.divider, dp(4));
        p.rounded(box(knob - dp(5), y - dp(7), dp(11), dp(14)), theme.accent, theme.accent, dp(6));
        p.text(box(x + available - dp(60), shiftColorSlider_.top, dp(60), dp(27)),
               (shiftColorDegrees_ > 0 ? L"+" : L"") + std::to_wstring(shiftColorDegrees_) + L"°", mono_, theme.accent, DT_RIGHT);
    }
    for (const auto& button : toolButtons_) drawButton(p, button);
    drawToolsScrollbar(p);
    if (saved) RestoreDC(p.dc, saved);
}

void App::drawToolsScrollbar(Painter p) const {
    if (height(toolsScrollTrack_) > 0) {
        const auto track = toolsScrollTrack_;
        const auto thumb = toolsScrollThumb_;
        p.fill(box(track.left + dp(4), track.top, dp(2), height(track)), theme.divider);
        const auto tint = gesture_ == Gesture::scrollTools ? theme.accent : theme.disabled;
        p.rounded(box(thumb.left + dp(3), thumb.top, dp(4), height(thumb)), tint, tint, dp(4));
    }
}

void App::drawHistory(Painter p) const {
    const int x = historyPanel_.left + dp(13);
    const int y = historyPanel_.top;
    const int available = width(historyPanel_) - dp(26);
    const int headingWidth = available - (selectionHistory_.size() > selectionsPerPage ? dp(49) : 0);
    p.fill(box(historyPanel_.left, y, width(historyPanel_), 1), theme.divider);
    p.text(box(x, y + dp(4), headingWidth, dp(23)), headingWidth < dp(132) ? L"Historique" : L"Sélections récentes", bold_, theme.ink);
    if (selectionHistory_.empty()) {
        p.text(box(x, y + dp(43), available, dp(23)), L"Aucune sélection", normal_, theme.muted);
    }
    for (const auto& button : historyButtons_) {
        if (button.action < firstHistory) {
            drawButton(p, button);
            continue;
        }
        const auto& selection = selectionHistory_[button.action - firstHistory];
        const auto bounds = button.rect;
        const bool current = tab().frame().selection && sameSelection(selection, *tab().frame().selection);
        p.rounded(bounds, hovered_ == button.action ? theme.hover : theme.surface, current ? theme.accent : theme.divider, dp(6));
        const int sw = selection.right - selection.left;
        const int sh = selection.bottom - selection.top;
        const double scale = std::min(static_cast<double>(width(bounds) - dp(12)) / sw, static_cast<double>(dp(27)) / sh);
        const int w = std::max(1, static_cast<int>(sw * scale));
        const int h = std::max(1, static_cast<int>(sh * scale));
        const int left = bounds.left + (width(bounds) - w) / 2;
        const int top = bounds.top + dp(5) + (dp(27) - h) / 2;
        for (int row = 0; row < h; ++row) {
            for (int col = 0; col < w; ++col) {
                if (selection.contains(selection.left + col * sw / w, selection.top + row * sh / h)) {
                    p.fill(box(left + col, top + row, 1, 1), current ? theme.accent : theme.muted);
                }
            }
        }
        p.text(box(bounds.left + 1, bounds.top + dp(32), width(bounds) - 2, dp(18)),
               std::to_wstring(sw) + L"×" + std::to_wstring(sh), mono_, theme.muted, DT_CENTER);
    }
}

void App::drawInterface(Painter p) {
    p.fill(client_, theme.panel);
    p.header({0, 0, client_.right, toolsPanel_.top});
    p.fill(box(0, toolsPanel_.top - 1, client_.right, 1), theme.divider);
    p.fill(box(dp(200), dp(15), 1, dp(27)), theme.divider);

    drawTools(p);
    p.fill(box(layersPanel_.left, layersPanel_.top, width(layersPanel_), 1), theme.divider);
    p.text(box(layersPanel_.left + dp(13), layersPanel_.top + dp(3), dp(90), dp(23)), L"Calques", bold_, theme.ink);
    const int layerRight = layersPanel_.right - dp(13);
    drawButton(p, {box(layerRight - dp(54), layersPanel_.top + dp(3), dp(24), dp(23)), addLayer, Icon::plus, L""});
    drawButton(p, {box(layerRight - dp(26), layersPanel_.top + dp(3), dp(24), dp(23)), deleteLayer, Icon::minus, L""});
    const auto& layerFrame = tab().frame();
    for (std::size_t row = 0; row < layerFrame.layers.size(); ++row) {
        const auto i = layerFrame.layers.size() - 1 - row;
        const auto rect = box(layersPanel_.left + dp(13), layersPanel_.top + dp(30) + static_cast<int>(row) * dp(26), width(layersPanel_) - dp(64), dp(23));
        const bool selected = layerFrame.selectedLayers.empty() ? i == layerFrame.activeLayer : std::find(layerFrame.selectedLayers.begin(), layerFrame.selectedLayers.end(), i) != layerFrame.selectedLayers.end();
        p.rounded(rect, selected ? theme.accentBg : theme.surface, selected ? theme.accent : theme.divider, dp(5));
        const auto& layer = layerFrame.layers[i];
        const auto label = layer.name.empty() ? translate(L"Calque " + std::to_wstring(layer.label)) : layer.name;
        if (!layerRename_ || layerRenameIndex_ != i) p.rawText(box(rect.left + dp(8), rect.top, width(rect) - dp(16), height(rect)), label, normal_, theme.ink);
        if (layerDragging_ && dropLayer_ == i) p.fill(box(rect.left, rect.top, width(rect), dp(2)), theme.accent);
        const auto eye = box(layerRight - dp(32), rect.top, dp(32), height(rect));
        p.rounded(eye, hovered_ == static_cast<Action>(firstLayerVisibility + i) ? theme.hover : theme.surface, theme.divider, dp(5));
        const int eyeSize = dp(18);
        drawIcon(p, layer.visible ? Icon::eye : Icon::eyeOff,
                 eye.left + (width(eye) - eyeSize) / 2, eye.top + (height(eye) - eyeSize) / 2,
                 eyeSize, layer.visible ? theme.accent : theme.muted);
    }
    drawHistory(p);
    drawSplitter(p, folderSplitter_, Gesture::resizeFolder);
    drawSplitter(p, toolsSplitter_, Gesture::resizeTools);
    drawTabs(p);
    drawCanvas(p);
    drawCanvasOverlays(p);
    p.fill(box(canvas_.left, canvas_.top - 1, width(canvas_), 1), theme.divider);
    p.fill(box(canvas_.left, canvas_.bottom, width(canvas_), 1), theme.divider);
    p.text(box(canvas_.left + dp(16), canvas_.bottom, std::max(0, width(canvas_) - dp(228)), dp(50)),
           L"Molette : zoom  ·  Maj : 5 %  ·  Clic molette : déplacer", normal_, theme.muted);
    const auto zoomLabel = std::to_wstring(static_cast<int>(std::lround(viewScale() * 100))) + L" %";
    p.text(box(canvas_.right - dp(73), canvas_.bottom, dp(59), dp(50)), zoomLabel, mono_, theme.ink, DT_RIGHT);
    drawTimeline(p);

    p.text(box(folderPanel_.left + dp(13), folderPanel_.top + dp(13), width(folderPanel_) - dp(26), dp(23)), L"Dossier de travail", bold_, theme.ink);
    p.fill(listBounds_, theme.panel);
    const std::wstring count = folderError_.empty() ? std::to_wstring(pngCount_) + (pngCount_ == 1 ? L" sprite PNG" : L" sprites PNG") : folderError_;
    p.text(box(folderPanel_.left + dp(13), folderPanel_.bottom - dp(34), width(folderPanel_) - dp(26), dp(30)), count, normal_, theme.muted);

    for (const auto& button : buttons_) drawButton(p, button);
    drawMultiViewTip(p);
    if (gridPanelOpen_) drawGridPanel(p);
    p.header(status_);
    p.fill(box(0, status_.top, client_.right, 1), theme.divider);
    std::wstring hint = notice_;
    if (hint.empty()) {
        if (tool_ >= brush && tool_ <= geometryTool) hint = toolList[tool_ - brush].hint;
        else if (tool_ == rotateFree) hint = L"Glissez horizontalement sur le canevas pour régler l’angle.";
        else if (tool_ == circleOutline || tool_ == circleFilled) hint = L"Glissez d’un coin à l’autre · Maj pour un cercle parfait.";
        else if (isShapeTool(tool_)) hint = L"Glissez d’un coin à l’autre pour tracer le rectangle.";
    }
    if (hovered_ >= brush && hovered_ <= geometryTool) hint = toolList[hovered_ - brush].hint;
    if (isSwatch(hovered_)) {
        const auto swatch = palette[hovered_ - firstSwatch];
        hint = (swatch == 0 ? L"Transparent" : colorName(swatch)) +
               std::wstring(L"  ·  Clic gauche pour la couleur principale, clic droit pour la seconde");
    }
    switch (hovered_) {
    case fileMenu: hint = L"Menu Fichier  ·  Alt+F"; break;
    case toolsMenu: hint = L"Menu Outils  ·  Alt+O"; break;
    case newSprite: hint = L"Nouveau sprite  ·  Ctrl+N"; break;
    case openSprite: hint = L"Ouvrir un PNG, JPEG ou WebP  ·  Ctrl+O"; break;
    case saveSprite: hint = L"Enregistrer  ·  Ctrl+S"; break;
    case saveAs: hint = L"Enregistrer sous"; break;
    case saveAll: hint = L"Tout enregistrer  ·  Ctrl+Maj+S"; break;
    case undo: hint = L"Annuler  ·  Ctrl+Z"; break;
    case redo: hint = L"Rétablir  ·  Ctrl+Y"; break;
    case chooseFolder: hint = folder_.native() + L"  ·  Changer de dossier de travail"; break;
    case refreshFolder: hint = L"Actualiser le dossier  ·  F5"; break;
    case favoriteFolders: hint = L"Dossiers favoris"; break;
    case zoomActual: hint = L"Recentre le sprite à taille réelle  ·  1 pixel du sprite = 1 pixel de l’écran"; break;
    case recenterSprite: hint = L"Recentre le sprite et ajuste le zoom au canevas  ·  F"; break;
    case choosePrimary: hint = L"Modifier la couleur principale  ·  Clic gauche sur le sprite"; break;
    case chooseSecondary: hint = L"Modifier la couleur secondaire  ·  Clic droit sur le sprite"; break;
    case brushSmaller: hint = tool_ == eraser ? L"Réduire la taille de la gomme" : L"Réduire la taille du pinceau"; break;
    case brushLarger: hint = tool_ == eraser ? L"Augmenter la taille de la gomme" : L"Augmenter la taille du pinceau"; break;
    case rotateRight: hint = L"Tourner la sélection de +90°"; break;
    case rotateLeft: hint = L"Tourner la sélection de −90°"; break;
    case rotateFree: hint = L"Rotation libre par glissement horizontal"; break;
    case mirrorHorizontal: hint = L"Miroir horizontal de la sélection"; break;
    case mirrorVertical: hint = L"Miroir vertical de la sélection"; break;
    case circleOutline: hint = L"Tracer un cercle vide"; break;
    case circleFilled: hint = L"Tracer un cercle plein"; break;
    case rectangleOutline: hint = L"Tracer un rectangle vide"; break;
    case rectangleFilled: hint = L"Tracer un rectangle plein"; break;
    case useSelectionBrush: hint = L"Utiliser la forme de la sélection comme empreinte du pinceau"; break;
    case historyPrevious: hint = L"Voir des sélections plus récentes"; break;
    case historyNext: hint = L"Voir des sélections plus anciennes"; break;
    case previousFrame: hint = L"Image précédente"; break;
    case nextFrame: hint = L"Image suivante"; break;
    case togglePlayback: hint = playing_ ? L"Mettre l’animation en pause" : L"Lire l’animation"; break;
    case stopPlayback: hint = L"Arrêter et revenir à la première image"; break;
    case gridMenu: hint = L"Grille, magnétisme et taille des cellules  ·  K"; break;
    case toggleShiftColor: hint = L"Décaler la teinte des pixels peints"; break;
    case brushMirrorH: hint = L"Miroir horizontal des outils de dessin"; break;
    case brushMirrorV: hint = L"Miroir vertical des outils de dessin"; break;
    case toggleSpritePreviews: hint = L"Multi view"; break;
    case toggleCenter: hint = grid_.center ? L"Masquer le centre du sprite" : L"Afficher le centre du sprite"; break;
    case addFrame: hint = L"Ajouter une image vide à la fin"; break;
    case addLayer: hint = L"Ajouter un calque (5 maximum)"; break;
    case deleteLayer: hint = L"Supprimer le calque sélectionné"; break;
    case toggleLoop: hint = tab().loop ? L"Désactiver la lecture en boucle" : L"Activer la lecture en boucle"; break;
    case fpsDown: hint = L"Diminuer la vitesse de lecture"; break;
    case fpsUp: hint = L"Augmenter la vitesse de lecture"; break;
    case reloadAnimation: hint = L"Recharger les PNG du dossier d’animation"; break;
    default: break;
    }
    if (tab().frame().selection && hovered_ == none && notice_.empty() && tool_ != rotateFree && tool_ != rescale && !isShapeTool(tool_) && !isMarqueeTool(tool_)) {
        hint = tool_ == hand ? L"Glissez la sélection pour déplacer ses pixels  ·  Échap désélectionne" :
                              L"Sélection active  ·  Suppr efface les pixels  ·  Échap désélectionne";
    }
    if (hovered_ >= firstLayer && hovered_ < firstLayer + 5) hint = L"Sélectionner ou glisser · Ctrl/Maj pour sélectionner plusieurs calques · Clic droit pour les options";
    if (hovered_ >= firstLayerVisibility && hovered_ < firstLayerVisibility + 5) hint = L"Afficher ou masquer ce calque";
    if (hoveredTab_) {
        hint = hoveredTab_->close ? L"Fermer l’onglet « " + tabs_[hoveredTab_->index].name() + L" »" :
                                    tabs_[hoveredTab_->index].name() + L"  ·  Ctrl+Tab pour passer à l’onglet suivant";
    }
    if (hoveredFrame_ && *hoveredFrame_ < tab().frames.size()) hint = tab().frames[*hoveredFrame_].path.filename().native();
    if (hovered_ >= firstHistory && hovered_ < firstHistory + selectionHistory_.size()) hint = L"Resélectionner cette forme";
    if (gesture_ == Gesture::rotateSelection) hint = L"Rotation  ·  " + std::to_wstring(rotationDegrees_) + L"°  ·  Échap pour annuler";
    if (marquee_ && selectionEdit_ == SelectionEdit::add) hint = L"Ajouter à la sélection";
    if (marquee_ && selectionEdit_ == SelectionEdit::subtract) hint = L"Retirer de la sélection";
    if (pendingPaste_) hint = L"Déplacez le collage  ·  Clic ou Entrée pour valider  ·  Échap pour annuler";
    if ((GetKeyState(VK_CONTROL) & 0x8000) && pointerPixel_ && gesture_ == Gesture::idle)
        hint = L"Pipette temporaire  ·  Clic gauche : couleur principale  ·  Clic droit : couleur secondaire";
    if (hoveredSplitter_ == Gesture::resizeFolder || hoveredSplitter_ == Gesture::resizeTools) {
        hint = hoveredSplitter_ == Gesture::resizeFolder ? L"Glissez pour redimensionner le dossier de travail" :
                                                          L"Glissez pour redimensionner les outils et la palette";
    }
    if (!errorNotice_.empty()) {
        hint = errorNotice_;
        const int x = dp(15), y = status_.top + (height(status_) - dp(17)) / 2;
        const auto pen = CreatePen(PS_SOLID, std::max(1, dp(1)), theme.accent);
        const auto oldPen = SelectObject(p.dc, pen);
        const auto oldBrush = SelectObject(p.dc, GetStockObject(HOLLOW_BRUSH));
        POINT triangle[]{{x + dp(8), y}, {x + dp(16), y + dp(15)}, {x, y + dp(15)}};
        Polygon(p.dc, triangle, 3);
        MoveToEx(p.dc, x + dp(8), y + dp(5), nullptr); LineTo(p.dc, x + dp(8), y + dp(10));
        SetPixelV(p.dc, x + dp(8), y + dp(12), theme.accent);
        SelectObject(p.dc, oldBrush); SelectObject(p.dc, oldPen); DeleteObject(pen);
    }
    const int hintX = errorNotice_.empty() ? dp(15) : dp(39);
    p.text(box(hintX, status_.top, client_.right - hintX - dp(142), height(status_)), hint, normal_, errorNotice_.empty() ? theme.muted : theme.accent);
    const auto position = pointerPixel_.has_value()
        ? L"X " + std::to_wstring(pointerPixel_->x) + L"    Y " + std::to_wstring(pointerPixel_->y)
        : std::wstring(L"X –    Y –");
    p.text(box(client_.right - dp(137), status_.top, dp(122), height(status_)), position, mono_, theme.muted, DT_RIGHT);
    drawFilePreview(p);
}

POINT App::canvasCenter() const {
    return {canvas_.left + width(canvas_) / 2, canvas_.top + height(canvas_) / 2};
}

RECT App::imageRect() const {
    const auto& sprite = tab().frame().editor.sprite();
    const auto center = canvasCenter();
    const int w = std::max(1, static_cast<int>(std::lround(sprite.width * viewScale())));
    const int h = std::max(1, static_cast<int>(std::lround(sprite.height * viewScale())));
    return box(center.x - w / 2 + tab().pan.x, center.y - h / 2 + tab().pan.y, w, h);
}

Point App::imagePixel(POINT point) const {
    const auto image = imageRect();
    const auto& sprite = tab().frame().editor.sprite();
    const auto coordinate = [](LONG position, LONG origin, int extent, int pixels) {
        const auto numerator = (static_cast<std::int64_t>(position) - origin) * pixels;
        const auto rounded = numerator < 0 ? numerator - extent + 1 : numerator;
        return static_cast<int>(rounded / extent);
    };
    Point result{coordinate(point.x, image.left, width(image), sprite.width),
                 coordinate(point.y, image.top, height(image), sprite.height)};
    if (grid_.snap && tool_ != eyedropper && tool_ != magic && !(GetKeyState(VK_CONTROL) & 0x8000))
        result = snapToGrid(result, grid_.width, grid_.height);
    return result;
}

std::optional<Point> App::canvasPixel(POINT point, bool clamp) const {
    const auto image = imageRect();
    if (!clamp && (inside(canvasToolbar_, point) || insideSpritePreviews(point) || !inside(canvas_, point) || !inside(image, point))) return std::nullopt;
    point.x = std::clamp(point.x, image.left, image.right - 1);
    point.y = std::clamp(point.y, image.top, image.bottom - 1);
    auto result = imagePixel(point);
    const auto& sprite = tab().frame().editor.sprite();
    const bool snapping = grid_.snap && tool_ != eyedropper && tool_ != magic && !(GetKeyState(VK_CONTROL) & 0x8000);
    const int maxX = snapping ? ((sprite.width - 1) / grid_.width) * grid_.width : sprite.width - 1;
    const int maxY = snapping ? ((sprite.height - 1) / grid_.height) * grid_.height : sprite.height - 1;
    result.x = std::clamp(result.x, 0, maxX); result.y = std::clamp(result.y, 0, maxY);
    return result;
}

void App::updatePreview() {
    if (!previewDirty_) return;
    if (tab().frame().editor.sprite().pixels.size() > 4 * 1024 * 1024) {
        preview_.clear(); previewDirty_ = false; return;
    }
    previewDirty_ = false;
    const auto sprite = tab().frame().composite();
    preview_.resize(sprite.pixels.size());
    for (int y = 0; y < sprite.height; ++y) {
        for (int x = 0; x < sprite.width; ++x) {
            const auto index = static_cast<std::size_t>(y) * sprite.width + x;
            const Pixel pixel = sprite.pixels[index];
            const Pixel backdrop = canvas_view::checkerLight(x, y) ? theme.checkerLight : theme.checkerDark;
            preview_[index] = compositePixel(pixel, backdrop);
        }
    }
}

void App::drawCanvas(Painter p) {
    if (width(canvas_) <= 0 || height(canvas_) <= 0) return;
    p.fill(canvas_, theme.stage);
    const int saved = SaveDC(p.dc);
    IntersectClipRect(p.dc, canvas_.left, canvas_.top, canvas_.right, canvas_.bottom);
    const int spacing = dp(24);
    for (int y = canvas_.top + spacing / 2; y < canvas_.bottom; y += spacing) {
        for (int x = canvas_.left + spacing / 2; x < canvas_.right; x += spacing) {
            SetPixelV(p.dc, x, y, theme.dots);
        }
    }

    const RECT image = imageRect();
    RECT visible{};
    const bool imageVisible = IntersectRect(&visible, &image, &canvas_);
    if (imageVisible) {
        auto outline = image;
        InflateRect(&outline, 1, 1);
        p.frame(outline, theme.outline);
        updatePreview();
        drawImage(p, image, visible);
        drawGrid(p, image);
    }
    const auto& selection = tab().frame().selection;
    const auto drawSymmetricSelection = [&](const Selection& shape, bool marquee) {
        const auto& sprite = tab().frame().editor.sprite();
        const bool horizontal = brushMirrorH_ || (floatingPaste_ && floatingPaste_->mirrorH);
        const bool vertical = brushMirrorV_ || (floatingPaste_ && floatingPaste_->mirrorV);
        for (int copy = 0; copy < 4; ++copy) {
            if (((copy & 1) && !horizontal) || ((copy & 2) && !vertical)) continue;
            drawSelection(p, image, shape.reflected(sprite.width, sprite.height, copy & 1, copy & 2), marquee);
        }
    };
    if (imageVisible && selection && (!marquee_ || selectionEdit_ != SelectionEdit::replace)) drawSymmetricSelection(*selection, false);
    if (imageVisible && selection && !marquee_ && !pendingPaste_ && (isMarqueeTool(tool_) || tool_ == hand)) {
        const auto& sprite = tab().frame().editor.sprite();
        const int left = image.left + MulDiv(selection->left, width(image), sprite.width);
        const int right = image.left + MulDiv(selection->right, width(image), sprite.width);
        const int top = image.top + MulDiv(selection->top, height(image), sprite.height);
        const int bottom = image.top + MulDiv(selection->bottom, height(image), sprite.height);
        const int xs[] = {left, (left + right) / 2, right};
        const int ys[] = {top, (top + bottom) / 2, bottom};
        const int half = dp(4);
        for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) {
            if (x == 1 && y == 1) continue;
            const auto handle = box(xs[x] - half, ys[y] - half, 2 * half + 1, 2 * half + 1);
            p.fill(handle, theme.surface);
            p.frame(handle, theme.accent);
        }
    }
    if (marquee_) drawSymmetricSelection(*marquee_, true);
    if (tool_ == geometryTool && imageVisible) {
        const auto& frame = tab().frame();
        const auto& geometries = frame.layers[frame.activeLayer].geometries;
        const auto found = geometries.find(frame.editor.revision());
        const Geometry* geometry = geometryDraft_ ? &*geometryDraft_ : (geometryDrag_ ? &*geometryDrag_ :
            (frame.layers[frame.activeLayer].visible && found != geometries.end() ? &found->second : nullptr));
        if (geometry && !geometry->vertices.empty()) {
            const auto& sprite = frame.editor.sprite();
            auto screen = [&](Point v) -> POINT { return {image.left + MulDiv(2 * v.x + 1, width(image), 2 * sprite.width), image.top + MulDiv(2 * v.y + 1, height(image), 2 * sprite.height)}; };
            const auto pen = CreatePen(PS_SOLID, std::max(1, dp(1)), theme.accent);
            const auto old = SelectObject(p.dc, pen);
            for (int copy = 0; copy < 4; ++copy) {
                if ((copy & 1) && !geometry->mirrorH) continue;
                if ((copy & 2) && !geometry->mirrorV) continue;
                auto reflected = [&](Point v) { if (copy & 1) v.x = sprite.width - 1 - v.x; if (copy & 2) v.y = sprite.height - 1 - v.y; return v; };
                auto first = screen(reflected(geometry->vertices.front()));
                MoveToEx(p.dc, first.x, first.y, nullptr);
                for (std::size_t i = 1; i < geometry->vertices.size(); ++i) { const auto v = screen(reflected(geometry->vertices[i])); LineTo(p.dc, v.x, v.y); }
                if (!geometryDraft_) LineTo(p.dc, first.x, first.y);
                else if (pointerPixel_) {
                    auto endpoint = *pointerPixel_;
                    if (GetKeyState(VK_SHIFT) & 0x8000)
                        endpoint = constrainLineToSprite(geometry->vertices.back(), endpoint, sprite.width, sprite.height);
                    const auto v = screen(reflected(endpoint)); LineTo(p.dc, v.x, v.y);
                }
                for (const auto vertex : geometry->vertices) {
                    const auto v = screen(reflected(vertex)); const int half = dp(4);
                    const auto handle = box(v.x - half, v.y - half, 2 * half + 1, 2 * half + 1);
                    p.fill(handle, theme.surface); p.frame(handle, theme.accent);
                }
            }
            SelectObject(p.dc, old); DeleteObject(pen);
        }
    }
    if (imageVisible) drawBrushFootprint(p, image);
    if (tool_ == rescale && imageVisible) {
        const int half = dp(4);
        const int xs[] = {image.left, (image.left + image.right) / 2, image.right};
        const int ys[] = {image.top, (image.top + image.bottom) / 2, image.bottom};
        for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) {
            if (x == 1 && y == 1) continue;
            const auto handle = box(xs[x] - half, ys[y] - half, 2 * half + 1, 2 * half + 1);
            p.fill(handle, theme.surface);
            p.frame(handle, theme.accent);
        }
    }
    if (saved) RestoreDC(p.dc, saved);
}

void App::drawCanvasOverlays(Painter p) {
    const int saved = SaveDC(p.dc);
    IntersectClipRect(p.dc, canvas_.left, canvas_.top, canvas_.right, canvas_.bottom);
    if (spritePreviewsVisible_ && width(spritePreviewsRect_) > 0 && height(spritePreviewsRect_) > dp(112)) {
        const auto& sprite = tab().frame().editor.sprite();
        updatePreview();
        const int scales[] = {1, 2, 4, 10};
        for (int i = 0; i < 4; ++i) {
            const RECT card = spritePreviewCards_[i];
            p.rounded(card, theme.panel, theme.divider, dp(8));
            RECT pane = box(card.left + dp(4), card.top + dp(23), width(card) - dp(8), height(card) - dp(27));
            if (width(pane) <= 0 || height(pane) <= 0) continue;
            p.fill(pane, theme.stage);
            const auto fitted = canvas_view::fitPreview(width(pane), height(pane), sprite.width, sprite.height, scales[i]);
            const int imageWidth = fitted.width;
            const int imageHeight = fitted.height;
            std::wstring label = std::to_wstring(scales[i] * 100) + L" %";
            if (fitted.scale < scales[i]) {
                const int percent = static_cast<int>(std::lround(fitted.scale * 100));
                label += L" → " + (percent ? std::to_wstring(percent) : L"<1") + L" %";
            }
            p.text(box(card.left + dp(4), card.top + dp(2), width(card) - dp(8), dp(20)),
                   label, mono_, theme.muted, DT_CENTER);
            const RECT image = box(pane.left + (width(pane) - imageWidth) / 2,
                                   pane.top + (height(pane) - imageHeight) / 2, imageWidth, imageHeight);
            RECT visible{};
            if (IntersectRect(&visible, &image, &pane)) drawImage(p, image, visible);
        }
    }
    if (saved) RestoreDC(p.dc, saved);
}

bool App::insideSpritePreviews(POINT point) const {
    if (!spritePreviewsVisible_) return false;
    for (const auto& card : spritePreviewCards_) if (inside(card, point)) return true;
    return false;
}

void App::drawMultiViewTip(Painter p) const {
    if (hovered_ != toggleSpritePreviews) return;
    for (const auto& button : buttons_) {
        if (button.action != toggleSpritePreviews) continue;
        const auto tip = box(button.rect.right - dp(100), button.rect.bottom + dp(6), dp(100), dp(26));
        p.rounded(tip, theme.surface, theme.divider, dp(7));
        p.text(tip, L"Multi view", normal_, theme.ink, DT_CENTER);
        break;
    }
}

void App::drawGrid(Painter p, RECT image) const {
    const auto& sprite = tab().frame().editor.sprite();
    const int saved = SaveDC(p.dc);
    IntersectClipRect(p.dc, image.left, image.top, image.right, image.bottom);
    const auto tint = color(grid_.color);
    const BYTE alpha = static_cast<BYTE>((grid_.opacity * 255 + 50) / 100);
    HDC layer = nullptr; HBITMAP pixel = nullptr; HGDIOBJ original = nullptr;
    if (grid_.visible && alpha && alpha < 255) {
        layer = CreateCompatibleDC(p.dc);
        if (layer) {
            pixel = CreateCompatibleBitmap(p.dc, 1, 1);
            if (pixel) { original = SelectObject(layer, pixel); SetPixelV(layer, 0, 0, tint); }
        }
    }
    const auto line = [&](RECT bounds) {
        if (alpha == 255) p.fill(bounds, tint);
        else if (alpha && layer && pixel)
            AlphaBlend(p.dc, bounds.left, bounds.top, width(bounds), height(bounds), layer, 0, 0, 1, 1,
                       {AC_SRC_OVER, 0, alpha, 0});
    };
    if (grid_.visible && alpha) {
        if (static_cast<std::int64_t>(width(image)) * grid_.width >= static_cast<std::int64_t>(sprite.width) * 2) {
            for (int x = grid_.width; x < sprite.width; x += grid_.width) {
                const int screen = image.left + MulDiv(x, width(image), sprite.width);
                line(box(screen, image.top, 1, height(image)));
            }
        }
        if (static_cast<std::int64_t>(height(image)) * grid_.height >= static_cast<std::int64_t>(sprite.height) * 2) {
            for (int y = grid_.height; y < sprite.height; y += grid_.height) {
                const int screen = image.top + MulDiv(y, height(image), sprite.height);
                line(box(image.left, screen, width(image), 1));
            }
        }
    }
    if (original) SelectObject(layer, original);
    if (pixel) DeleteObject(pixel);
    if (layer) DeleteDC(layer);
    if (brushMirrorH_) {
        const int x = image.left + width(image) / 2;
        p.fill(box(x - 1, image.top, 3, height(image)), theme.shadow);
        p.fill(box(x, image.top, 1, height(image)), theme.accent);
    }
    if (brushMirrorV_) {
        const int y = image.top + height(image) / 2;
        p.fill(box(image.left, y - 1, width(image), 3), theme.shadow);
        p.fill(box(image.left, y, width(image), 1), theme.accent);
    }
    if (grid_.center) {
        const int x = image.left + width(image) / 2, y = image.top + height(image) / 2;
        p.fill(box(x - dp(8), y - 1, dp(17), 3), theme.shadow);
        p.fill(box(x - 1, y - dp(8), 3, dp(17)), theme.shadow);
        p.fill(box(x - dp(7), y, dp(15), 1), theme.accent);
        p.fill(box(x, y - dp(7), 1, dp(15)), theme.accent);
    }
    if (saved) RestoreDC(p.dc, saved);
}

void App::layoutGridPanel() {
    if (!gridWidthEdit_ || !gridHeightEdit_ || !gridColorEdit_) return;
    const int w = std::min(dp(268), std::max(1, width(canvas_) - dp(20)));
    gridPanelRect_ = box(canvas_.right - dp(10) - w, canvas_.top + dp(45), w, dp(249));
    const int x = gridPanelRect_.left, y = gridPanelRect_.top;
    gridVisibleRect_ = box(x + w - dp(75), y + dp(10), dp(29), dp(29));
    gridSnapRect_ = box(x + w - dp(39), y + dp(10), dp(29), dp(29));
    gridOpacityRect_ = box(x + dp(14), y + dp(211), w - dp(72), dp(26));
    const int swatchGap = dp(4), swatch = (w - dp(24) - swatchGap * 9) / 10;
    for (std::size_t i = 0; i < gridColorSwatches_.size(); ++i)
        gridColorSwatches_[i] = box(x + dp(12) + static_cast<int>(i) * (swatch + swatchGap), y + dp(157), swatch, dp(19));
    const int half = (w - dp(34)) / 2;
    const RECT fields[] = {box(x + dp(12), y + dp(68), half, dp(26)),
                           box(x + dp(22) + half, y + dp(68), half, dp(26)),
                           box(x + dp(47), y + dp(125), w - dp(59), dp(26))};
    HWND edits[] = {gridWidthEdit_, gridHeightEdit_, gridColorEdit_};
    for (int i = 0; i < 3; ++i)
        SetWindowPos(edits[i], HWND_TOP, fields[i].left, fields[i].top, width(fields[i]), height(fields[i]),
                     SWP_NOACTIVATE | (gridPanelOpen_ ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));

}

void App::drawGridPanel(Painter p) const {
    const auto rect = gridPanelRect_;
    const int x = rect.left, y = rect.top, w = width(rect);
    p.rounded(rect, theme.panel, theme.divider, dp(12));
    p.text(box(x + dp(12), y + dp(10), w - dp(95), dp(29)), L"Grille", bold_, theme.ink);
    drawButton(p, {gridVisibleRect_, gridToggleVisible, Icon::grid, L""});
    drawButton(p, {gridSnapRect_, gridToggleSnap, Icon::magnet, L""});
    const int half = (w - dp(34)) / 2;
    p.text(box(x + dp(12), y + dp(46), half, dp(20)), L"Largeur", normal_, theme.muted);
    p.text(box(x + dp(22) + half, y + dp(46), half, dp(20)), L"Hauteur", normal_, theme.muted);
    p.text(box(x + dp(12), y + dp(101), w - dp(24), dp(20)), L"Couleur (#RRGGBB)", normal_, theme.muted);
    const auto swatch = box(x + dp(12), y + dp(125), dp(26), dp(26));
    p.fill(swatch, color(grid_.color)); p.frame(swatch, theme.divider);
    for (std::size_t i = 0; i < gridColorSwatches_.size(); ++i) {
        p.fill(gridColorSwatches_[i], color(gridPalette[i]));
        p.frame(gridColorSwatches_[i], grid_.color == gridPalette[i] ? theme.accent : theme.divider);
    }
    p.text(box(x + dp(12), y + dp(185), w - dp(70), dp(22)), L"Opacité", normal_, theme.muted);
    p.text(box(x + w - dp(60), y + dp(185), dp(48), dp(22)), std::to_wstring(grid_.opacity) + L" %", mono_, theme.ink, DT_RIGHT);
    const int left = gridOpacityRect_.left + dp(5), span = width(gridOpacityRect_) - dp(10);
    const int cy = gridOpacityRect_.top + height(gridOpacityRect_) / 2;
    const int knob = left + MulDiv(grid_.opacity, span, 100);
    p.rounded(box(left, cy - dp(2), span, dp(4)), theme.divider, theme.divider, dp(4));
    p.fill(box(left, cy - 1, knob - left, 2), theme.accent);
    p.rounded(box(knob - dp(5), cy - dp(7), dp(11), dp(14)), theme.accent, theme.accent, dp(6));
    if (showGridTip_ && (hovered_ == gridToggleVisible || hovered_ == gridToggleSnap)) {
        const auto tip = box(rect.right - dp(157), rect.bottom + dp(5), dp(157), dp(26));
        p.rounded(tip, theme.surface, theme.divider, dp(7));
        p.text(tip, hovered_ == gridToggleVisible ? L"Afficher la grille  ·  K" : L"Magnétisme", normal_, theme.ink, DT_CENTER);
    }
}

void App::updateGridInputs() {
    if (!gridPanelOpen_ || gridUpdating_) return;
    if (const auto v = readDecimal(hwnd_, ID_GRID_WIDTH, 1, maxSpriteSize)) grid_.width = *v;
    if (const auto v = readDecimal(hwnd_, ID_GRID_HEIGHT, 1, maxSpriteSize)) grid_.height = *v;
    wchar_t text[16]{}; GetWindowTextW(gridColorEdit_, text, static_cast<int>(std::size(text)));
    const wchar_t* start = text[0] == L'#' ? text + 1 : text;
    if (wcslen(start) == 6 && std::all_of(start, start + 6, [](wchar_t ch) { return iswxdigit(ch) != 0; }))
        grid_.color = 0xff000000 | static_cast<Pixel>(wcstoul(start, nullptr, 16));
    invalidate();
}

void App::setGridOpacityFromPointer(LONG x) {
    const int start = gridOpacityRect_.left + dp(5), end = gridOpacityRect_.right - dp(5);
    const int absolute = MulDiv(std::clamp<int>(x, start, end) - start, 100, end - start);
    grid_.opacity = sliderDrag_.move(x, grid_.opacity, absolute, 0, 100, end - start, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
    invalidate();
}

void App::showGridMenu() {
    gridPanelOpen_ = !gridPanelOpen_;
    showGridTip_ = false; KillTimer(hwnd_, gridTipTimer);
    if (gridPanelOpen_) {
        gridUpdating_ = true;
        SetWindowTextW(gridWidthEdit_, std::to_wstring(grid_.width).c_str());
        SetWindowTextW(gridHeightEdit_, std::to_wstring(grid_.height).c_str());
        SetWindowTextW(gridColorEdit_, colorName(grid_.color).c_str());
        gridUpdating_ = false;
    }
    layoutGridPanel();
    invalidate();
}

void App::drawBrushFootprint(Painter p, RECT image) const {
    if (pendingPaste_) return;
    if (!pointerPixel_ || (gesture_ != Gesture::idle && gesture_ != Gesture::stroke)) return;
    const bool temporaryDropper = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (!temporaryDropper && tool_ != brush && tool_ != eraser && tool_ != eyedropper && tool_ != fill && tool_ != replace && tool_ != lineTool) return;
    const auto& sprite = tab().frame().editor.sprite();
    const int left = image.left + MulDiv(pointerPixel_->x, width(image), sprite.width);
    const int top = image.top + MulDiv(pointerPixel_->y, height(image), sprite.height);
    const int pixelWidth = std::max<int>(1, MulDiv(pointerPixel_->x + 1, width(image), sprite.width) - (left - image.left));
    const int pixelHeight = std::max<int>(1, MulDiv(pointerPixel_->y + 1, height(image), sprite.height) - (top - image.top));

    const Brush visibleBrush = usesStrokeSize() && !temporaryDropper ? strokeSettings() : Brush{};
    if (visibleBrush.size == 1 && !visibleBrush.custom) {
        if (pixelWidth < 4 || pixelHeight < 4) return;
        auto pixel = box(left, top, pixelWidth, pixelHeight);
        p.frame(pixel, theme.ink);
        InflateRect(&pixel, -1, -1);
        p.frame(pixel, theme.surface);
        return;
    }

    drawSelectionEdges(p, image, visibleBrush.footprint(*pointerPixel_), true);
}

void App::drawSelectionEdges(Painter p, RECT image, const Selection& area, bool clipToSelection) const {
    const auto& sprite = tab().frame().editor.sprite();
    const auto contains = [&](int x, int y) {
        return area.contains(x, y) && sprite.contains({x, y}) &&
               (!clipToSelection || !tab().frame().selection || tab().frame().selection->contains(x, y));
    };
    const int leftVisible = std::max(0, MulDiv(canvas_.left - image.left, sprite.width, width(image)) - 1);
    const int topVisible = std::max(0, MulDiv(canvas_.top - image.top, sprite.height, height(image)) - 1);
    const int rightVisible = std::min(sprite.width, MulDiv(canvas_.right - image.left, sprite.width, width(image)) + 1);
    const int bottomVisible = std::min(sprite.height, MulDiv(canvas_.bottom - image.top, sprite.height, height(image)) + 1);
    const auto edge = [&](int x, int y, int length, bool horizontal, bool reverse) {
        if (clipToSelection) {
            p.fill(box(x, y, horizontal ? length : 1, horizontal ? 1 : length), theme.ink);
            return;
        }
        for (int i = 0; i < length; ++i) {
            const int position = horizontal ? x + i - image.left : y + i - image.top;
            const int phase = ((reverse ? -position : position) + selectionPhase_) & 7;
            p.fill(box(x + (horizontal ? i : 0), y + (horizontal ? 0 : i), 1, 1),
                   phase < 4 ? RGB(255, 255, 255) : RGB(0, 0, 0));
        }
    };
    if (width(image) < sprite.width || height(image) < sprite.height) {
        RECT visible{};
        if (!IntersectRect(&visible, &image, &canvas_)) return;
        const auto source = [&](int x, int y) {
            return Point{static_cast<int>(static_cast<std::int64_t>(x - image.left) * sprite.width / width(image)),
                         static_cast<int>(static_cast<std::int64_t>(y - image.top) * sprite.height / height(image))};
        };
        for (int sy = visible.top; sy < visible.bottom; ++sy) for (int sx = visible.left; sx < visible.right; ++sx) {
            const auto point = source(sx, sy);
            if (!contains(point.x, point.y)) continue;
            const auto left = source(sx - 1, sy), right = source(sx + 1, sy);
            const auto top = source(sx, sy - 1), bottom = source(sx, sy + 1);
            if (!contains(left.x, left.y) || !contains(right.x, right.y) ||
                !contains(top.x, top.y) || !contains(bottom.x, bottom.y))
                edge(sx, sy, 1, true, false);
        }
        return;
    }
    for (int y = std::max(topVisible, area.top); y < std::min(bottomVisible, area.bottom); ++y) {
        for (int x = std::max(leftVisible, area.left); x < std::min(rightVisible, area.right); ++x) {
            if (!contains(x, y)) continue;
            const int left = image.left + MulDiv(x, width(image), sprite.width);
            const int top = image.top + MulDiv(y, height(image), sprite.height);
            const int pixelWidth = std::max<int>(1, image.left + MulDiv(x + 1, width(image), sprite.width) - left);
            const int pixelHeight = std::max<int>(1, image.top + MulDiv(y + 1, height(image), sprite.height) - top);
            if (!contains(x - 1, y)) edge(left, top, pixelHeight, false, true);
            if (!contains(x + 1, y)) edge(left + pixelWidth - 1, top, pixelHeight, false, false);
            if (!contains(x, y - 1)) edge(left, top, pixelWidth, true, false);
            if (!contains(x, y + 1)) edge(left, top + pixelHeight - 1, pixelWidth, true, true);
        }
    }
}

void App::drawImage(Painter p, RECT image, RECT visible) {
    if (!preview_.empty() && width(image) == tab().frame().editor.sprite().width && height(image) == tab().frame().editor.sprite().height && EqualRect(&image, &visible)) {
        drawPixels(p.dc, image, preview_.data());
        return;
    }

    const auto& sprite = tab().frame().editor.sprite();
    const int w = width(visible);
    const int h = height(visible);
    const int left = visible.left - image.left;
    const int top = visible.top - image.top;
    clippedPreview_.resize(static_cast<std::size_t>(w) * h);
    projectedColumns_.resize(w);
    for (int x = 0; x < w; ++x) projectedColumns_[x] = static_cast<int>(static_cast<std::int64_t>(left + x) * sprite.width / width(image));

    // Sample from the full sprite origin so clipping the viewport never shifts the artwork.
    int previousY = -1;
    for (int y = 0; y < h; ++y) {
        const int sourceY = static_cast<int>(static_cast<std::int64_t>(top + y) * sprite.height / height(image));
        auto* row = clippedPreview_.data() + static_cast<std::size_t>(y) * w;
        if (sourceY == previousY) {
            std::copy_n(row - w, w, row);
            continue;
        }
        if (preview_.empty()) {
            for (int x = 0; x < w; ++x) {
                const int sourceX = projectedColumns_[x];
                const Pixel backdrop = canvas_view::checkerLight(sourceX, sourceY) ? theme.checkerLight : theme.checkerDark;
                row[x] = compositePixel(tab().frame().compositeAt({sourceX, sourceY}), backdrop);
            }
        } else {
            const auto* source = preview_.data() + static_cast<std::size_t>(sourceY) * sprite.width;
            for (int x = 0; x < w; ++x) row[x] = source[projectedColumns_[x]];
        }
        previousY = sourceY;
    }
    drawPixels(p.dc, visible, clippedPreview_.data());
}

void App::drawSelection(Painter p, const RECT& image, const Selection& selected, bool marquee) const {
    (void)marquee;
    drawSelectionEdges(p, image, selected, false);
}

void App::setFitZoom() {
    const auto& sprite = tab().frame().editor.sprite();
    tab().zoom = canvas_view::fitZoom(width(canvas_), height(canvas_), sprite.width, sprite.height);
    tab().pan = {};
}

void App::releaseFocusPreview() {
    if (focusImageDc_ && focusImageOld_) SelectObject(focusImageDc_, focusImageOld_);
    if (focusStageDc_ && focusStageOld_) SelectObject(focusStageDc_, focusStageOld_);
    if (focusImageBitmap_) DeleteObject(focusImageBitmap_);
    if (focusStageBitmap_) DeleteObject(focusStageBitmap_);
    if (focusImageDc_) DeleteDC(focusImageDc_);
    if (focusStageDc_) DeleteDC(focusStageDc_);
    focusImageDc_ = focusStageDc_ = nullptr;
    focusImageBitmap_ = focusStageBitmap_ = nullptr;
    focusImageOld_ = focusStageOld_ = nullptr;
}

bool App::prepareFocusPreview() {
    releaseFocusPreview();
    const auto& original = tab().frame().editor.sprite();
    const bool directRender = original.width > 1024 || original.height > 1024;
    const auto sample = directRender ? Sprite(1, 1) : tab().frame().thumbnail(1024, 1024);
    focusImageWidth_ = sample.width; focusImageHeight_ = sample.height;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = sample.width; info.bmiHeader.biHeight = -sample.height;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
    void* data = nullptr;
    focusImageDc_ = CreateCompatibleDC(nullptr);
    focusStageDc_ = CreateCompatibleDC(nullptr);
    focusImageBitmap_ = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    const HDC screen = GetDC(hwnd_);
    focusStageBitmap_ = screen ? CreateCompatibleBitmap(screen, width(canvas_), height(canvas_)) : nullptr;
    if (screen) ReleaseDC(hwnd_, screen);
    if (!focusImageDc_ || !focusStageDc_ || !focusImageBitmap_ || !focusStageBitmap_ || !data) {
        releaseFocusPreview(); return false;
    }
    focusImageOld_ = SelectObject(focusImageDc_, focusImageBitmap_);
    focusStageOld_ = SelectObject(focusStageDc_, focusStageBitmap_);
    auto* pixels = static_cast<Pixel*>(data);
    for (int y = 0; y < sample.height; ++y) for (int x = 0; x < sample.width; ++x) {
        const int sx = static_cast<int>(static_cast<std::int64_t>(x) * original.width / sample.width);
        const int sy = static_cast<int>(static_cast<std::int64_t>(y) * original.height / sample.height);
        const auto back = canvas_view::checkerLight(sx, sy) ? theme.checkerLight : theme.checkerDark;
        pixels[static_cast<std::size_t>(y) * sample.width + x] = compositePixel(sample.at({x, y}), back);
    }
    Painter stage{focusStageDc_};
    stage.fill(box(0, 0, width(canvas_), height(canvas_)), theme.stage);
    const int spacing = dp(24);
    for (int y = spacing / 2; y < height(canvas_); y += spacing)
        for (int x = spacing / 2; x < width(canvas_); x += spacing) SetPixelV(focusStageDc_, x, y, theme.dots);
    return true;
}

void App::drawFocusCanvas(Painter p) {
    if (!focusStageDc_ || !focusImageDc_) { drawCanvas(p); return; }
    BitBlt(p.dc, canvas_.left, canvas_.top, width(canvas_), height(canvas_), focusStageDc_, 0, 0, SRCCOPY);
    const int saved = SaveDC(p.dc);
    IntersectClipRect(p.dc, canvas_.left, canvas_.top, canvas_.right, canvas_.bottom);
    const auto image = imageRect();
    auto outline = image; InflateRect(&outline, 1, 1); p.frame(outline, theme.outline);
    const auto& sprite = tab().frame().editor.sprite();
    if (sprite.width > focusImageWidth_ || sprite.height > focusImageHeight_) {
        RECT visible{};
        if (IntersectRect(&visible, &image, &canvas_)) {
            updatePreview();
            drawImage(p, image, visible);
        }
    } else {
        SetStretchBltMode(p.dc, COLORONCOLOR);
        StretchBlt(p.dc, image.left, image.top, width(image), height(image), focusImageDc_, 0, 0,
                   focusImageWidth_, focusImageHeight_, SRCCOPY);
    }
    drawGrid(p, image);
    if (saved) RestoreDC(p.dc, saved);
}

void App::stopFocusAnimation() {
    if (!focusScale_) return;
    KillTimer(hwnd_, focusTimer);
    tab().zoom = canvas_view::clampZoom(static_cast<int>(std::lround(*focusScale_ * 100)));
    focusScale_.reset();
    releaseFocusPreview();
}

void App::startFocusAnimation() {
    stopFocusAnimation();
    const int original = tab().zoom;
    const POINT pan = tab().pan;
    setFitZoom();
    focusTargetZoom_ = tab().zoom;
    tab().zoom = original;
    tab().pan = pan;
    if (original == focusTargetZoom_ && pan.x == 0 && pan.y == 0) return;
    if (!prepareFocusPreview()) { tab().zoom = focusTargetZoom_; tab().pan = {}; invalidate(); return; }
    pointerPixel_.reset();
    focusStartScale_ = original / 100.0;
    focusScale_ = focusStartScale_;
    focusStartPan_ = pan;
    focusStartTime_ = GetTickCount64();
    if (!SetTimer(hwnd_, focusTimer, 10, nullptr)) {
        focusScale_.reset();
        tab().zoom = focusTargetZoom_;
        tab().pan = {};
        releaseFocusPreview();
        invalidate();
    } else InvalidateRect(hwnd_, &canvas_, FALSE);
}

void App::setZoom(int newZoom, POINT anchor, bool recenter) {
    stopFocusAnimation();
    newZoom = canvas_view::clampZoom(newZoom);
    if (newZoom == tab().zoom && !recenter) return;
    const auto before = imageRect();
    tab().zoom = newZoom;
    if (recenter) {
        tab().pan = {};
    } else {
        const auto after = imageRect();
        tab().pan.x += anchor.x - after.left - MulDiv(anchor.x - before.left, width(after), width(before));
        tab().pan.y += anchor.y - after.top - MulDiv(anchor.y - before.top, height(after), height(before));
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);
    pointerPixel_ = canvasPixel(cursor);
    invalidate();
}

void App::pointerDown(POINT point, PointerButton button) {
    stopFocusAnimation();
    if (layerRename_ && !finishLayerRename(true, false)) return;
    if (tabRename_ && !finishTabRename(true, false)) return;
    if (button == PointerButton::middle && gesture_ == Gesture::selection && inside(canvas_, point)) {
        selectionPanning_ = true;
        gesture_ = Gesture::pan;
        dragStart_ = point;
        panStart_ = tab().pan;
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return;
    }
    if (gesture_ != Gesture::idle || pressed_ != none || pressedTab_ || pressedFrame_ || dragLayer_) return;
    if (gridPanelOpen_ && !inside(gridPanelRect_, point) && hit(point) != gridMenu) {
        gridPanelOpen_ = false; showGridTip_ = false; KillTimer(hwnd_, gridTipTimer); layoutGridPanel(); invalidate();
    }
    const auto clickedAction = hit(point);
    if (button != PointerButton::middle && (insideSpritePreviews(point) ||
        (inside(canvasToolbar_, point) && clickedAction == none))) return;
    frameKeyboardFocus_ = false;
    layerKeyboardFocus_ = clickedAction >= firstLayer && clickedAction < firstLayer + 5;
    if (button == PointerButton::right) {
        if (const auto target = hitTab(point); target && !target->close) { showTabMenu(target->index, point); return; }
    }
    if (button == PointerButton::right && inside(layersPanel_, point)) {
        std::size_t index = tab().frame().layers.size();
        if (clickedAction >= firstLayer && clickedAction < firstLayer + 5) index = clickedAction - firstLayer;
        if (clickedAction >= firstLayerVisibility && clickedAction < firstLayerVisibility + 5) index = clickedAction - firstLayerVisibility;
        if (index < tab().frame().layers.size()) showLayerMenu(index, point);
        return;
    }
    if (playing_ && clickedAction != togglePlayback && clickedAction != toggleLoop && clickedAction != fpsDown && clickedAction != fpsUp) setPlaying(false);
    SetFocus(hwnd_);
    if (button == PointerButton::left) {
        if (gridPanelOpen_ && inside(gridOpacityRect_, point)) {
            capturedButton_ = button; gesture_ = Gesture::gridOpacity;
            sliderDrag_.begin(point.x, grid_.opacity, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            SetCapture(hwnd_); setGridOpacityFromPointer(point.x); return;
        }
        if (clickedAction >= firstLayer && clickedAction < firstLayer + 5) {
            dragLayer_ = clickedAction - firstLayer;
            dropLayer_ = dragLayer_;
            layerDragStart_ = point;
            layerDragging_ = false;
            capturedButton_ = button;
            SetCapture(hwnd_);
            return;
        }
        const auto splitter = splitterAt(point);
        if (splitter != Gesture::idle) {
            folderWidth_ = std::max(minFolderWidth, MulDiv(width(folderPanel_), 96, dpi_));
            toolsWidth_ = std::max(minToolsWidth, MulDiv(width(toolsPanel_), 96, dpi_));
            dragValue_ = splitter == Gesture::resizeFolder ? width(folderPanel_) : width(toolsPanel_);
            dragStart_ = point;
            lastPanelLayout_ = 0;
            capturedButton_ = button;
            gesture_ = splitter;
            SetCapture(hwnd_);
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            invalidate();
            return;
        }
        if (inside(toolsContent_, point) && inside(shiftColorSlider_, point)) {
            capturedButton_ = button;
            gesture_ = Gesture::shiftColor;
            sliderDrag_.begin(point.x, shiftColorDegrees_, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            SetCapture(hwnd_);
            setShiftColorFromPointer(point.x);
            return;
        }
        if (inside(toolsContent_, point) && inside(brushSlider_, point)) {
            capturedButton_ = button;
            gesture_ = Gesture::brushSize;
            sliderDrag_.begin(point.x, strokeSettings().size, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            SetCapture(hwnd_);
            setBrushSizeFromPointer(point.x);
            return;
        }
        if (inside(toolsScrollTrack_, point)) {
            const int travel = height(toolsScrollTrack_) - height(toolsScrollThumb_);
            if (!inside(toolsScrollThumb_, point) && travel > 0) {
                scrollTools(MulDiv(point.y - toolsScrollTrack_.top - height(toolsScrollThumb_) / 2, toolsScrollMax_, travel));
            }
            dragStart_ = point;
            dragValue_ = toolsScroll_;
            capturedButton_ = button;
            gesture_ = Gesture::scrollTools;
            SetCapture(hwnd_);
            invalidate();
            return;
        }
        if (const auto clicked = hitTab(point)) {
            pressedTab_ = clicked;
            capturedButton_ = button;
            SetCapture(hwnd_);
            return;
        }
        if (const auto clicked = hitFrame(point)) {
            pressedFrame_ = clicked;
            capturedButton_ = button;
            SetCapture(hwnd_);
            return;
        }
    }
    const bool right = button == PointerButton::right;
    if (button != PointerButton::middle) {
        hovered_ = hit(point);
        const bool rightAction = isSwatch(hovered_) || hovered_ == choosePrimary || hovered_ == chooseSecondary;
        if (hovered_ != none && enabled(hovered_) && (!right || rightAction)) {
            pressed_ = hovered_;
            capturedButton_ = button;
            SetCapture(hwnd_);
            invalidate();
            return;
        }
    }
    if (!inside(canvas_, point)) return;

    const auto pixel = canvasPixel(point);
    const bool onSelection = overSelection(pixel);
    const int selectionEdges = pendingPaste_ ? 0 : selectionResizeEdgesAt(point);
    if (pixel && button != PointerButton::middle && (GetKeyState(VK_CONTROL) & 0x8000)) {
        activeColors_[right ? 1 : 0] = tab().frame().compositeAt(*pixel);
        notice_.clear();
        invalidate();
        return;
    }
    const bool panWithLeft = button == PointerButton::left &&
        ((GetKeyState(VK_SPACE) & 0x8000) || (tool_ == hand && !onSelection && !pendingPaste_ && !selectionEdges));
    capturedButton_ = button;
    if (button == PointerButton::middle || panWithLeft) {
        dragStart_ = point;
        panStart_ = tab().pan;
        gesture_ = Gesture::pan;
        SetCapture(hwnd_);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return;
    }
    if (pendingPaste_) {
        if (!right) {
            positionPaste(imagePixel(point));
            finishPaste(true);
        }
        return;
    }
    if (tool_ == geometryTool) {
        if (right || !pixel) return;
        auto& frame = tab().frame();
        const auto image = imageRect();
        const auto& sprite = frame.editor.sprite();
        auto nearVertex = [&](Point v) {
            const int x = image.left + MulDiv(2 * v.x + 1, width(image), 2 * sprite.width);
            const int y = image.top + MulDiv(2 * v.y + 1, height(image), 2 * sprite.height);
            return std::abs(point.x - x) <= dp(6) && std::abs(point.y - y) <= dp(6);
        };
        auto& geometries = frame.layers[frame.activeLayer].geometries;
        const auto found = geometries.find(frame.editor.revision());
        if (!geometryDraft_ && frame.layers[frame.activeLayer].visible && found != geometries.end()) {
            for (int copy = 0; copy < 4; ++copy) {
                if ((copy & 1) && !found->second.mirrorH) continue;
                if ((copy & 2) && !found->second.mirrorV) continue;
                for (std::size_t i = 0; i < found->second.vertices.size(); ++i) {
                    auto vertex = found->second.vertices[i];
                    if (copy & 1) vertex.x = sprite.width - 1 - vertex.x;
                    if (copy & 2) vertex.y = sprite.height - 1 - vertex.y;
                    if (!nearVertex(vertex)) continue;
                    geometryDrag_ = found->second; geometryVertex_ = i;
                    geometryDragMirrorH_ = (copy & 1) != 0; geometryDragMirrorV_ = (copy & 2) != 0;
                    frame.editor.beginEdit(); gesture_ = Gesture::geometryVertex; SetCapture(hwnd_);
                    return;
                }
            }
        }
        Point endpoint = *pixel;
        bool closesGeometry = false;
        if (geometryDraft_ && geometryDraft_->vertices.size() >= 3) {
            for (int copy = 0; copy < 4; ++copy) {
                if (((copy & 1) && !geometryDraft_->mirrorH) || ((copy & 2) && !geometryDraft_->mirrorV)) continue;
                auto first = geometryDraft_->vertices.front();
                if (copy & 1) first.x = sprite.width - 1 - first.x;
                if (copy & 2) first.y = sprite.height - 1 - first.y;
                if (nearVertex(first)) { closesGeometry = true; break; }
            }
        }
        if (!closesGeometry && geometryDraft_ && !geometryDraft_->vertices.empty() && (GetKeyState(VK_SHIFT) & 0x8000))
            endpoint = constrainLineToSprite(geometryDraft_->vertices.back(), endpoint, sprite.width, sprite.height);
        if (closesGeometry) {
            if (frame.layers.size() >= 5) { notice_ = L"Cinq calques maximum : libérez un calque pour créer la géométrie."; invalidate(); return; }
            const int w = sprite.width, h = sprite.height;
            SpriteLayer layer;
            for (const auto& existing : frame.layers) layer.label = std::max(layer.label, existing.label + 1);
            layer.name = translate(L"Géométrie"); layer.editor.reset(Sprite(w, h));
            frame.layers.push_back(std::move(layer)); frame.selectLayer(frame.layers.size() - 1);
            frame.editor.beginEdit(); frame.editor.previewImage(rasterizeGeometry(w, h, *geometryDraft_)); frame.editor.finishEdit();
            frame.layers[frame.activeLayer].geometries[frame.editor.revision()] = *geometryDraft_;
            geometryDraft_.reset(); frame.layersChanged = true; frame.resizeHistory.clear(); frame.selectedLayers.clear(); frame.layerAnchor = frame.activeLayer;
            notice_ = L"Géométrie créée : glissez un sommet pour le déplacer.";
            updateTitle(); layout(); invalidate(true); return;
        }
        if (!geometryDraft_) {
            if (frame.layers.size() >= 5) { notice_ = L"Cinq calques maximum : libérez un calque pour créer la géométrie."; invalidate(); return; }
            geometryDraft_ = Geometry{{}, activeColors_[0], brushMirrorH_, brushMirrorV_};
        }
        if (geometryDraft_->vertices.size() < 4096) geometryDraft_->vertices.push_back(endpoint);
        notice_ = L"Placez les sommets, puis cliquez sur le premier pour fermer · Maj : 8 directions · Échap annule.";
        invalidate(); return;
    }
    if (tool_ == magic) {
        if (right || !pixel) return;
        auto& frame = tab().frame();
        const auto candidate = selectColorRegion(frame.composite(), *pixel);
        if (!candidate) return;
        const auto old = frame.selection;
        const auto mode = selectionEditFromKeys();
        if (mode == SelectionEdit::replace || (mode == SelectionEdit::add && !old)) frame.selection = candidate;
        else if (old) frame.selection = old->combinedWith(*candidate, mode == SelectionEdit::subtract,
                                                         frame.editor.sprite().width, frame.editor.sprite().height);
        if (frame.selection && (!old || !sameSelection(*old, *frame.selection))) rememberSelection();
        if (selectionScale_) SetWindowTextW(selectionScale_, L"100");
        pointerPixel_ = pixel; floatingPaste_.reset(); notice_.clear();
        layoutTools(); invalidate(); return;
    }
    if (button == PointerButton::left && selectionEdges) {
        auto source = selectionResizeSource();
        if (!source) return;
        resizeEdges_ = selectionEdges;
        beforeSelectionResizePaste_ = floatingPaste_;
        resizePasteOrigin_ = std::move(source);
        moveOrigin_ = *tab().frame().selection;
        resizeStartSize_ = {resizePasteOrigin_->pixels.image.width, resizePasteOrigin_->pixels.image.height};
        dragStart_ = point;
        tab().frame().editor.beginEdit();
        gesture_ = Gesture::resizeSelection;
        SetCapture(hwnd_);
        return;
    }
    if (button == PointerButton::left && (resizeEdges_ = resizeEdgesAt(point)) != 0) {
        auto& frame = tab().frame();
        floatingPaste_.reset();
        beforeResizeSelection_ = frame.selection;
        resizeStartSize_ = {frame.editor.sprite().width, frame.editor.sprite().height};
        resizeStartRect_ = imageRect();
        dragStart_ = point;
        panStart_ = tab().pan;
        frame.beginResize();
        gesture_ = Gesture::resizeSprite;
        SetCapture(hwnd_);
        return;
    }
    const bool selecting = isMarqueeTool(tool_);
    const auto edit = selecting ? selectionEditFromKeys() : SelectionEdit::replace;
    const bool movingPaste = button == PointerButton::left && onSelection &&
        (tool_ == hand || (selecting && edit == SelectionEdit::replace));
    if (tool_ != rotateFree && button != PointerButton::middle && !movingPaste) floatingPaste_.reset();
    if (tool_ == rotateFree && button == PointerButton::left && tab().frame().selection) {
        moveOrigin_ = *tab().frame().selection;
        rotationPasteOrigin_ = floatingPaste_;
        dragStart_ = point;
        rotationDegrees_ = 0;
        tab().frame().editor.beginEdit();
        gesture_ = Gesture::rotateSelection;
        SetCapture(hwnd_);
        invalidate();
        return;
    }
    if (button == PointerButton::left && onSelection && (tool_ == hand || (selecting && edit == SelectionEdit::replace))) {
        pointerPixel_ = pixel;
        notice_.clear();
        selectionStart_ = *pixel;
        moveOrigin_ = *tab().frame().selection;
        movePasteOrigin_ = floatingPaste_;
        moveMirrorH_ = brushMirrorH_ || (floatingPaste_ && floatingPaste_->mirrorH);
        moveMirrorV_ = brushMirrorV_ || (floatingPaste_ && floatingPaste_->mirrorV);
        moveFromMirrorH_ = moveFromMirrorV_ = false;
        const auto& sprite = tab().frame().editor.sprite();
        for (int copy = 0; copy < 4; ++copy) {
            if (((copy & 1) && !moveMirrorH_) || ((copy & 2) && !moveMirrorV_)) continue;
            const int x = (copy & 1) ? sprite.width - 1 - pixel->x : pixel->x;
            const int y = (copy & 2) ? sprite.height - 1 - pixel->y : pixel->y;
            if (moveOrigin_.contains(x, y)) { moveFromMirrorH_ = (copy & 1) != 0; moveFromMirrorV_ = (copy & 2) != 0; break; }
        }
        moveOffset_ = {};
        tab().frame().editor.beginEdit();
        gesture_ = Gesture::moveSelection;
        SetCapture(hwnd_);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return;
    }
    if (selecting) {
        if (right) return;
        pointerPixel_ = pixel;
        notice_.clear();
        selectionEdit_ = edit;
        selectionStart_ = imagePixel(point);
        gesture_ = Gesture::selection;
        updateSelection(selectionStart_);
        SetCapture(hwnd_);
        invalidate();
        return;
    }
    if (!pixel) return;
    pointerPixel_ = pixel;
    notice_.clear();
    drawingSelection_ = drawingSelection();
    const auto slot = right ? 1 : 0;
    if (tool_ == lineTool) {
        selectionStart_ = *pixel;
        strokeColor_ = activeColors_[slot];
        strokeBrush_ = brushSettings_;
        tab().frame().editor.beginEdit();
        gesture_ = Gesture::line;
        SetCapture(hwnd_);
        tab().frame().editor.previewLine(*pixel, *pixel, strokeColor_, drawingSelection_ ? &*drawingSelection_ : nullptr, strokeBrush_, brushMirrorH_, brushMirrorV_);
        invalidate(true);
        return;
    }
    if (isShapeTool(tool_)) {
        selectionStart_ = *pixel;
        strokeColor_ = activeColors_[slot];
        tab().frame().editor.beginEdit();
        gesture_ = Gesture::shape;
        SetCapture(hwnd_);
        updateShape(*pixel);
        invalidate(true);
        return;
    }
    if (tool_ == eyedropper) {
        activeColors_[slot] = tab().frame().compositeAt(*pixel);
        invalidate();
        return;
    }
    if (tool_ == hand || tool_ == rescale) return;

    if (usesStrokeSize()) tab().frame().editor.beginStroke();
    else tab().frame().editor.beginEdit();
    if (usesStrokeSize()) {
        gesture_ = Gesture::stroke;
        lastStroke_ = pixel;
        strokeColor_ = tool_ == eraser ? 0 : activeColors_[slot];
        strokeBrush_ = strokeSettings();
        SetCapture(hwnd_);
        invalidate(tab().frame().editor.line(*pixel, *pixel, strokeColor_, drawingSelection_ ? &*drawingSelection_ : nullptr, strokeBrush_, tool_ == eraser, brushMirrorH_, brushMirrorV_, tool_ == brush && shiftColorEnabled_ ? std::optional<int>{shiftColorDegrees_} : std::nullopt));
        return;
    }
    if (tool_ == fill) tab().frame().editor.fill(*pixel, activeColors_[slot], drawingSelection_ ? &*drawingSelection_ : nullptr, brushMirrorH_, brushMirrorV_);
    if (tool_ == replace) tab().frame().editor.replace(*pixel, activeColors_[slot], brushMirrorH_, brushMirrorV_);
    const bool changed = tab().frame().editor.finishEdit();
    drawingSelection_.reset();
    if (changed) updateTitle();
    invalidate(changed);
}

void App::pointerMove(POINT point) {
    if (gesture_ == Gesture::geometryVertex && geometryDrag_) {
        const auto pixel = canvasPixel(point, true);
        if (pixel) {
            const auto& sprite = tab().frame().editor.sprite();
            Point vertex = *pixel;
            if (geometryDragMirrorH_) vertex.x = sprite.width - 1 - vertex.x;
            if (geometryDragMirrorV_) vertex.y = sprite.height - 1 - vertex.y;
            geometryDrag_->vertices[geometryVertex_] = vertex;
            tab().frame().editor.previewImage(rasterizeGeometry(sprite.width, sprite.height, *geometryDrag_));
            invalidate(true);
        }
        return;
    }
    if (dragLayer_) {
        if (std::abs(point.x - layerDragStart_.x) >= dp(4) || std::abs(point.y - layerDragStart_.y) >= dp(4)) layerDragging_ = true;
        if (layerDragging_ && inside(layersPanel_, point)) {
            const int row = std::clamp(static_cast<int>((point.y - layersPanel_.top - dp(30)) / dp(26)), 0, static_cast<int>(tab().frame().layers.size()) - 1);
            dropLayer_ = tab().frame().layers.size() - 1 - static_cast<std::size_t>(row);
        }
        invalidate();
        return;
    }
    if (gesture_ == Gesture::resizeFolder || gesture_ == Gesture::resizeTools) {
        const auto now = GetTickCount64();
        if (!lastPanelLayout_ || now - lastPanelLayout_ >= 24) { lastPanelLayout_ = now; resizePanel(point); }
        return;
    }
    if (gesture_ == Gesture::brushSize) setBrushSizeFromPointer(point.x);
    if (gesture_ == Gesture::shiftColor) setShiftColorFromPointer(point.x);
    if (gesture_ == Gesture::gridOpacity) setGridOpacityFromPointer(point.x);
    if (gesture_ == Gesture::scrollTools) {
        const int travel = height(toolsScrollTrack_) - height(toolsScrollThumb_);
        if (travel > 0) scrollTools(dragValue_ + MulDiv(point.y - dragStart_.y, toolsScrollMax_, travel));
    }
    const Action previousHover = hovered_;
    hovered_ = hit(point);
    if (hovered_ != previousHover) {
        showGridTip_ = false; KillTimer(hwnd_, gridTipTimer);
        if (gridPanelOpen_ && (hovered_ == gridToggleVisible || hovered_ == gridToggleSnap))
            SetTimer(hwnd_, gridTipTimer, 600, nullptr);
    }
    hoveredTab_ = hitTab(point);
    hoveredFrame_ = hitFrame(point);
    hoveredSplitter_ = splitterAt(point);
    bool changed = false;
    if (gesture_ == Gesture::pan) {
        tab().pan = {panStart_.x + point.x - dragStart_.x, panStart_.y + point.y - dragStart_.y};
    }
    if (gesture_ == Gesture::resizeSprite) {
        const double scale = viewScale();
        const int dx = static_cast<int>(std::lround((point.x - dragStart_.x) / scale));
        const int dy = static_cast<int>(std::lround((point.y - dragStart_.y) / scale));
        const int w = std::clamp(resizeStartSize_.x + ((resizeEdges_ & 1) ? -dx : (resizeEdges_ & 2) ? dx : 0), 1, maxSpriteSize);
        const int h = std::clamp(resizeStartSize_.y + ((resizeEdges_ & 4) ? -dy : (resizeEdges_ & 8) ? dy : 0), 1, maxSpriteSize);
        auto& frame = tab().frame();
        if (w != frame.editor.sprite().width || h != frame.editor.sprite().height) {
            frame.previewResize(w, h, {(resizeEdges_ & 1) ? w - resizeStartSize_.x : 0,
                                              (resizeEdges_ & 4) ? h - resizeStartSize_.y : 0});
            frame.selection = w == resizeStartSize_.x && h == resizeStartSize_.y ? beforeResizeSelection_ : std::nullopt;
            tab().pan = panStart_;
            const auto next = imageRect();
            if (resizeEdges_ & 1) tab().pan.x += resizeStartRect_.right - next.right;
            if (resizeEdges_ & 2) tab().pan.x += resizeStartRect_.left - next.left;
            if (resizeEdges_ & 4) tab().pan.y += resizeStartRect_.bottom - next.bottom;
            if (resizeEdges_ & 8) tab().pan.y += resizeStartRect_.top - next.top;
            updateRescaleFields();
            changed = true;
        }
    }
    if (gesture_ == Gesture::resizeSelection && resizePasteOrigin_) {
        const double scale = viewScale();
        const int dx = static_cast<int>(std::lround((point.x - dragStart_.x) / scale));
        const int dy = static_cast<int>(std::lround((point.y - dragStart_.y) / scale));
        const int w = std::clamp(resizeStartSize_.x + ((resizeEdges_ & 1) ? -dx : (resizeEdges_ & 2) ? dx : 0), 1, maxSpriteSize);
        const int h = std::clamp(resizeStartSize_.y + ((resizeEdges_ & 4) ? -dy : (resizeEdges_ & 8) ? dy : 0), 1, maxSpriteSize);
        const Point origin{resizePasteOrigin_->origin.x + ((resizeEdges_ & 1) ? resizeStartSize_.x - w : 0),
                           resizePasteOrigin_->origin.y + ((resizeEdges_ & 4) ? resizeStartSize_.y - h : 0)};
        auto result = resizePaste(*resizePasteOrigin_, w, h, origin);
        if (result) {
            auto& frame = tab().frame();
            frame.editor.previewPasteOn(result->background, result->pixels, result->origin, result->mirrorH, result->mirrorV);
            frame.selection = result->pixels.shape.translated(result->origin).clippedTo(result->background.width, result->background.height);
            floatingPaste_ = std::move(result);
            changed = true;
        }
    }
    pointerPixel_ = canvasPixel(point);
    if (pendingPaste_ && gesture_ == Gesture::idle && inside(canvas_, point) && pressed_ == none && !pressedTab_ && !pressedFrame_) {
        positionPaste(imagePixel(point));
    }
    if (gesture_ == Gesture::moveSelection) {
        const auto end = imagePixel(point);
        const auto& sprite = tab().frame().editor.sprite();
        const Point offset{
            std::clamp((end.x - selectionStart_.x) * (moveFromMirrorH_ ? -1 : 1), -moveOrigin_.right, sprite.width - moveOrigin_.left),
            std::clamp((end.y - selectionStart_.y) * (moveFromMirrorV_ ? -1 : 1), -moveOrigin_.bottom, sprite.height - moveOrigin_.top),
        };
        if (offset.x != moveOffset_.x || offset.y != moveOffset_.y) {
            moveOffset_ = offset;
            if (movePasteOrigin_) {
                floatingPaste_ = *movePasteOrigin_;
                floatingPaste_->origin = {movePasteOrigin_->origin.x + offset.x, movePasteOrigin_->origin.y + offset.y};
                floatingPaste_->mirrorH = moveMirrorH_; floatingPaste_->mirrorV = moveMirrorV_;
                tab().frame().editor.previewPasteOn(floatingPaste_->background, floatingPaste_->pixels, floatingPaste_->origin, moveMirrorH_, moveMirrorV_);
            } else {
                tab().frame().editor.moveSelection(moveOrigin_, offset, moveMirrorH_, moveMirrorV_);
            }
            tab().frame().selection = moveOrigin_.translated(offset);
            changed = true;
        }
    }
    if (gesture_ == Gesture::rotateSelection) {
        const int angle = MulDiv(point.x - dragStart_.x, 96, dpi_) % 360;
        if (angle != rotationDegrees_) {
            rotationDegrees_ = angle;
            if (rotationPasteOrigin_) {
                auto result = transformPaste(*rotationPasteOrigin_, SelectionTransform::rotation, angle);
                if (result) {
                    tab().frame().editor.previewPasteOn(result->background, result->pixels, result->origin, result->mirrorH, result->mirrorV);
                    tab().frame().selection = result->pixels.shape.translated(result->origin);
                    floatingPaste_ = std::move(result);
                }
            } else {
                tab().frame().selection = tab().frame().editor.transformSelection(moveOrigin_, SelectionTransform::rotation, angle, brushMirrorH_, brushMirrorV_);
            }
            changed = true;
        }
    }
    if (gesture_ == Gesture::selection || gesture_ == Gesture::shape || gesture_ == Gesture::line || (gesture_ == Gesture::stroke && (lastStroke_ || pointerPixel_))) {
        const POINT visible{std::clamp(point.x, canvas_.left, canvas_.right - 1),
                            std::clamp(point.y, canvas_.top, canvas_.bottom - 1)};
        if (gesture_ == Gesture::selection) {
            updateSelection(imagePixel(visible));
        } else {
            const auto end = *canvasPixel(visible, true);
            if (gesture_ == Gesture::line) {
                const auto lineEnd = (GetKeyState(VK_SHIFT) & 0x8000) ? constrainLineDirection(selectionStart_, end) : end;
                tab().frame().editor.previewLine(selectionStart_, lineEnd, strokeColor_, drawingSelection_ ? &*drawingSelection_ : nullptr, strokeBrush_, brushMirrorH_, brushMirrorV_);
                changed = true;
            } else if (gesture_ == Gesture::shape) {
                const auto prior = shapePreview_;
                updateShape(end);
                changed = !prior || !sameSelection(*prior, *shapePreview_);
            } else {
                changed = tab().frame().editor.line(lastStroke_.value_or(end), end, strokeColor_, drawingSelection_ ? &*drawingSelection_ : nullptr, strokeBrush_, tool_ == eraser, brushMirrorH_, brushMirrorV_, tool_ == brush && shiftColorEnabled_ ? std::optional<int>{shiftColorDegrees_} : std::nullopt);
                lastStroke_ = pointerPixel_;
            }
        }
    }
    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
    TrackMouseEvent(&track);
    invalidate(changed);
}

void App::pointerUp(POINT point, PointerButton button) {
    if (selectionPanning_) {
        if (button == PointerButton::middle) {
            pointerMove(point);
            selectionPanning_ = false;
            gesture_ = Gesture::selection;
            pointerMove(point);
        } else if (button == capturedButton_) {
            pointerMove(point);
            selectionPanning_ = false;
            gesture_ = Gesture::selection;
            pointerMove(point);
            finishGesture();
        }
        return;
    }
    if (button != capturedButton_) return;
    if (dragLayer_) {
        const auto from = *dragLayer_;
        const auto to = dropLayer_.value_or(from);
        const bool moved = layerDragging_ && inside(layersPanel_, point) && from != to;
        dragLayer_.reset(); dropLayer_.reset(); layerDragging_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (moved) { tab().frame().moveLayer(from, to); tab().frame().selectedLayers.clear(); updateTitle(); invalidate(true); }
        else if (inside(layersPanel_, point)) perform(static_cast<Action>(firstLayer + from));
        return;
    }
    if (pressedTab_) {
        const auto pressed = *pressedTab_;
        pressedTab_.reset();
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (hitTab(point) == pressed) {
            if (pressed.close) closeDocument(pressed.index);
            else activateTab(pressed.index);
        }
        return;
    }
    if (pressedFrame_) {
        const auto pressed = pressedFrame_;
        pressedFrame_.reset();
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (hitFrame(point) == pressed) {
            selectFrame(*pressed);
            frameKeyboardFocus_ = true;
            notice_ = L"Image sélectionnée · Suppr pour la supprimer.";
            invalidate();
        }
        return;
    }
    if (pressed_ != none) {
        const auto action = pressed_;
        pressed_ = none;
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (hit(point) == action) perform(action, button);
        return;
    }
    if (gesture_ == Gesture::idle) return;
    if (gesture_ == Gesture::resizeFolder || gesture_ == Gesture::resizeTools) resizePanel(point);
    else pointerMove(point);
    finishGesture();
}

void App::finishGesture() {
    const auto previous = selectionPanning_ ? Gesture::selection : gesture_;
    selectionPanning_ = false;
    gesture_ = Gesture::idle;
    pressed_ = none;
    pressedTab_.reset();
    pressedFrame_.reset();
    dragLayer_.reset(); dropLayer_.reset(); layerDragging_ = false;
    if (GetCapture() == hwnd_) ReleaseCapture();
    auto& frame = tab().frame();
    if (previous == Gesture::geometryVertex && geometryDrag_) {
        if (frame.editor.finishEdit()) {
            frame.layers[frame.activeLayer].geometries[frame.editor.revision()] = *geometryDrag_;
            updateTitle();
        }
        geometryDrag_.reset();
        invalidate(true);
    }
    if (previous == Gesture::selection && marquee_) {
        const auto& sprite = frame.editor.sprite();
        const auto candidate = std::exchange(marquee_, std::nullopt);
        const auto old = frame.selection;
        if (selectionEdit_ == SelectionEdit::replace || (selectionEdit_ == SelectionEdit::add && !old)) {
            frame.selection = candidate->clippedTo(sprite.width, sprite.height);
        } else if (old) {
            frame.selection = old->combinedWith(*candidate, selectionEdit_ == SelectionEdit::subtract, sprite.width, sprite.height);
        }
        if (frame.selection && (!old || !sameSelection(*old, *frame.selection))) rememberSelection();
        if (selectionScale_) SetWindowTextW(selectionScale_, L"100");
        layoutTools();
    }
    if (previous == Gesture::rotateSelection) {
        setTool(toolBeforeRotation_);
        rememberSelection();
        rotationPasteOrigin_.reset();
    }
    if (previous == Gesture::resizeSelection) {
        const auto previousRevision = frame.editor.revision();
        if (frame.editor.finishEdit()) {
            if (frame.selectionRevisions.size() > 128) frame.selectionRevisions.clear();
            frame.selectionRevisions[previousRevision] = moveOrigin_;
            frame.selectionRevisions[frame.editor.revision()] = frame.selection;
            updateTitle();
            rememberSelection();
        } else {
            frame.selection = moveOrigin_;
            floatingPaste_ = beforeSelectionResizePaste_;
        }
        resizePasteOrigin_.reset();
        beforeSelectionResizePaste_.reset();
        if (selectionScale_) SetWindowTextW(selectionScale_, L"100");
        layoutTools();
    }
    if (previous == Gesture::stroke || previous == Gesture::line || previous == Gesture::moveSelection || previous == Gesture::rotateSelection || previous == Gesture::shape) {
        lastStroke_.reset();
        shapePreview_.reset();
        if (frame.editor.finishEdit()) updateTitle();
    }
    if (previous == Gesture::moveSelection && frame.selection) {
        const auto& sprite = frame.editor.sprite();
        if (frame.selection->left >= sprite.width || frame.selection->top >= sprite.height ||
            frame.selection->right <= 0 || frame.selection->bottom <= 0) {
            frame.selection.reset();
            floatingPaste_.reset();
            layoutTools();
        }
    }
    if (previous == Gesture::moveSelection) movePasteOrigin_.reset();
    drawingSelection_.reset();
    if (previous == Gesture::resizeSprite) {
        if (frame.finishResize()) updateTitle();
        beforeResizeSelection_.reset();
        updateRescaleFields();
    }
    invalidate();
}

void App::updateSelection(Point end) {
    if (tool_ == ellipse && (GetKeyState(VK_CONTROL) & 0x8000)) {
        const int radius = std::min(std::abs(end.x - selectionStart_.x), std::abs(end.y - selectionStart_.y));
        end.x = selectionStart_.x + (end.x < selectionStart_.x ? -radius : radius);
        end.y = selectionStart_.y + (end.y < selectionStart_.y ? -radius : radius);
    }
    marquee_ = Selection{std::min(selectionStart_.x, end.x), std::min(selectionStart_.y, end.y),
                         std::max(selectionStart_.x, end.x) + 1, std::max(selectionStart_.y, end.y) + 1, tool_ == ellipse};
}

std::optional<Selection> App::drawingSelection() const {
    const auto& frame = tab().frame();
    if (!frame.selection || (!brushMirrorH_ && !brushMirrorV_)) return frame.selection;
    const auto& sprite = frame.editor.sprite();
    auto result = frame.selection->clippedTo(sprite.width, sprite.height);
    if (!result) return frame.selection;
    for (int copy = 1; result && copy < 4; ++copy) {
        if (((copy & 1) && !brushMirrorH_) || ((copy & 2) && !brushMirrorV_)) continue;
        const auto reflected = frame.selection->reflected(sprite.width, sprite.height, copy & 1, copy & 2);
        result = result->combinedWith(reflected, false, sprite.width, sprite.height);
    }
    return result;
}

void App::updateShape(Point end) {
    const bool ellipseShape = tool_ == circleOutline || tool_ == circleFilled;
    const Selection next = shapeBounds(selectionStart_, end, ellipseShape, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
    if (shapePreview_ && sameSelection(*shapePreview_, next)) return;
    shapePreview_ = next;
    tab().frame().editor.previewShape(next, tool_ == circleFilled || tool_ == rectangleFilled, strokeColor_,
                                     drawingSelection_ ? &*drawingSelection_ : nullptr, brushMirrorH_, brushMirrorV_);
}

void App::rememberSelection() {
    if (!tab().frame().selection) return;
    const auto current = *tab().frame().selection;
    std::erase_if(selectionHistory_, [&](const Selection& item) { return sameSelection(item, current); });
    selectionHistory_.insert(selectionHistory_.begin(), current);
    if (selectionHistory_.size() > selectionHistoryLimit) selectionHistory_.pop_back();
    historyOffset_ = 0;
    layoutHistory();
}

void App::restoreSelection(std::size_t index) {
    const auto& shape = selectionHistory_[index];
    const auto& image = tab().frame().editor.sprite();
    const int left = std::clamp(shape.left, 0, std::max(0, image.width - (shape.right - shape.left)));
    const int top = std::clamp(shape.top, 0, std::max(0, image.height - (shape.bottom - shape.top)));
    tab().frame().selection = shape.translated({left - shape.left, top - shape.top});
    layoutTools();
    notice_.clear();
    invalidate();
}

void App::copyActiveSelection() {
    const auto& frame = tab().frame();
    const auto copy = floatingPaste_ ? std::optional<SelectionPixels>{floatingPaste_->pixels}
                                     : copyPixels(frame.editor.sprite(), *frame.selection);
    notice_ = copy && writeSelectionClipboard(hwnd_, *copy) ? L"Sélection copiée." : L"Impossible de copier la sélection.";
}

void App::beginPaste() {
    auto pixels = readSelectionClipboard(hwnd_);
    if (!pixels) {
        notice_ = L"Aucune sélection SpriteEditor dans le presse-papiers.";
        return;
    }
    auto& frame = tab().frame();
    floatingPaste_.reset();
    pasteBackground_ = frame.editor.sprite();
    beforePasteSelection_ = frame.selection;
    pendingPaste_ = std::move(pixels);
    pasteOrigin_.reset();
    frame.editor.beginEdit();
    const auto& sprite = frame.editor.sprite();
    positionPaste({sprite.width / 2, sprite.height / 2});
    SetFocus(hwnd_);
    layoutTools();
}

void App::positionPaste(Point center) {
    auto& frame = tab().frame();
    const auto& sprite = frame.editor.sprite();
    const auto& patch = pendingPaste_->image;
    const Point origin{
        std::clamp(center.x - patch.width / 2, 0, std::max(0, sprite.width - patch.width)),
        std::clamp(center.y - patch.height / 2, 0, std::max(0, sprite.height - patch.height)),
    };
    if (pasteOrigin_ && pasteOrigin_->x == origin.x && pasteOrigin_->y == origin.y) return;
    pasteOrigin_ = origin;
    frame.editor.previewPaste(*pendingPaste_, origin, brushMirrorH_, brushMirrorV_);
    frame.selection = pendingPaste_->shape.translated(origin);
    invalidate(true);
}

void App::finishPaste(bool commit) {
    auto& frame = tab().frame();
    if (commit) {
        if (frame.editor.finishEdit()) updateTitle();
        floatingPaste_ = FloatingPaste{std::move(*pasteBackground_), *pendingPaste_, *pasteOrigin_, brushMirrorH_, brushMirrorV_};
        const auto& sprite = frame.editor.sprite();
        frame.selection = frame.selection->clippedTo(sprite.width, sprite.height);
        rememberSelection();
        notice_ = L"Sélection collée.";
    } else {
        frame.editor.cancelEdit();
        frame.selection = beforePasteSelection_;
        notice_.clear();
    }
    pendingPaste_.reset();
    pasteBackground_.reset();
    beforePasteSelection_.reset();
    pasteOrigin_.reset();
    if (tool_ == rotateFree && !frame.selection) setTool(toolBeforeRotation_);
    else layoutTools();
    invalidate(true);
}

void App::transformSelection(SelectionTransform transform, int degrees) {
    auto& frame = tab().frame();
    if (!frame.selection) return;
    frame.editor.beginEdit();
    if (floatingPaste_) {
        auto result = transformPaste(*floatingPaste_, transform, degrees);
        if (result) {
            frame.editor.previewPasteOn(result->background, result->pixels, result->origin, result->mirrorH, result->mirrorV);
            frame.selection = result->pixels.shape.translated(result->origin);
            floatingPaste_ = std::move(result);
        }
    } else {
        frame.selection = frame.editor.transformSelection(*frame.selection, transform, degrees, brushMirrorH_, brushMirrorV_);
    }
    if (frame.editor.finishEdit()) updateTitle();
    layoutTools();
    rememberSelection();
    invalidate(true);
}

void App::perform(Action action, PointerButton button) {
    if (action == deselect && geometryDraft_) {
        geometryDraft_.reset(); notice_ = L"Géométrie annulée."; invalidate(); return;
    }
    if (action == deselect && gesture_ == Gesture::geometryVertex) {
        tab().frame().editor.cancelEdit(); geometryDrag_.reset(); gesture_ = Gesture::idle;
        if (GetCapture() == hwnd_) ReleaseCapture();
        invalidate(true); return;
    }
    if ((action >= firstLayer && action < firstLayer + 5) || action == addLayer || action == deleteLayer || action == undo || action == redo)
        geometryDraft_.reset();
    if (action != recenterSprite) stopFocusAnimation();
    if (action != deleteSelection) frameKeyboardFocus_ = false;
    setFileHover({});
    if (playing_ && action != togglePlayback && action != toggleLoop && action != fpsDown && action != fpsUp) setPlaying(false);
    if (pendingPaste_ && !(action >= firstGridColor && action < firstGridColor + gridPalette.size()) && action != gridMenu && action != gridToggleVisible && action != gridToggleSnap && action != gridPanel && action != brushMirrorH && action != brushMirrorV && action != toggleSpritePreviews && action != recenterSprite && action != zoomIn && action != zoomOut && action != zoomActual) {
        finishPaste(action != deselect);
        if (action == deselect) return;
    }
    if (!(action >= firstGridColor && action < firstGridColor + gridPalette.size()) && action != rotateLeft && action != rotateRight && action != rotateFree &&
        action != gridMenu && action != gridToggleVisible && action != gridToggleSnap && action != gridPanel &&
        action != mirrorHorizontal && action != mirrorVertical && action != brushMirrorH && action != brushMirrorV && action != toggleSpritePreviews && action != recenterSprite &&
        action != zoomIn && action != zoomOut && action != zoomActual && action != deselect && action != copySelection && action != applySelectionScale &&
        action != toggleLoop && action != fpsDown && action != fpsUp &&
        action != fileMenu && action != toolsMenu && !(action >= brush && action <= geometryTool)) {
        floatingPaste_.reset();
    }
    if (action == deselect && gesture_ == Gesture::selection) {
        marquee_.reset();
        finishGesture();
        return;
    }
    if (action == deselect && gesture_ == Gesture::resizeSprite) {
        tab().frame().cancelResize();
        tab().frame().selection = beforeResizeSelection_;
        tab().pan = panStart_;
        beforeResizeSelection_.reset();
        gesture_ = Gesture::idle;
        if (GetCapture() == hwnd_) ReleaseCapture();
        updateRescaleFields();
        invalidate(true);
        return;
    }
    if (action == deselect && gesture_ == Gesture::resizeSelection) {
        tab().frame().editor.cancelEdit();
        tab().frame().selection = moveOrigin_;
        floatingPaste_ = beforeSelectionResizePaste_;
        resizePasteOrigin_.reset();
        beforeSelectionResizePaste_.reset();
        gesture_ = Gesture::idle;
        if (GetCapture() == hwnd_) ReleaseCapture();
        invalidate(true);
        return;
    }
    if (action == deselect && (gesture_ == Gesture::rotateSelection || gesture_ == Gesture::shape || gesture_ == Gesture::line)) {
        tab().frame().editor.cancelEdit();
        if (gesture_ == Gesture::rotateSelection) {
            tab().frame().selection = moveOrigin_;
            floatingPaste_ = std::move(rotationPasteOrigin_);
            rotationPasteOrigin_.reset();
        }
        gesture_ = Gesture::idle;
        shapePreview_.reset();
        if (GetCapture() == hwnd_) ReleaseCapture();
        invalidate(true);
        return;
    }
    if (action == deselect && gesture_ == Gesture::moveSelection) {
        tab().frame().editor.moveSelection(moveOrigin_, {});
        if (movePasteOrigin_) floatingPaste_ = *movePasteOrigin_;
        tab().frame().selection = moveOrigin_;
        invalidate(true);
    }
    if (gesture_ != Gesture::idle || pressedTab_ || pressedFrame_ || pressed_ != none) finishGesture();
    if (!enabled(action)) return;
    if (action >= firstGridColor && action < firstGridColor + gridPalette.size()) {
        grid_.color = gridPalette[action - firstGridColor];
        gridUpdating_ = true;
        SetWindowTextW(gridColorEdit_, colorName(grid_.color).c_str());
        gridUpdating_ = false;
        invalidate();
        return;
    }
    if (action >= firstHistory && action < firstHistory + selectionHistory_.size()) {
        restoreSelection(action - firstHistory);
        return;
    }
    if (action >= firstLayer && action < firstLayer + 5) {
        if (pendingPaste_) finishPaste(true);
        auto& frame = tab().frame();
        const auto index = static_cast<std::size_t>(action - firstLayer);
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (frame.selectedLayers.empty()) frame.selectedLayers.push_back(frame.activeLayer);
        if (shift) {
            frame.selectedLayers.clear();
            for (auto i = std::min(frame.layerAnchor, index); i <= std::max(frame.layerAnchor, index); ++i) frame.selectedLayers.push_back(i);
        } else if (ctrl) {
            auto it = std::find(frame.selectedLayers.begin(), frame.selectedLayers.end(), index);
            if (it == frame.selectedLayers.end()) frame.selectedLayers.push_back(index);
            else if (frame.selectedLayers.size() > 1) frame.selectedLayers.erase(it);
            frame.layerAnchor = index;
        } else { frame.selectedLayers = {index}; frame.layerAnchor = index; }
        if (std::find(frame.selectedLayers.begin(), frame.selectedLayers.end(), index) != frame.selectedLayers.end()) frame.selectLayer(index);
        else frame.selectLayer(frame.selectedLayers.back());
        updateRescaleFields();
        layout(); invalidate(true); return;
    }
    if (action >= firstLayerVisibility && action < firstLayerVisibility + 5) {
        auto& frame = tab().frame();
        frame.layers[action - firstLayerVisibility].visible = !frame.layers[action - firstLayerVisibility].visible;
        frame.layersChanged = true;
        updateTitle(); invalidate(true); return;
    }
    if (action == addLayer || action == deleteLayer) {
        if (pendingPaste_) finishPaste(true);
        auto& frame = tab().frame();
        if (action == addLayer && frame.layers.size() < 5) {
            const auto& image = frame.editor.sprite();
            SpriteLayer layer;
            for (const auto& existing : frame.layers) layer.label = std::max(layer.label, existing.label + 1);
            layer.name = L"new_layer";
            layer.editor.reset(Sprite(image.width, image.height));
            frame.layers.push_back(std::move(layer));
            frame.selectLayer(frame.layers.size() - 1);
        } else if (action == deleteLayer && frame.layers.size() > 1) {
            if (MessageBoxW(hwnd_, translate(L"Supprimer le calque sélectionné et son contenu ?").c_str(), appName, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
            const auto index = frame.activeLayer;
            frame.selectLayer(index == 0 ? 1 : index - 1);
            frame.layers.erase(frame.layers.begin() + index);
            if (index < frame.activeLayer) --frame.activeLayer;
        } else return;
        frame.resizeHistory.clear(); frame.selectedLayers.clear(); frame.layerAnchor = frame.activeLayer;
        frame.layersChanged = true;
        updateTitle(); layout(); invalidate(true);
        if (action == addLayer) beginLayerRename(frame.activeLayer);
        return;
    }
    if (isSwatch(action)) {
        activeColors_[button == PointerButton::right ? 1 : 0] = palette[action - firstSwatch];
        notice_.clear();
        invalidate();
        return;
    }
    if (action >= brush && action <= geometryTool) {
        if (!enabled(action)) return;
        setTool(action);
        notice_.clear();
        invalidate();
        return;
    }
    switch (action) {
    case fileMenu:
    case toolsMenu: showCommandMenu(action); break;
    case outlineSprite: addOutline(); break;
    case newSprite: newDocument(); break;
    case gridMenu: showGridMenu(); break;
    case gridToggleVisible: grid_.visible = !grid_.visible; break;
    case gridToggleSnap: grid_.snap = !grid_.snap; break;
    case gridPanel: break;
    case toggleShiftColor: shiftColorEnabled_ = !shiftColorEnabled_; break;
    case brushMirrorH:
    case brushMirrorV:
        if (action == brushMirrorH) brushMirrorH_ = !brushMirrorH_;
        else brushMirrorV_ = !brushMirrorV_;
        if (geometryDraft_) { geometryDraft_->mirrorH = brushMirrorH_; geometryDraft_->mirrorV = brushMirrorV_; }
        if (pendingPaste_ && pasteOrigin_)
            tab().frame().editor.previewPaste(*pendingPaste_, *pasteOrigin_, brushMirrorH_, brushMirrorV_);
        invalidate(true);
        break;
    case toggleCenter: grid_.center = !grid_.center; invalidate(); break;
    case addFrame: {
        if (!tab().animation) break;
        const auto& source = tab().frame().editor.sprite();
        SpriteFrame frame;
        frame.editor.reset(Sprite(source.width, source.height));
        frame.layersChanged = true; frame.newFrame = true;
        std::size_t number = 0;
        for (std::size_t i = 0; i < tab().frames.size(); ++i) {
            auto& item = tab().frames[i];
            if (item.path.empty()) item.path = tab().path.empty() ? fs::path(std::to_wstring(i) + L".png") : tab().path / (std::to_wstring(i) + L".png");
            const auto stem = item.path.stem().native();
            if (stem.empty() || !std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) continue;
            if (stem.size() > 9) { alert(L"Numéro d’image trop grand."); return; }
            number = std::max(number, static_cast<std::size_t>(std::stoull(stem)) + 1);
        }
        for (;;) {
            const auto name = std::to_wstring(number) + L".png";
            const bool used = std::any_of(tab().frames.begin(), tab().frames.end(), [&](const SpriteFrame& item) {
                return _wcsicmp(item.path.filename().c_str(), name.c_str()) == 0;
            }) || std::any_of(tab().deletedFramePaths.begin(), tab().deletedFramePaths.end(), [&](const fs::path& item) {
                return _wcsicmp(item.filename().c_str(), name.c_str()) == 0;
            });
            std::error_code ec;
            const bool onDisk = !tab().path.empty() && fs::exists(tab().path / name, ec);
            if (ec) { alert(L"Impossible de vérifier le nom de la nouvelle image."); return; }
            if (!used && !onDisk) { frame.path = tab().path.empty() ? fs::path(name) : tab().path / name; break; }
            ++number;
        }
        tab().frames.push_back(std::move(frame));
        selectFrame(tab().frames.size() - 1);
        updateTitle(); layoutTimeline(); invalidate(true); break;
    }
    case openSprite: {
        for (const auto& path : fileDialog(FileMode::open)) loadDocument(path);
        break;
    }
    case openAnimation: {
        const auto paths = fileDialog(FileMode::animation);
        if (!paths.empty()) loadAnimation(paths.front());
        break;
    }
    case reloadAnimation: refreshAnimation(); break;
    case previousFrame:
        selectFrame(tab().currentFrame == 0 ? tab().frames.size() - 1 : tab().currentFrame - 1);
        break;
    case nextFrame: selectFrame((tab().currentFrame + 1) % tab().frames.size()); break;
    case togglePlayback: setPlaying(!playing_); break;
    case stopPlayback: setPlaying(false); selectFrame(0); break;
    case toggleLoop: tab().loop = !tab().loop; invalidate(); break;
    case fpsDown:
    case fpsUp:
        tab().fps = std::clamp(tab().fps + (action == fpsUp ? 1 : -1), 1, 60);
        if (playing_) SetTimer(hwnd_, playbackTimer, static_cast<UINT>(std::max(1, 1000 / tab().fps)), nullptr);
        invalidate();
        break;
    case historyPrevious:
    case historyNext:
        if (action == historyPrevious) historyOffset_ -= selectionsPerPage;
        else historyOffset_ += selectionsPerPage;
        hovered_ = none;
        layoutHistory();
        break;
    case useSelectionBrush:
        brushSettings_.custom = tab().frame().selection;
        tab().frame().selection.reset();
        setTool(brush);
        notice_ = L"Pinceau personnalisé activé.";
        break;
    case resetCustomBrush: brushSettings_.custom.reset(); layoutTools(); break;
    case applyRescale: applySpriteRescale(); break;
    case applySelectionScale: applySelectionPercentage(); break;
    case rotateLeft: transformSelection(SelectionTransform::rotation, -90); break;
    case rotateRight: transformSelection(SelectionTransform::rotation, 90); break;
    case mirrorHorizontal: transformSelection(SelectionTransform::mirrorHorizontal); break;
    case mirrorVertical: transformSelection(SelectionTransform::mirrorVertical); break;
    case rotateFree:
        if (tool_ != rotateFree) toolBeforeRotation_ = tool_;
        setTool(action);
        notice_.clear();
        break;
    case circleOutline:
    case circleFilled:
    case rectangleOutline:
    case rectangleFilled:
        setTool(action);
        notice_.clear();
        break;
    case saveSprite: saveDocument(false); break;
    case saveAs: saveDocument(true); break;
    case saveAll: saveAllDocuments(); break;
    case closeTab: closeDocument(activeTab_); break;
    case preferences:
        if (openPreferences(instance_, hwnd_)) applyTheme();
        break;
    case quitApp: SendMessageW(hwnd_, WM_CLOSE, 0, 0); return;
    case previousTab: activateTab(activeTab_ == 0 ? tabs_.size() - 1 : activeTab_ - 1); break;
    case nextTab: activateTab((activeTab_ + 1) % tabs_.size()); break;
    case scrollTabsLeft:
    case scrollTabsRight:
        if (action == scrollTabsLeft) --firstTab_;
        else ++firstTab_;
        hoveredTab_.reset();
        layoutTabs(false);
        break;
    case undo:
    case redo: {
        const bool restored = action == undo ?
            tab().frameHistory.undo(tab().frames, tab().deletedFramePaths, !tab().path.empty(), tab().currentFrame, tab().framesChanged) :
            tab().frameHistory.redo(tab().frames, tab().deletedFramePaths, !tab().path.empty(), tab().currentFrame, tab().framesChanged);
        if (restored) {
            selectFrame(tab().currentFrame); updateTitle(); layout();
            refreshFiles();
            notice_ = action == undo ? L"Suppression de l’image annulée." : L"Suppression de l’image rétablie.";
            invalidate(true); break;
        }
        if (tab().frame().restoreMerge(action == undo)) {
            notice_ = action == undo ? L"Fusion des calques annulée." : L"Fusion des calques rétablie.";
            updateRescaleFields(); updateTitle(); layout(); invalidate(true); break;
        }
        const int oldWidth = tab().frame().editor.sprite().width;
        const int oldHeight = tab().frame().editor.sprite().height;
        const auto resizeResult = tab().frame().restoreResize(action == undo);
        if (resizeResult == ResizeHistoryResult::blocked) {
            notice_ = L"Annulez d’abord les modifications des autres calques avant le redimensionnement.";
            invalidate(); break;
        }
        if (resizeResult == ResizeHistoryResult::restored ||
            (resizeResult == ResizeHistoryResult::notResize && (action == undo ? tab().frame().editor.undo() : tab().frame().editor.redo()))) {
            if (resizeResult == ResizeHistoryResult::notResize && tab().frame().layers.size() > 1 && (oldWidth != tab().frame().editor.sprite().width || oldHeight != tab().frame().editor.sprite().height)) {
                if (action == undo) tab().frame().editor.redo(); else tab().frame().editor.undo();
                notice_ = L"Le redimensionnement dans l’historique nécessite un seul calque.";
                invalidate(); break;
            }
            if (tool_ == hand || oldWidth != tab().frame().editor.sprite().width || oldHeight != tab().frame().editor.sprite().height) {
                tab().frame().selection.reset();
                layoutTools();
            }
            const auto selection = tab().frame().selectionRevisions.find(tab().frame().editor.revision());
            if (selection != tab().frame().selectionRevisions.end()) {
                tab().frame().selection = selection->second;
                layoutTools();
            }
            updateRescaleFields();
            notice_ = action == undo ? L"Dernière modification annulée." : L"Modification rétablie.";
            updateTitle();
            invalidate(true);
        }
        break;
    }
    case chooseFolder: {
        auto paths = fileDialog(FileMode::folder);
        if (!paths.empty()) setFolder(std::move(paths.front()));
        break;
    }
    case refreshFolder: refreshFiles(); break;
    case favoriteFolders: showFavoriteFolders(); break;
    case choosePrimary: pickColor(false); break;
    case chooseSecondary: pickColor(true); break;
    case brushSmaller: --strokeSettings().size; break;
    case brushLarger: ++strokeSettings().size; break;
    case brushRound: brushSettings_.shape = BrushShape::round; break;
    case brushSquare: brushSettings_.shape = BrushShape::square; break;
    case toggleSpritePreviews: spritePreviewsVisible_ = !spritePreviewsVisible_; pointerPixel_.reset(); break;
    case zoomOut: setZoom(canvas_view::stepZoom(tab().zoom, -1, false), canvasCenter()); break;
    case zoomActual: setZoom(actualSize, canvasCenter(), true); break;
    case zoomIn: setZoom(canvas_view::stepZoom(tab().zoom, 1, false), canvasCenter()); break;
    case recenterSprite:
        SetFocus(hwnd_);
        startFocusAnimation();
        return;
    case copySelection: copyActiveSelection(); break;
    case pasteSelection: beginPaste(); break;
    case selectAll:
        tab().frame().selection = Selection{0, 0, tab().frame().editor.sprite().width, tab().frame().editor.sprite().height, false};
        layoutTools();
        rememberSelection();
        notice_.clear();
        break;
    case deselect:
        floatingPaste_.reset();
        tab().frame().selection.reset();
        if (tool_ == rotateFree) setTool(toolBeforeRotation_);
        else layoutTools();
        notice_.clear();
        break;
    case deleteSelection:
        if (layerKeyboardFocus_) { perform(deleteLayer); break; }
        if (frameKeyboardFocus_ && tab().animation) { deleteSelectedFrame(); break; }
        if (tab().frame().selection) {
            tab().frame().editor.beginEdit();
            tab().frame().editor.clear(*tab().frame().selection);
            if (tab().frame().editor.finishEdit()) {
                notice_.clear();
                updateTitle();
                invalidate(true);
            }
        }
        break;
    default: break;
    }
    invalidate();
}

void App::invalidate(bool preview) {
    previewDirty_ |= preview;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::updateTitle() const {
    const std::wstring title = tab().name() + (tab().dirty() ? L" *" : L"") + L" — " + appName;
    SetWindowTextW(hwnd_, title.c_str());
}

void App::alert(const std::wstring& error) const {
    errorNotice_.clear();
    std::size_t start = 0;
    while (start <= error.size()) {
        const auto end = error.find(L'\n', start);
        if (!errorNotice_.empty()) errorNotice_ += L' ';
        errorNotice_ += translate(error.substr(start, end == std::wstring::npos ? end : end - start));
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    SetTimer(hwnd_, warningTimer, 8000, nullptr);
    InvalidateRect(hwnd_, &status_, FALSE);
}

std::vector<fs::path> App::fileDialog(FileMode mode) const {
    const bool saving = mode == FileMode::save || mode == FileMode::spriteFolder;
    const bool folder = mode == FileMode::folder || mode == FileMode::animation;
    ComPtr<IFileDialog> dialog;
    const CLSID& dialogClass = saving ? CLSID_FileSaveDialog : CLSID_FileOpenDialog;
    HRESULT hr = CoCreateInstance(dialogClass, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf()));
    FILEOPENDIALOGOPTIONS options = 0;
    if (SUCCEEDED(hr)) hr = dialog->GetOptions(&options);
    if (folder) options |= FOS_PICKFOLDERS;
    if (mode == FileMode::open) options |= FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST;
    if (SUCCEEDED(hr)) hr = dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
    if (SUCCEEDED(hr)) {
        dialog->SetTitle(translate(mode == FileMode::animation ? L"Choisir un dossier spr_" :
                         (folder ? L"Choisir le dossier de travail" : (saving ? L"Enregistrer le sprite" : L"Ouvrir des sprites"))).c_str());
        ComPtr<IShellItem> initialFolder;
        if (SUCCEEDED(SHCreateItemFromParsingName(folder_.c_str(), nullptr, IID_PPV_ARGS(initialFolder.GetAddressOf())))) {
            dialog->SetFolder(initialFolder.Get());
        }
        if (mode == FileMode::spriteFolder) {
            dialog->SetTitle(translate(L"Créer le dossier du sprite").c_str());
            dialog->SetFileName(tab().name().c_str());
        } else if (mode == FileMode::open) {
            const COMDLG_FILTERSPEC types[]{
                {L"Images (*.png;*.jpeg;*.jpg;*.webp)", L"*.png;*.jpeg;*.jpg;*.webp"},
                {L"PNG (*.png)", L"*.png"},
                {L"JPEG (*.jpeg;*.jpg)", L"*.jpeg;*.jpg"},
                {L"WebP (*.webp)", L"*.webp"}
            };
            hr = dialog->SetFileTypes(static_cast<UINT>(std::size(types)), types);
            if (SUCCEEDED(hr)) hr = dialog->SetFileTypeIndex(1);
        } else if (mode == FileMode::save) {
            const COMDLG_FILTERSPEC pngType{L"PNG (*.png)", L"*.png"};
            hr = dialog->SetFileTypes(1, &pngType);
            if (SUCCEEDED(hr)) hr = dialog->SetDefaultExtension(L"png");
            if (SUCCEEDED(hr)) {
                auto name = tab().path.empty() ? fs::path(L"sprite.png") : tab().path.filename();
                if (_wcsicmp(name.extension().c_str(), L".png") != 0) name.replace_extension(L".png");
                hr = dialog->SetFileName(name.c_str());
            }
        }
    }
    if (SUCCEEDED(hr)) hr = dialog->Show(hwnd_);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};

    std::vector<fs::path> paths;
    const auto appendPath = [&](IShellItem& item) {
        PWSTR path = nullptr;
        const auto result = item.GetDisplayName(SIGDN_FILESYSPATH, &path);
        if (SUCCEEDED(result)) {
            paths.emplace_back(path);
            CoTaskMemFree(path);
        }
        return result;
    };
    if (SUCCEEDED(hr) && mode == FileMode::open) {
        ComPtr<IFileOpenDialog> open;
        ComPtr<IShellItemArray> items;
        hr = dialog.As(&open);
        if (SUCCEEDED(hr)) hr = open->GetResults(items.GetAddressOf());
        DWORD count = 0;
        if (SUCCEEDED(hr)) hr = items->GetCount(&count);
        for (DWORD i = 0; SUCCEEDED(hr) && i < count; ++i) {
            ComPtr<IShellItem> item;
            hr = items->GetItemAt(i, item.GetAddressOf());
            if (SUCCEEDED(hr)) hr = appendPath(*item.Get());
        }
    } else if (SUCCEEDED(hr)) {
        ComPtr<IShellItem> item;
        hr = dialog->GetResult(item.GetAddressOf());
        if (SUCCEEDED(hr)) hr = appendPath(*item.Get());
    }
    if (FAILED(hr)) alert(L"Impossible d’afficher le dialogue ou de lire le chemin sélectionné.");
    return paths;
}

void App::addDocument(SpriteFrame frame) {
    const bool reuseBlank = tabs_.size() == 1 && tab().path.empty() && tab().untitled == 0 &&
                            !tab().dirty() && !tab().frame().editor.canUndo() && !tab().frame().editor.canRedo();
    if (!reuseBlank) {
        tabs_.emplace_back();
        activeTab_ = tabs_.size() - 1;
    }
    tab().animation = false;
    tab().path = frame.path;
    tab().frame() = std::move(frame);
    tab().untitled = tab().path.empty() ? nextUntitled_++ : 0;
    activateTab(activeTab_);
    setFitZoom();
}

void App::activateTab(std::size_t index) {
    geometryDraft_.reset();
    stopFocusAnimation();
    if (pendingPaste_) finishPaste(true);
    floatingPaste_.reset();
    setPlaying(false);
    activeTab_ = index;
    frameKeyboardFocus_ = false;
    updateRescaleFields();
    if (tool_ == rotateFree && !tab().frame().selection) tool_ = toolBeforeRotation_;
    pointerPixel_.reset();
    hoveredTab_.reset();
    hoveredFrame_.reset();
    notice_.clear();
    wheelRemainder_ = 0;
    layout();
    updateTitle();
    invalidate(true);
}

void App::closeDocument(std::size_t index) {
    if (layerRename_ && !finishLayerRename(true, false)) return;
    if (tabRename_ && !finishTabRename(true, false)) return;
    if (pendingPaste_) finishPaste(true);
    const auto previous = activeTab_;
    if (tabs_[index].dirty()) {
        activateTab(index);
        if (!confirmClose()) return;
    }
    tabs_.erase(tabs_.begin() + index);
    if (tabs_.empty()) {
        tabs_.emplace_back();
        activeTab_ = 0;
        activateTab(0);
        refreshFiles();
        setFitZoom();
        return;
    }
    activateTab(index < previous ? previous - 1 : std::min(previous, tabs_.size() - 1));
    refreshFiles();
}

std::optional<std::size_t> App::findDocument(const fs::path& path) const {
    if (path.empty()) return {};
    for (std::size_t i = 0; i < tabs_.size(); ++i) {
        const auto& doc = tabs_[i];
        if (samePath(doc.path, path)) return i;
        if (doc.animation && std::any_of(doc.frames.begin(), doc.frames.end(), [&](const SpriteFrame& frame) { return samePath(frame.path, path); })) return i;
    }
    return {};
}

void App::newDocument(const std::optional<fs::path>& destination) {
    NewSpriteSettings settings;
    const auto result = DialogBoxParamW(instance_, MAKEINTRESOURCEW(ID_NEW_SPRITE), hwnd_, newSpriteDialog,
                                        reinterpret_cast<LPARAM>(&settings));
    if (result == -1) alert(L"Impossible d’afficher les dimensions du nouveau sprite.");
    if (result == IDOK) {
        std::optional<Sprite> blank;
        try { blank.emplace(settings.dimensions.x, settings.dimensions.y); }
        catch (const std::bad_alloc&) { alert(L"Mémoire insuffisante pour créer ce sprite."); return; }
        if (destination) {
            std::error_code ec;
            fs::path created;
            for (unsigned number = 1; number < 10000; ++number) {
                const auto name = number == 1 ? L"spr_new" : L"spr_new (" + std::to_wstring(number) + L")";
                const auto candidate = *destination / name;
                if (fs::create_directory(candidate, ec)) { created = candidate; break; }
                if (ec && ec != std::errc::file_exists) { alert(L"Impossible de créer le dossier du sprite."); return; }
                ec.clear();
            }
            if (created.empty()) { alert(L"Impossible de trouver un nom disponible pour le sprite."); return; }
            std::wstring error;
            if (!writePng(created / L"0.png", *blank, error, false)) {
                std::error_code ignored; fs::remove(created, ignored);
                alert(error); refreshFiles(); return;
            }
            blank.reset();
            expandedFolders_.insert(*destination);
            loadAnimation(created);
            selectedFiles_ = {created}; fileSelectionAnchor_ = created;
            notice_ = L"Sprite créé : " + created.filename().native();
            refreshFiles();
            return;
        }
        SpriteFrame frame;
        frame.editor.reset(std::move(*blank));
        addDocument(std::move(frame));
        tab().animation = true;
        tab().frame().path = L"0.png";
        layout(); updateTitle(); invalidate(true);
    }
}

void App::loadDocument(const fs::path& path) {
    const auto reader = imageReaderForPath(path);
    if (!reader) { alert(L"Choisissez un fichier PNG, JPEG ou WebP."); return; }
    const bool png = reader == readPng;
    const auto stem = path.stem().native();
    if (png && isAnimationFolder(path.parent_path()) && !stem.empty() && std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
        loadAnimation(path.parent_path());
        const auto frame = std::find_if(tab().frames.begin(), tab().frames.end(), [&](const SpriteFrame& item) { return samePath(item.path, path); });
        if (tab().animation && samePath(tab().path, path.parent_path()) && frame != tab().frames.end()) selectFrame(static_cast<std::size_t>(frame - tab().frames.begin()));
        return;
    }
    if (const auto existing = findDocument(path)) {
        activateTab(*existing);
        if (tab().animation) {
            const auto frame = std::find_if(tab().frames.begin(), tab().frames.end(), [&](const SpriteFrame& item) { return samePath(item.path, path); });
            if (frame != tab().frames.end()) selectFrame(static_cast<std::size_t>(frame - tab().frames.begin()));
        }
        return;
    }
    Sprite loaded;
    std::wstring error;
    if (!reader(path, loaded, error)) {
        alert(error);
        return;
    }
    SpriteFrame frame;
    frame.editor.reset(std::move(loaded)); frame.path = path;
    if (png && !readFrameLayers(frame, error)) { alert(error); return; }
    addDocument(std::move(frame));
}

void App::loadAnimation(const fs::path& path) {
    if (!isAnimationFolder(path)) {
        alert(L"Choisissez un dossier dont le nom commence par spr_.");
        return;
    }
    if (const auto existing = findDocument(path)) {
        activateTab(*existing);
        return;
    }
    std::wstring error;
    auto frames = readAnimation(path, error);
    if (frames.empty()) {
        alert(error);
        return;
    }

    const bool blank = tabs_.size() == 1 && tab().path.empty() && tab().untitled == 0 &&
                       !tab().dirty() && !tab().frame().editor.canUndo() && !tab().frame().editor.canRedo();
    mergeStandaloneFrames(frames);
    if (!blank) tabs_.emplace_back();
    activeTab_ = tabs_.size() - 1;
    tab().animation = true;
    tab().path = path.filename().empty() ? path.parent_path() : path;
    tab().frames = std::move(frames);
    activateTab(activeTab_);
    setFitZoom();
}

void App::mergeStandaloneFrames(std::vector<SpriteFrame>& frames) {
    for (std::size_t i = tabs_.size(); i > 0; --i) {
        auto& existing = tabs_[i - 1];
        if (existing.animation || existing.path.empty()) continue;
        const auto frame = std::find_if(frames.begin(), frames.end(), [&](const SpriteFrame& item) { return samePath(item.path, existing.path); });
        if (frame == frames.end()) continue;
        *frame = std::move(existing.frame());
        tabs_.erase(tabs_.begin() + i - 1);
        if (i - 1 < activeTab_) --activeTab_;
    }
}

void App::refreshAnimation() {
    if (!tab().animation || !confirmClose()) return;
    const auto framePath = tab().frame().path;
    const auto previous = tab().currentFrame;
    std::wstring error;
    auto frames = readAnimation(tab().path, error);
    if (frames.empty()) {
        alert(error);
        return;
    }
    mergeStandaloneFrames(frames);
    const auto match = std::find_if(frames.begin(), frames.end(), [&](const SpriteFrame& frame) { return samePath(frame.path, framePath); });
    const auto index = match == frames.end() ? std::min(previous, frames.size() - 1) : static_cast<std::size_t>(match - frames.begin());
    tab().frames = std::move(frames);
    tab().deletedFramePaths.clear();
    tab().frameHistory = {};
    tab().framesChanged = false;
    frameKeyboardFocus_ = false;
    hoveredFrame_.reset();
    selectFrame(index);
    layoutTabs();
    updateTitle();
    notice_ = L"Images de l’animation rechargées.";
}

void App::selectFrame(std::size_t index) {
    geometryDraft_.reset();
    stopFocusAnimation();
    frameKeyboardFocus_ = false;
    if (pendingPaste_) finishPaste(true);
    floatingPaste_.reset();
    const bool hadSelectionTools = showsSelectionTools();
    tab().currentFrame = index;
    updateRescaleFields();
    if (tool_ == rotateFree && !tab().frame().selection) tool_ = toolBeforeRotation_;
    pointerPixel_.reset();
    notice_.clear();
    layoutTimeline();
    if (hadSelectionTools != showsSelectionTools() || showsSelectionTools()) layoutTools();
    invalidate(true);
}

void App::deleteSelectedFrame() {
    if (tab().frames.size() <= 1) {
        notice_ = L"Un sprite doit conserver au moins une image.";
        invalidate();
        return;
    }
    if (!tab().frameHistory.remove(tab().frames, tab().deletedFramePaths, !tab().path.empty(), tab().currentFrame, tab().framesChanged)) return;
    frameKeyboardFocus_ = false;
    selectFrame(tab().currentFrame);
    updateTitle();
    notice_ = L"Image supprimée. Enregistrez pour appliquer la suppression.";
    layoutTimeline();
    refreshFiles();
    invalidate(true);
}

static bool recycleSpritePath(HWND owner, const fs::path& path, std::wstring& error) {
    std::error_code status;
    if (!fs::exists(path, status)) {
        if (!status) return true;
        error = L"Impossible de vérifier le fichier : " + path.native();
        return false;
    }
    auto name = path.native();
    name.push_back(L'\0');
    name.push_back(L'\0');
    SHFILEOPSTRUCTW operation{};
    operation.hwnd = owner;
    operation.wFunc = FO_DELETE;
    operation.pFrom = name.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    if (SHFileOperationW(&operation) != 0 || operation.fAnyOperationsAborted) {
        error = L"Impossible de placer dans la corbeille : " + path.native();
        return false;
    }
    return true;
}

void App::setPlaying(bool playing) {
    if (playing_ == playing) return;
    if (playing) {
        if (!tab().loop && tab().currentFrame + 1 >= tab().frames.size()) selectFrame(0);
        playing_ = SetTimer(hwnd_, playbackTimer, static_cast<UINT>(std::max(1, 1000 / tab().fps)), nullptr) != 0;
    }
    else {
        KillTimer(hwnd_, playbackTimer);
        playing_ = false;
    }
    for (auto& button : buttons_) {
        if (button.action == togglePlayback) button.icon = playing_ ? Icon::pause : Icon::play;
    }
    invalidate();
}

bool App::confirmClose() {
    if (!tab().dirty()) return true;
    SavePrompt prompt{L"Enregistrer les modifications de « " + tab().name() + L" » ?", {}};
    const auto choice = DialogBoxParamW(instance_, MAKEINTRESOURCEW(ID_SAVE_PROMPT), hwnd_, savePromptDialog,
                                        reinterpret_cast<LPARAM>(&prompt));
    return choice == IDNO || (choice == IDYES && saveDocument(false));
}

void App::saveAllDocuments() {
    const auto original = activeTab_;
    std::size_t saved = 0;
    bool complete = true;
    for (std::size_t i = 0; i < tabs_.size(); ++i) {
        activateTab(i);
        if (!saveDocument(false)) { complete = false; break; }
        ++saved;
    }
    activateTab(original);
    notice_ = complete ? L"Tous les sprites ouverts ont été enregistrés." :
                         L"Enregistrement interrompu après " + std::to_wstring(saved) + L" sprite(s).";
    invalidate();
}

bool App::saveDocument(bool saveCopy) {
    if (tab().animation) return saveAnimation(saveCopy);
    auto path = tab().path;
    if (saveCopy || _wcsicmp(path.extension().c_str(), L".png") != 0) {
        auto paths = fileDialog(FileMode::save);
        if (paths.empty()) return false;
        path = std::move(paths.front());
    }
    if (const auto other = findDocument(path); other && *other != activeTab_) {
        alert(L"Ce fichier est déjà ouvert dans un autre onglet.");
        return false;
    }
    if (_wcsicmp(path.extension().c_str(), L".png") != 0) {
        alert(L"Choisissez un nom de fichier se terminant par .png.");
        return false;
    }
    std::wstring error;
    if (!writeFrameLayers(tab().frame(), path, error) || !writePng(path, tab().frame().composite(), error)) {
        alert(error);
        return false;
    }
    tab().path = path;
    tab().frame().path = path;
    tab().frame().markSaved();
    tab().framesChanged = false;
    notice_ = L"Sprite enregistré dans " + path.filename().native() + L".";
    updateTitle();
    refreshFiles();
    return true;
}

bool App::saveAnimation(bool saveCopy) {
    auto folder = tab().path;
    const bool firstSave = folder.empty();
    if (firstSave && !saveCopy) {
        folder = folder_ / tab().name();
        std::error_code ec;
        if (fs::exists(folder, ec) || ec) saveCopy = true;
    }
    if (saveCopy) {
        const auto paths = fileDialog(FileMode::spriteFolder);
        if (paths.empty()) return false;
        folder = paths.front();
    }
    std::error_code folderError;
    const bool missingFolder = !firstSave && !saveCopy && !fs::exists(folder, folderError) && !folderError;
    const bool newFolder = firstSave || saveCopy || missingFolder;
    if (newFolder) {
        if (!isAnimationFolder(folder)) { alert(L"Le nom du dossier doit commencer par spr_."); return false; }
        if (const auto other = findDocument(folder); other && *other != activeTab_) { alert(L"Ce sprite est déjà ouvert."); return false; }
        std::error_code ec;
        if (!(missingFolder ? fs::create_directories(folder, ec) : fs::create_directory(folder, ec))) {
            alert(L"Impossible de créer le dossier : choisissez un nom de sprite qui n’existe pas encore."); return false;
        }
    }
    unsigned saved = 0;
    for (std::size_t i = 0; i < tab().frames.size(); ++i) {
        auto& frame = tab().frames[i];
        if (!newFolder && !frame.dirty()) continue;
        auto name = frame.path.filename();
        if (name.empty()) name = std::to_wstring(i) + L".png";
        const auto target = newFolder ? folder / name : frame.path;
        std::wstring error;
        if (newFolder || frame.newFrame) {
            if (!writePng(target, frame.composite(), error, false)) {
                alert(target.filename().native() + L"\n" + error); updateTitle(); invalidate(); return false;
            }
            if (!newFolder) frame.newFrame = false;
            if (!writeFrameLayers(frame, target, error)) {
                alert(target.filename().native() + L"\n" + error); updateTitle(); invalidate(); return false;
            }
        } else if (!writeFrameLayers(frame, target, error) || !writePng(target, frame.composite(), error)) {
            alert(target.filename().native() + L"\n" + error + L"\nImages enregistrées avant l’erreur · " + std::to_wstring(saved));
            updateTitle(); invalidate(); return false;
        }
        if (!newFolder) frame.markSaved();
        ++saved;
    }
    if (!newFolder) {
        for (const auto& deleted : tab().deletedFramePaths) {
            std::wstring error;
            const auto layers = deleted.parent_path() / L".spriteeditor" / deleted.filename();
            if (!recycleSpritePath(hwnd_, deleted, error) || !recycleSpritePath(hwnd_, layers, error)) {
                alert(error); updateTitle(); invalidate(); return false;
            }
        }
    }
    if (newFolder) {
        tab().path = folder;
        for (auto* stack : {&tab().frameHistory.undoStack, &tab().frameHistory.redoStack}) {
            for (auto& record : *stack) if (!record.frame.path.empty()) record.frame.path = folder / record.frame.path.filename();
        }
        tab().unsavedName.clear(); tab().nameChanged = false;
        for (std::size_t i = 0; i < tab().frames.size(); ++i) {
            auto& frame = tab().frames[i];
            auto name = frame.path.filename();
            if (name.empty()) name = std::to_wstring(i) + L".png";
            frame.path = folder / name;
            frame.markSaved(); frame.newFrame = false;
        }
    }
    const bool deleted = tab().framesChanged;
    tab().deletedFramePaths.clear();
    tab().framesChanged = false;
    notice_ = saved || deleted ? L"Sprite enregistré dans " + folder.filename().native() + L"." : L"Sprite déjà enregistré.";
    updateTitle(); refreshFiles(); invalidate(); return true;
}

void App::showFavoriteFolders() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const auto current = std::find_if(favoriteFolders_.begin(), favoriteFolders_.end(), [&](const fs::path& path) { return samePath(path, folder_); });
    const bool isFavorite = current != favoriteFolders_.end();
    const auto addLabel = translate(isFavorite ? L"Retirer le dossier actuel des favoris" : L"Ajouter le dossier actuel aux favoris");
    AppendMenuW(menu, MF_STRING | (folder_.empty() ? MF_GRAYED : 0), 1, addLabel.c_str());
    if (!favoriteFolders_.empty()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        HMENU removeMenu = CreatePopupMenu();
        for (std::size_t i = 0; i < favoriteFolders_.size() && i < 1000; ++i) {
            std::wstring label;
            for (const wchar_t ch : favoriteFolders_[i].native()) { label.push_back(ch); if (ch == L'&') label.push_back(ch); }
            AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(100 + i), label.c_str());
            if (removeMenu) AppendMenuW(removeMenu, MF_STRING, static_cast<UINT_PTR>(1100 + i), label.c_str());
        }
        if (removeMenu) {
            const auto removeLabel = translate(L"Retirer un favori");
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(removeMenu), removeLabel.c_str());
        }
    }
    RECT anchor{};
    for (const auto& button : buttons_) if (button.action == favoriteFolders) { anchor = button.rect; break; }
    POINT point{anchor.left, anchor.bottom};
    ClientToScreen(hwnd_, &point);
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (command == 1 || (command >= 1100 && static_cast<std::size_t>(command - 1100) < favoriteFolders_.size())) {
        auto updated = favoriteFolders_;
        if (command >= 1100) updated.erase(updated.begin() + (command - 1100));
        else if (isFavorite) updated.erase(updated.begin() + (current - favoriteFolders_.begin()));
        else if (updated.size() < 1000) updated.push_back(folder_);
        if (!saveFavoriteFolders(updated)) { alert(L"Impossible d’enregistrer les dossiers favoris."); return; }
        favoriteFolders_ = std::move(updated);
    } else if (command >= 100 && command < 1100 && static_cast<std::size_t>(command - 100) < favoriteFolders_.size()) {
        const auto path = favoriteFolders_[command - 100];
        std::error_code error;
        if (!fs::is_directory(path, error)) { alert(L"Dossier inaccessible"); return; }
        setFolder(path);
    }
}

void App::setFolder(fs::path path) {
    if (!samePath(folder_, path)) { expandedFolders_.clear(); selectedFiles_.clear(); fileSelectionAnchor_.reset(); }
    folder_ = std::move(path);
    saveWorkingFolder(folder_);
    notice_.clear();
    layout();
    refreshFiles();
    if (isAnimationFolder(folder_)) {
        std::wstring error;
        if (!animationPaths(folder_, error).empty()) loadAnimation(folder_);
    }
}

void App::refreshFiles() {
    setFileHover({});
    fs::path priorSelection;
    const auto selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
    const auto previousTop = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
    if (selected >= 0 && static_cast<std::size_t>(selected) < files_.size()) priorSelection = files_[selected].path;
    if (!selectedFiles_.empty() && !selectedFiles_.contains(priorSelection)) priorSelection = *selectedFiles_.begin();
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    files_.clear(); pngCount_ = 0; folderError_.clear();
    const auto parent = folder_.parent_path();
    if (!parent.empty() && parent != folder_) files_.push_back({parent, L"Dossier parent", Icon::up, 0, true, false, true, false});
    std::function<void(const fs::path&, int)> appendChildren = [&](const fs::path& folder, int depth) {
        std::error_code error;
        std::vector<FolderEntry> children;
        for (fs::directory_iterator item(folder, error), end; !error && item != end; item.increment(error)) {
            const auto path = item->path();
            std::error_code status;
            if (item->is_directory(status)) {
                if (path.filename() == L".spriteeditor") continue;
                const auto attr = GetFileAttributesW(path.c_str());
                const bool expandable = attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
                const bool expanded = expandable && expandedFolders_.contains(path);
                children.push_back({path, path.filename().native(), isAnimationFolder(path) ? Icon::film : Icon::folder,
                                    depth, true, expanded, false, expandable});
            } else if (_wcsicmp(path.extension().c_str(), L".png") == 0 && item->is_regular_file(status)) {
                const bool pending = std::any_of(tabs_.begin(), tabs_.end(), [&](const DocumentTab& doc) {
                    return std::any_of(doc.deletedFramePaths.begin(), doc.deletedFramePaths.end(), [&](const fs::path& deleted) { return samePath(deleted, path); });
                });
                if (pending) continue;
                children.push_back({path, path.filename().native(), Icon::file, depth, false, false, false, false});
                ++pngCount_;
            }
        }
        if (error && depth == 0) folderError_ = L"Dossier inaccessible";
        std::sort(children.begin(), children.end(), [](const FolderEntry& a, const FolderEntry& b) {
            if (a.directory != b.directory) return a.directory;
            return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        for (const auto& entry : children) {
            files_.push_back(entry);
            if (entry.expanded && depth < 64) appendChildren(entry.path, depth + 1);
        }
    };
    appendChildren(folder_, 0);
    for (auto it = selectedFiles_.begin(); it != selectedFiles_.end();) {
        if (std::none_of(files_.begin(), files_.end(), [&](const FolderEntry& entry) { return entry.path == *it; })) it = selectedFiles_.erase(it);
        else ++it;
    }
    int current = -1;
    for (const auto& file : files_) {
        const auto index = SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(file.name.c_str()));
        if (file.path == priorSelection || (current == -1 && file.path == tab().path)) current = static_cast<int>(index);
    }
    if (current >= 0) SendMessageW(list_, LB_SETCURSEL, current, 0);
    if (previousTop >= 0 && !files_.empty()) SendMessageW(list_, LB_SETTOPINDEX, std::min<LRESULT>(previousTop, static_cast<LRESULT>(files_.size() - 1)), 0);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(list_, nullptr, nullptr, RDW_INVALIDATE | RDW_NOERASE | RDW_FRAME);
    invalidate();
}

void App::toggleFolder(std::size_t index) {
    if (index >= files_.size() || !files_[index].expandable) return;
    const auto path = files_[index].path;
    SendMessageW(list_, LB_SETCURSEL, index, 0);
    if (expandedFolders_.contains(path)) expandedFolders_.erase(path);
    else expandedFolders_.insert(path);
    refreshFiles();
}

void App::activateFile() {
    setFileHover({});
    if (gesture_ != Gesture::idle || pressed_ != none || pressedTab_ || pressedFrame_ || dragLayer_) finishGesture();
    setPlaying(false);
    const auto index = SendMessageW(list_, LB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= files_.size()) return;
    if (pendingPaste_) finishPaste(true);
    const auto file = files_[index];
    if (file.parent) setFolder(file.path);
    else if (file.icon == Icon::file) loadDocument(file.path);
    else if (file.icon == Icon::film) loadAnimation(file.path);
    else if (file.expandable) toggleFolder(static_cast<std::size_t>(index));
}

void App::renameTab(std::size_t index) {
    if (index >= tabs_.size()) return;
    if (tabRename_ && !finishTabRename(true, false)) return;
    activateTab(index);
    const auto button = std::find_if(tabButtons_.begin(), tabButtons_.end(), [index](const TabButton& item) { return item.index == index; });
    if (button == tabButtons_.end()) return;
    const auto& bounds = button->bounds;
    tabRenameIndex_ = index;
    tabRename_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", tab().name().c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 bounds.left + dp(28), bounds.top + dp(3), std::max<int>(dp(40), width(bounds) - dp(56)), height(bounds) - dp(6),
                                 hwnd_, nullptr, instance_, nullptr);
    if (!tabRename_) { tabRenameIndex_.reset(); alert(L"Le nom ne peut pas être modifié ici."); return; }
    SendMessageW(tabRename_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    SendMessageW(tabRename_, EM_SETLIMITTEXT, 240, 0);
    styleEdit(tabRename_);
    SetWindowSubclass(tabRename_, tabRenameProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetFocus(tabRename_);
    const bool png = !tab().animation && !tab().path.empty() && _wcsicmp(tab().path.extension().c_str(), L".png") == 0;
    SendMessageW(tabRename_, EM_SETSEL, 0, png ? static_cast<LPARAM>(tab().path.stem().native().size()) : -1);
}

LRESULT CALLBACK App::tabRenameProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    auto* app = reinterpret_cast<App*>(data);
    const UINT finishMessage = hwnd == app->layerRename_ ? appLayerRenameMessage : appTabRenameMessage;
    if (message == WM_GETDLGCODE) return DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTALLKEYS;
    if (message == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        PostMessageW(app->hwnd_, finishMessage, wParam == VK_RETURN ? 1 : 0, reinterpret_cast<LPARAM>(hwnd)); return 0;
    }
    if (message == WM_CHAR && (wParam == VK_RETURN || wParam == VK_ESCAPE)) return 0;
    if (message == WM_KILLFOCUS && reinterpret_cast<HWND>(wParam) &&
        (reinterpret_cast<HWND>(wParam) == app->hwnd_ || IsChild(app->hwnd_, reinterpret_cast<HWND>(wParam))))
        PostMessageW(app->hwnd_, finishMessage, 2, reinterpret_cast<LPARAM>(hwnd));
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, tabRenameProc, id);
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

void App::layoutTabRename() {
    if (!tabRename_ || !tabRenameIndex_) return;
    const auto button = std::find_if(tabButtons_.begin(), tabButtons_.end(), [&](const TabButton& item) { return item.index == *tabRenameIndex_; });
    if (button == tabButtons_.end()) return;
    const auto bounds = button->bounds;
    SetWindowPos(tabRename_, nullptr, bounds.left + dp(28), bounds.top + dp(3), std::max<int>(dp(40), width(bounds) - dp(56)), height(bounds) - dp(6), SWP_NOZORDER | SWP_NOACTIVATE);
}

bool App::finishTabRename(bool accept, bool restoreFocus) {
    if (!tabRename_ || !tabRenameIndex_ || *tabRenameIndex_ >= tabs_.size()) return true;
    const auto field = tabRename_;
    auto& doc = tabs_[*tabRenameIndex_];
    wchar_t text[256]{}; GetWindowTextW(field, text, static_cast<int>(std::size(text)));
    std::wstring name = text;
    const bool png = !doc.animation && !doc.path.empty() && _wcsicmp(doc.path.extension().c_str(), L".png") == 0;
    if (accept && png && !name.empty() && _wcsicmp(fs::path(name).extension().c_str(), L".png") != 0) name += L".png";
    std::wstring error;
    if (accept && (!validEntryName(name) || (doc.animation && (name.size() < 4 || _wcsnicmp(name.c_str(), L"spr_", 4) != 0))))
        error = doc.animation ? L"Le nom doit commencer par spr_ et respecter les noms Windows." : L"Saisissez un nom Windows valide.";
    fs::path renamed;
    if (accept && error.empty() && name != doc.name()) {
        if (doc.path.empty()) { doc.unsavedName = name; doc.nameChanged = true; }
        else {
            const auto source = doc.path;
            if (renameSpriteEntry(source, name, renamed, error)) updateMovedPaths(source, renamed);
        }
    }
    if (!error.empty()) { alert(error); SetFocus(field); SendMessageW(field, EM_SETSEL, 0, -1); return false; }
    tabRename_ = nullptr; tabRenameIndex_.reset(); DestroyWindow(field);
    if (!renamed.empty()) { notice_ = L"Renommé : " + renamed.filename().native(); refreshFiles(); }
    updateTitle(); layoutTabs(); invalidate();
    if (restoreFocus) SetFocus(hwnd_);
    return true;
}

void App::updateMovedPaths(const fs::path& source, const fs::path& target) {
    for (auto& doc : tabs_) {
        doc.path = rebaseEntryPath(doc.path, source, target);
        for (auto& frame : doc.frames) frame.path = rebaseEntryPath(frame.path, source, target);
        for (auto& pending : doc.deletedFramePaths) pending = rebaseEntryPath(pending, source, target);
        for (auto* stack : {&doc.frameHistory.undoStack, &doc.frameHistory.redoStack})
            for (auto& record : *stack) record.frame.path = rebaseEntryPath(record.frame.path, source, target);
    }
    std::set<fs::path> expanded;
    for (const auto& item : expandedFolders_) expanded.insert(rebaseEntryPath(item, source, target));
    expandedFolders_ = std::move(expanded);
    std::set<fs::path> selected;
    for (const auto& item : selectedFiles_) selected.insert(rebaseEntryPath(item, source, target));
    selectedFiles_ = std::move(selected);
    if (fileSelectionAnchor_) *fileSelectionAnchor_ = rebaseEntryPath(*fileSelectionAnchor_, source, target);
    for (auto& item : files_) {
        const auto rebased = rebaseEntryPath(item.path, source, target);
        if (rebased != item.path) { item.path = rebased; item.name = rebased.filename().native(); }
    }
    const auto newFolder = rebaseEntryPath(folder_, source, target);
    if (newFolder != folder_) { folder_ = newFolder; saveWorkingFolder(folder_); }
}

std::vector<fs::path> App::selectedFolderPaths() const {
    std::vector<fs::path> result;
    for (const auto& entry : files_) {
        if (entry.parent || !selectedFiles_.contains(entry.path)) continue;
        if (std::any_of(selectedFiles_.begin(), selectedFiles_.end(), [&](const fs::path& parent) {
            return parent != entry.path && pathInside(entry.path, parent);
        })) continue;
        result.push_back(entry.path);
    }
    return result;
}

void App::mergeFolderSelection() {
    const auto sources = selectedFolderPaths();
    if (sources.size() < 2) { alert(L"Sélectionnez au moins deux éléments à fusionner."); return; }
    if (pendingPaste_) finishPaste(true);
    std::vector<SpriteFrame> frames;
    std::wstring error;
    std::function<bool(const fs::path&)> collect = [&](const fs::path& path) {
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            error = L"Élément inaccessible ou lien non pris en charge : " + path.native(); return false;
        }
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (isAnimationFolder(path)) {
                if (const auto open = findDocument(path); open && tabs_[*open].animation && samePath(tabs_[*open].path, path)) {
                    frames.insert(frames.end(), tabs_[*open].frames.begin(), tabs_[*open].frames.end());
                } else {
                    auto loaded = readAnimation(path, error);
                    if (loaded.empty()) return false;
                    frames.insert(frames.end(), std::make_move_iterator(loaded.begin()), std::make_move_iterator(loaded.end()));
                }
                return true;
            }
            std::error_code ec;
            std::vector<fs::path> children;
            for (fs::directory_iterator item(path, ec), end; !ec && item != end; item.increment(ec)) {
                if (item->path().filename() == L".spriteeditor") continue;
                if (item->is_directory(ec) || _wcsicmp(item->path().extension().c_str(), L".png") == 0) children.push_back(item->path());
                if (ec) break;
            }
            if (ec) { error = L"Impossible de lire le dossier : " + path.native(); return false; }
            std::sort(children.begin(), children.end());
            for (const auto& child : children) if (!collect(child)) return false;
            return true;
        }
        if (_wcsicmp(path.extension().c_str(), L".png") != 0) return true;
        if (const auto open = findDocument(path)) {
            const auto& doc = tabs_[*open];
            const auto found = std::find_if(doc.frames.begin(), doc.frames.end(), [&](const SpriteFrame& frame) { return samePath(frame.path, path); });
            if (found != doc.frames.end()) { frames.push_back(*found); return true; }
            if (!doc.animation) { frames.push_back(doc.frame()); return true; }
        }
        Sprite image;
        if (!readPng(path, image, error)) return false;
        SpriteFrame frame; frame.path = path; frame.editor.reset(std::move(image));
        if (!readFrameLayers(frame, error)) return false;
        frames.push_back(std::move(frame)); return true;
    };
    for (const auto& source : sources) if (!collect(source)) { alert(error); return; }
    if (frames.empty()) { alert(L"Les éléments sélectionnés ne contiennent aucune image PNG."); return; }
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i].path = std::to_wstring(i) + L".png";
        frames[i].newFrame = true;
        frames[i].selection.reset(); frames[i].selectionRevisions.clear();
    }
    tabs_.emplace_back();
    activeTab_ = tabs_.size() - 1;
    tab().animation = true; tab().frames = std::move(frames);
    tab().framesChanged = true; tab().untitled = nextUntitled_++;
    activateTab(activeTab_); setFitZoom();
    notice_ = L"Fusion créée : " + std::to_wstring(tab().frames.size()) + L" images. Enregistrez le nouveau sprite.";
    invalidate(true);
}

bool App::moveFolderEntry(const fs::path& source, const fs::path& destination) {
    if (isAnimationFolder(source.parent_path())) {
        const auto stem = source.stem().native();
        if (!stem.empty() && std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
            alert(L"Déplacez le dossier du sprite pour conserver ses subimages."); return false;
        }
    }
    fs::path moved; std::wstring error;
    if (!moveSpriteEntry(source, destination, moved, error)) { alert(error); return false; }
    if (moved == source) return true;
    updateMovedPaths(source, moved);
    expandedFolders_.insert(destination);
    notice_ = L"Déplacé : " + moved.filename().native();
    updateTitle(); layoutTabs(); refreshFiles();
    return true;
}

void App::beginFileDragImage(POINT point) {
    if (!dragFile_ || fileDragImage_) return;
    const auto item = std::find_if(files_.begin(), files_.end(), [&](const FolderEntry& entry) { return entry.path == *dragFile_; });
    if (item == files_.end()) return;
    const int w = std::min(dp(220), std::max(dp(90), width(listBounds_) - dp(10)));
    const int h = dp(30);
    const auto count = selectedFolderPaths().size();
    fileDragLabel_ = count > 1 ? item->name + L"  (" + std::to_wstring(count) + L")" : item->name;
    fileDragIcon_ = item->icon;
    WNDCLASSEXW kind{}; kind.cbSize = sizeof(kind); kind.lpfnWndProc = dragImageProc;
    kind.hInstance = instance_; kind.lpszClassName = L"SpriteEditorDragPreview";
    if (!RegisterClassExW(&kind) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    ClientToScreen(list_, &point);
    fileDragImage_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_LAYERED,
                                     kind.lpszClassName, L"", WS_POPUP,
                                     point.x + dp(12), point.y + dp(12), w, h, hwnd_, nullptr, instance_, this);
    if (fileDragImage_) {
        SetLayeredWindowAttributes(fileDragImage_, 0, 255, LWA_ALPHA);
        ShowWindow(fileDragImage_, SW_SHOWNOACTIVATE);
        UpdateWindow(fileDragImage_);
    }
}

LRESULT CALLBACK App::dragImageProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND) return TRUE;
    if (message == WM_PAINT && app) {
        PAINTSTRUCT paint{}; const auto dc = BeginPaint(hwnd, &paint);
        RECT bounds{}; GetClientRect(hwnd, &bounds);
        Painter p{dc}; p.fill(bounds, theme.panel);
        RECT card = bounds; --card.right; --card.bottom;
        p.rounded(card, theme.surface, theme.accent, app->dp(7));
        drawIcon(p, app->fileDragIcon_, app->dp(8), (height(bounds) - app->dp(16)) / 2, app->dp(16), theme.accent);
        p.rawText(box(app->dp(30), 0, width(bounds) - app->dp(36), height(bounds)), app->fileDragLabel_, app->normal_, theme.ink);
        EndPaint(hwnd, &paint); return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void App::moveFileDragImage(POINT point) {
    if (!fileDragImage_) return;
    ClientToScreen(list_, &point);
    SetWindowPos(fileDragImage_, HWND_TOPMOST, point.x + dp(12), point.y + dp(12), 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE);
}

void App::endFileDragImage() {
    if (!fileDragImage_) return;
    DestroyWindow(fileDragImage_);
    fileDragImage_ = nullptr;
    fileDragLabel_.clear(); fileDragIcon_ = Icon::blank;
}

void App::beginLayerRename(std::size_t index) {
    if (pendingPaste_) finishPaste(true);
    auto& frame = tab().frame();
    if (index >= frame.layers.size()) return;
    if (layerRename_ && !finishLayerRename(true, false)) return;
    setPlaying(false);
    layerKeyboardFocus_ = true;
    frame.selectLayer(index);
    const auto& layer = frame.layers[index];
    const auto name = layer.name.empty() ? translate(L"Calque " + std::to_wstring(layer.label)) : layer.name;
    const auto row = frame.layers.size() - 1 - index;
    const auto bounds = box(layersPanel_.left + dp(20), layersPanel_.top + dp(31 + static_cast<int>(row) * 26),
                            std::max(dp(50), width(layersPanel_) - dp(72)), dp(22));
    layerRenameIndex_ = index;
    layerRename_ = CreateWindowExW(0, L"EDIT", name.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                   bounds.left, bounds.top, width(bounds), height(bounds), hwnd_, nullptr, instance_, nullptr);
    if (!layerRename_) { layerRenameIndex_.reset(); alert(L"Le nom ne peut pas être modifié ici."); return; }
    SendMessageW(layerRename_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    SendMessageW(layerRename_, EM_SETLIMITTEXT, 128, 0);
    SendMessageW(layerRename_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    SetWindowSubclass(layerRename_, tabRenameProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetFocus(layerRename_); SendMessageW(layerRename_, EM_SETSEL, 0, -1);
    invalidate();
}

void App::layoutLayerRename() {
    if (!layerRename_ || !layerRenameIndex_ || *layerRenameIndex_ >= tab().frame().layers.size()) return;
    const auto row = tab().frame().layers.size() - 1 - *layerRenameIndex_;
    const auto bounds = box(layersPanel_.left + dp(20), layersPanel_.top + dp(31 + static_cast<int>(row) * 26),
                            std::max(dp(50), width(layersPanel_) - dp(72)), dp(22));
    SetWindowPos(layerRename_, nullptr, bounds.left, bounds.top, width(bounds), height(bounds), SWP_NOZORDER | SWP_NOACTIVATE);
}

bool App::finishLayerRename(bool accept, bool restoreFocus) {
    if (!layerRename_ || !layerRenameIndex_ || *layerRenameIndex_ >= tab().frame().layers.size()) return true;
    auto& frame = tab().frame();
    auto& layer = frame.layers[*layerRenameIndex_];
    const auto field = layerRename_;
    wchar_t text[130]{}; GetWindowTextW(field, text, static_cast<int>(std::size(text)));
    const std::wstring name = text;
    if (accept && (name.empty() || std::all_of(name.begin(), name.end(), [](wchar_t c) { return iswspace(c) != 0; }) ||
                   std::any_of(name.begin(), name.end(), [](wchar_t c) { return iswcntrl(c) != 0; }))) {
        alert(L"Saisissez un nom de calque valide."); SetFocus(field); SendMessageW(field, EM_SETSEL, 0, -1); return false;
    }
    const auto oldName = layer.name.empty() ? translate(L"Calque " + std::to_wstring(layer.label)) : layer.name;
    if (accept && name != oldName) { layer.name = name; frame.layersChanged = true; updateTitle(); }
    layerRename_ = nullptr; layerRenameIndex_.reset(); DestroyWindow(field);
    if (accept && name != oldName) notice_ = L"Calque renommé.";
    invalidate();
    if (restoreFocus) SetFocus(hwnd_);
    return true;
}

void App::showLayerMenu(std::size_t index, POINT point) {
    if (pendingPaste_) finishPaste(true);
    auto& frame = tab().frame();
    if (frame.selectedLayers.empty() || std::find(frame.selectedLayers.begin(), frame.selectedLayers.end(), index) == frame.selectedLayers.end()) {
        frame.selectedLayers = {index}; frame.layerAnchor = index; frame.selectLayer(index);
    }
    layerKeyboardFocus_ = true;
    layout(); invalidate(true);
    constexpr std::array entries{
        MenuEntry{static_cast<Action>(1), Icon::settings, L"Opacité du calque…", L""},
        MenuEntry{static_cast<Action>(2), Icon::editColor, L"Renommer…", L"F2"},
        MenuEntry{static_cast<Action>(3), Icon::blank, L"Fusionner les calques sélectionnés", L""},
        MenuEntry{static_cast<Action>(4), Icon::blank, L"Fusionner tous les calques", L""},
    };
    ClientToScreen(hwnd_, &point);
    const auto command = showContextMenu(point, entries, frame.selectedLayers.size() < 2 ? 3 : 0);
    if (command == 2) { beginLayerRename(index); return; }
    if (command == 3 || command == 4) {
        auto selected = frame.selectedLayers;
        if (command == 4) { selected.clear(); for (std::size_t i = 0; i < frame.layers.size(); ++i) selected.push_back(i); }
        if (frame.mergeLayers(std::move(selected))) { updateTitle(); layout(); invalidate(true); }
        return;
    }
    if (command != 1) return;
    OpacityDialog options{frame.layers[index].opacity, false, {}};
    if (DialogBoxParamW(instance_, MAKEINTRESOURCEW(ID_OPACITY_DIALOG), hwnd_, opacityDialog, reinterpret_cast<LPARAM>(&options)) == IDOK &&
        frame.layers[index].opacity != options.value) {
        frame.layers[index].opacity = options.value;
        frame.layersChanged = true; updateTitle(); invalidate(true);
    }
}

static bool copyPathsToClipboard(HWND owner, const std::vector<fs::path>& paths) {
    std::wstring names;
    for (const auto& path : paths) { names += path.native(); names.push_back(L'\0'); }
    names.push_back(L'\0');
    const auto size = sizeof(DROPFILES) + names.size() * sizeof(wchar_t);
    const auto memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
    if (!memory) return false;
    auto* data = static_cast<unsigned char*>(GlobalLock(memory));
    if (!data) { GlobalFree(memory); return false; }
    auto* drop = reinterpret_cast<DROPFILES*>(data);
    drop->pFiles = sizeof(DROPFILES); drop->fWide = TRUE;
    std::memcpy(data + sizeof(DROPFILES), names.data(), names.size() * sizeof(wchar_t));
    GlobalUnlock(memory);
    bool result = false;
    if (OpenClipboard(owner)) {
        result = EmptyClipboard() && SetClipboardData(CF_HDROP, memory);
        CloseClipboard();
    }
    if (!result) GlobalFree(memory);
    return result;
}

static std::vector<fs::path> clipboardPaths(HWND owner) {
    std::vector<fs::path> paths;
    if (!OpenClipboard(owner)) return paths;
    const auto drop = reinterpret_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (drop) {
        const auto count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const auto length = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring name(static_cast<std::size_t>(length) + 1, L'\0');
            if (DragQueryFileW(drop, i, name.data(), length + 1) == length) {
                name.resize(length); paths.emplace_back(std::move(name));
            }
        }
    }
    CloseClipboard();
    return paths;
}

static bool revealInExplorer(const fs::path& path) {
    PIDLIST_ABSOLUTE full = nullptr;
    if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &full, 0, nullptr))) return false;
    PIDLIST_ABSOLUTE parent = ILCloneFull(full);
    PCUITEMID_CHILD child = ILFindLastID(full);
    const bool success = parent && ILRemoveLastID(parent) && SUCCEEDED(SHOpenFolderAndSelectItems(parent, 1, &child, 0));
    CoTaskMemFree(parent);
    CoTaskMemFree(full);
    return success;
}

LRESULT CALLBACK App::inlineRenameProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    auto* app = reinterpret_cast<App*>(data);
    if (message == WM_GETDLGCODE) return DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTALLKEYS;
    if (message == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        PostMessageW(app->hwnd_, appInlineRenameMessage, wParam == VK_RETURN ? 1 : 0, reinterpret_cast<LPARAM>(hwnd)); return 0;
    }
    if (message == WM_CHAR && (wParam == VK_RETURN || wParam == VK_ESCAPE)) return 0;
    if (message == WM_KILLFOCUS && reinterpret_cast<HWND>(wParam) &&
        (reinterpret_cast<HWND>(wParam) == app->hwnd_ || IsChild(app->hwnd_, reinterpret_cast<HWND>(wParam))))
        PostMessageW(app->hwnd_, appInlineRenameMessage, 2, reinterpret_cast<LPARAM>(hwnd));
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, inlineRenameProc, id);
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

void App::beginInlineRename(const fs::path& path, bool created) {
    if (inlineRename_ && !finishInlineRename(true, false)) return;
    const auto found = std::find_if(files_.begin(), files_.end(), [&](const FolderEntry& entry) { return samePath(entry.path, path); });
    if (found == files_.end()) { alert(L"Cet élément ne peut pas être affiché dans le dossier de travail."); return; }
    if (!found->directory && isAnimationFolder(path.parent_path())) {
        const auto stem = path.stem().native();
        if (!stem.empty() && std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
            alert(L"Renommez le dossier du sprite pour conserver les subimages numérotées."); return;
        }
    }
    const auto index = static_cast<std::size_t>(found - files_.begin());
    selectedFiles_ = {path}; fileSelectionAnchor_ = path;
    SendMessageW(list_, LB_SETCURSEL, index, 0);
    RECT row{}, client{}; GetClientRect(list_, &client);
    if (SendMessageW(list_, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) == LB_ERR) return;
    if (row.top < 0 || row.bottom > client.bottom) {
        SendMessageW(list_, LB_SETTOPINDEX, index, 0);
        SendMessageW(list_, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row));
    }
    const int left = row.left + dp(15 * found->depth + 42);
    inlinePath_ = path;
    inlineCreated_ = created;
    inlineSprite_ = found->icon == Icon::film;
    inlinePng_ = !found->directory && _wcsicmp(path.extension().c_str(), L".png") == 0;
    inlineRename_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", path.filename().c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    left, row.top, std::max<int>(dp(50), row.right - left - dp(3)), height(row), list_, nullptr, instance_, nullptr);
    if (!inlineRename_) { inlinePath_.clear(); alert(L"Le nom ne peut pas être modifié ici."); return; }
    SendMessageW(inlineRename_, WM_SETFONT, reinterpret_cast<WPARAM>(normal_), FALSE);
    SendMessageW(inlineRename_, EM_SETLIMITTEXT, 240, 0);
    styleEdit(inlineRename_);
    SetWindowSubclass(inlineRename_, inlineRenameProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetFocus(inlineRename_);
    const auto selectionEnd = inlinePng_ ? static_cast<LPARAM>(path.stem().native().size()) : static_cast<LPARAM>(-1);
    SendMessageW(inlineRename_, EM_SETSEL, 0, selectionEnd);
}

void App::layoutInlineRename() {
    if (!inlineRename_) return;
    const auto found = std::find_if(files_.begin(), files_.end(), [&](const FolderEntry& entry) { return entry.path == inlinePath_; });
    if (found == files_.end()) return;
    RECT row{};
    const auto index = static_cast<std::size_t>(found - files_.begin());
    if (SendMessageW(list_, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) == LB_ERR) return;
    const int left = row.left + dp(15 * found->depth + 42);
    SetWindowPos(inlineRename_, nullptr, left, row.top, std::max<int>(dp(50), row.right - left - dp(3)), height(row), SWP_NOZORDER | SWP_NOACTIVATE);
}

bool App::finishInlineRename(bool accept, bool retry) {
    if (!inlineRename_) return true;
    const auto field = inlineRename_;
    wchar_t text[256]{}; GetWindowTextW(field, text, static_cast<int>(std::size(text)));
    std::wstring name = text;
    if (accept && inlinePng_ && !name.empty() && _wcsicmp(fs::path(name).extension().c_str(), L".png") != 0) name += L".png";
    fs::path renamed;
    std::wstring error;
    bool ok = true;
    if (accept && (!validEntryName(name) || (inlineSprite_ && (name.size() < 4 || _wcsnicmp(name.c_str(), L"spr_", 4) != 0)))) {
        ok = false;
        error = inlineSprite_ ? L"Le nom doit commencer par spr_ et respecter les noms Windows." : L"Saisissez un nom Windows valide.";
    } else if (accept && name != inlinePath_.filename().native()) {
        ok = renameSpriteEntry(inlinePath_, name, renamed, error);
        if (ok) updateMovedPaths(inlinePath_, renamed);
    }
    if (!ok) {
        alert(error);
        SetFocus(field); SendMessageW(field, EM_SETSEL, 0, -1); return false;
    }
    const bool created = inlineCreated_;
    inlineRename_ = nullptr; inlinePath_.clear();
    inlineCreated_ = inlineSprite_ = inlinePng_ = false;
    DestroyWindow(field);
    if (accept && !renamed.empty()) notice_ = (created ? L"Dossier créé : " : L"Renommé : ") + renamed.filename().native();
    else if (created) notice_ = L"Dossier créé.";
    if (!renamed.empty()) { updateTitle(); layoutTabs(); }
    refreshFiles();
    if (retry) SetFocus(list_);
    return true;
}

void App::showFolderMenu(POINT point) {
    setFileHover({});
    SetFocus(list_);
    const auto hit = SendMessageW(list_, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
    const auto index = static_cast<std::size_t>(LOWORD(hit));
    RECT row{};
    std::optional<FolderEntry> entry;
    if (!HIWORD(hit) && index < files_.size() &&
        SendMessageW(list_, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) != LB_ERR && inside(row, point) && !files_[index].parent) {
        entry = files_[index];
        if (!selectedFiles_.contains(entry->path)) { selectedFiles_ = {entry->path}; fileSelectionAnchor_ = entry->path; }
        SendMessageW(list_, LB_SETCURSEL, index, 0);
    } else { selectedFiles_.clear(); fileSelectionAnchor_.reset(); SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(-1), 0); }
    InvalidateRect(list_, nullptr, FALSE);
    std::vector<MenuEntry> entries;
    if (entry) {
        entries.push_back({static_cast<Action>(1), Icon::open, L"Ouvrir", L""});
        entries.push_back({static_cast<Action>(2), Icon::saveCopy, L"Copier", L"Ctrl+C"});
        entries.push_back({static_cast<Action>(8), Icon::saveCopy, L"Dupliquer", L""});
        if (selectedFolderPaths().size() > 1) entries.push_back({static_cast<Action>(9), Icon::film, L"Fusionner en sprite", L""});
    }
    entries.push_back({static_cast<Action>(3), Icon::file, L"Coller", L"Ctrl+V"});
    entries.push_back({static_cast<Action>(7), Icon::folder, L"Nouveau dossier…", L""});
    entries.push_back({static_cast<Action>(10), Icon::film, L"Nouveau sprite…", L""});
    if (entry) {
        entries.push_back({static_cast<Action>(6), Icon::editColor, L"Renommer…", L"F2"});
        entries.push_back({static_cast<Action>(4), Icon::folder, L"Voir dans l’Explorateur", L""});
        entries.push_back({static_cast<Action>(5), Icon::close, L"Supprimer", L""});
    }
    ClientToScreen(list_, &point);
    const auto command = showContextMenu(point, entries, IsClipboardFormatAvailable(CF_HDROP) ? 0 : 3);
    if (command) performFolderAction(command, entry);
}

void App::performFolderAction(unsigned command, const std::optional<FolderEntry>& entry) {
    if (command == 10) {
        const auto target = entry ? (entry->directory && entry->icon == Icon::folder ? entry->path : entry->path.parent_path()) : folder_;
        newDocument(target); return;
    }
    if (command == 9) { mergeFolderSelection(); return; }
    if (command == 8 && entry) {
        auto sources = selectedFolderPaths();
        if (sources.empty()) sources.push_back(entry->path);
        std::set<fs::path> copies;
        for (const auto& source : sources) {
            fs::path copied; std::wstring error;
            if (!copySpriteEntry(source, source.parent_path(), copied, error)) { alert(error); refreshFiles(); return; }
            copies.insert(copied);
        }
        selectedFiles_ = std::move(copies);
        notice_ = sources.size() == 1 ? L"Élément dupliqué." : L"Éléments dupliqués.";
        refreshFiles(); return;
    }
    if (command == 6 && entry) { beginInlineRename(entry->path); return; }
    if (command == 7) {
        const auto target = entry ? (entry->directory && entry->icon == Icon::folder ? entry->path : entry->path.parent_path()) : folder_;
        fs::path created;
        std::error_code ec;
        for (unsigned number = 1; number < 10000; ++number) {
            const auto name = number == 1 ? translate(L"Nouveau dossier") : translate(L"Nouveau dossier") + L" (" + std::to_wstring(number) + L")";
            const auto candidate = target / name;
            if (fs::create_directory(candidate, ec)) { created = candidate; break; }
            if (ec && ec != std::errc::file_exists) { alert(L"Impossible de créer le dossier."); return; }
            ec.clear();
        }
        if (created.empty()) { alert(L"Impossible de trouver un nom disponible pour le dossier."); return; }
        if (entry && entry->directory && entry->icon == Icon::folder && entry->expandable) expandedFolders_.insert(entry->path);
        refreshFiles();
        beginInlineRename(created, true);
        return;
    }
    if (command == 1 && entry) { activateFile(); return; }
    if (command == 2 && entry) {
        auto sources = selectedFolderPaths();
        if (sources.empty()) sources.push_back(entry->path);
        if (!copyPathsToClipboard(hwnd_, sources)) alert(L"Impossible de copier ces éléments dans le presse-papiers.");
        else { notice_ = sources.size() == 1 ? L"Copié : " + entry->name : L"Éléments copiés."; invalidate(); }
        return;
    }
    if (command == 3) {
        const auto target = entry ? (entry->directory && entry->icon == Icon::folder ? entry->path : entry->path.parent_path()) : folder_;
        const auto sources = clipboardPaths(hwnd_);
        if (sources.empty()) { alert(L"Le presse-papiers ne contient aucun fichier ou dossier."); return; }
        for (const auto& source : sources) {
            fs::path copied;
            std::wstring error;
            if (!copySpriteEntry(source, target, copied, error)) { alert(error); refreshFiles(); return; }
            notice_ = L"Copié dans « " + copied.filename().native() + L" ».";
        }
        if (entry && entry->directory && entry->icon == Icon::folder && entry->expandable) expandedFolders_.insert(entry->path);
        refreshFiles(); return;
    }
    if (command == 4 && entry) {
        if (!revealInExplorer(entry->path)) alert(L"Impossible d’ouvrir l’emplacement dans l’Explorateur.");
        return;
    }
    if (command != 5 || !entry) return;
    auto sources = selectedFolderPaths();
    if (sources.empty()) sources.push_back(entry->path);
    for (const auto& source : sources) {
        const auto attributes = GetFileAttributesW(source.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            alert(L"Un élément est inaccessible ou est un lien de système de fichiers."); return;
        }
    }
    const auto prompt = sources.size() == 1 ? L"Placer « " + entry->name + L" » dans la corbeille ?" :
        L"Placer les " + std::to_wstring(sources.size()) + L" éléments sélectionnés dans la corbeille ?";
    if (MessageBoxW(hwnd_, translate(prompt).c_str(), appName, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (pendingPaste_) finishPaste(true);
    for (const auto& source : sources) {
        const bool directory = (GetFileAttributesW(source.c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        std::wstring error;
        if (!recycleSpritePath(hwnd_, source, error)) { alert(error); refreshFiles(); return; }
        for (auto& doc : tabs_) {
            const bool documentRemoved = !doc.path.empty() && pathInside(doc.path, source);
            if (documentRemoved) doc.framesChanged = true;
            for (auto& frame : doc.frames) {
                if (documentRemoved || (!frame.path.empty() && pathInside(frame.path, source))) frame.layersChanged = true;
            }
        }
        updateTitle();
        if (!directory && _wcsicmp(source.extension().c_str(), L".png") == 0) {
            const auto layers = source.parent_path() / L".spriteeditor" / source.filename();
            if (!recycleSpritePath(hwnd_, layers, error)) { alert(error); refreshFiles(); return; }
        }
        expandedFolders_.erase(source);
    }
    selectedFiles_.clear(); fileSelectionAnchor_.reset();
    notice_ = sources.size() == 1 ? L"Élément placé dans la corbeille." : L"Éléments placés dans la corbeille.";
    refreshFiles();
}

void App::pickColor(bool secondary) {
    auto& active = activeColors_[secondary ? 1 : 0];
    if (const auto chosen = chooseSpriteColor(instance_, hwnd_, active, secondary ? ColorTarget::secondary : ColorTarget::primary)) {
        active = *chosen;
        notice_.clear();
    }
}

void App::addOutline() {
    const auto options = chooseOutline(instance_, hwnd_, activeColors_[0]);
    if (!options) return;
    auto& editor = tab().frame().editor;
    editor.beginEdit();
    editor.outline(options->thickness, options->color);
    const bool changed = editor.finishEdit();
    notice_ = changed ? L"Contour de " + std::to_wstring(options->thickness) + L" px ajouté." : L"Aucun pixel à ajouter au contour.";
    if (changed) updateTitle();
    invalidate(changed);
}

LRESULT CALLBACK App::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* app = static_cast<App*>(create->lpCreateParams);
        app->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (app) return app->message(message, wParam, lParam);
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK App::listProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    auto& app = *reinterpret_cast<App*>(data);
    switch (message) {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wParam), theme.ink);
        SetBkColor(reinterpret_cast<HDC>(wParam), theme.surface);
        SetDCBrushColor(reinterpret_cast<HDC>(wParam), theme.surface);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_PAINT:
        app.paintFolderList(hwnd);
        return 0;
    case WM_MOUSEMOVE: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (app.dragFile_) {
            if (!app.fileDragging_ && (std::abs(point.x - app.fileDragStart_.x) >= app.dp(4) || std::abs(point.y - app.fileDragStart_.y) >= app.dp(4))) {
                app.fileDragging_ = true;
                app.beginFileDragImage(point);
            }
            if (app.fileDragging_) {
                app.moveFileDragImage(point);
                app.setFileHover({});
                app.folderDropIndex_.reset();
                const auto hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
                const auto index = static_cast<std::size_t>(LOWORD(hit)); RECT row{};
                const auto sources = app.selectedFolderPaths();
                if (!HIWORD(hit) && index < app.files_.size() && app.files_[index].directory &&
                    SendMessageW(hwnd, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) != LB_ERR && inside(row, point) &&
                    std::none_of(sources.begin(), sources.end(), [&](const fs::path& source) { return pathInside(app.files_[index].path, source); })) app.folderDropIndex_ = index;
                SetCursor(app.grabCursor_ ? app.grabCursor_ : LoadCursorW(nullptr, IDC_HAND));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        app.updateFileHover(point);
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        break;
    }
    case WM_SETCURSOR:
        if (app.fileDragging_) { SetCursor(app.grabCursor_ ? app.grabCursor_ : LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_MOUSELEAVE:
        app.setFileHover({});
        break;
    case WM_LBUTTONDOWN: {
        if (app.layerRename_ && !app.finishLayerRename(true, false)) return 0;
        if (app.tabRename_ && !app.finishTabRename(true, false)) return 0;
        if (app.inlineRename_ && !app.finishInlineRename(true, false)) return 0;
        app.setFileHover({});
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const auto hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
        const auto index = static_cast<std::size_t>(LOWORD(hit));
        RECT row{};
        if (!HIWORD(hit) && index < app.files_.size() && app.files_[index].expandable &&
            SendMessageW(hwnd, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) != LB_ERR &&
            point.x >= row.left + app.dp(15 * app.files_[index].depth) &&
            point.x < row.left + app.dp(15 * app.files_[index].depth + 18)) {
            SetFocus(hwnd);
            app.toggleFolder(index);
            return 0;
        }
        if (!HIWORD(hit) && index < app.files_.size() && !app.files_[index].parent &&
            SendMessageW(hwnd, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) != LB_ERR && inside(row, point)) {
            SetFocus(hwnd);
            const auto path = app.files_[index].path;
            const bool ctrl = (wParam & MK_CONTROL) != 0, shift = (wParam & MK_SHIFT) != 0;
            app.collapseFileSelectionOnRelease_ = false;
            if (shift && app.fileSelectionAnchor_) {
                const auto anchor = std::find_if(app.files_.begin(), app.files_.end(), [&](const FolderEntry& entry) { return entry.path == *app.fileSelectionAnchor_; });
                const auto first = anchor == app.files_.end() ? index : static_cast<std::size_t>(anchor - app.files_.begin());
                if (!ctrl) app.selectedFiles_.clear();
                for (auto i = std::min(first, index); i <= std::max(first, index); ++i)
                    if (!app.files_[i].parent) app.selectedFiles_.insert(app.files_[i].path);
            } else if (ctrl) {
                if (app.selectedFiles_.contains(path)) app.selectedFiles_.erase(path);
                else app.selectedFiles_.insert(path);
                app.fileSelectionAnchor_ = path;
            } else if (app.selectedFiles_.contains(path) && app.selectedFiles_.size() > 1) {
                app.collapseFileSelectionOnRelease_ = true;
            } else {
                app.selectedFiles_ = {path}; app.fileSelectionAnchor_ = path;
            }
            SendMessageW(hwnd, LB_SETCURSEL, index, 0);
            SendMessageW(app.hwnd_, WM_COMMAND, MAKEWPARAM(folderListId, LBN_SELCHANGE), reinterpret_cast<LPARAM>(hwnd));
            if (!app.selectedFiles_.contains(path)) { InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            app.dragFile_ = app.files_[index].path;
            app.fileDragStart_ = point; app.fileDragging_ = false; app.folderDropIndex_.reset();
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }
    case WM_LBUTTONUP: {
        if (!app.dragFile_) break;
        const auto source = *app.dragFile_;
        const auto sources = app.selectedFolderPaths();
        std::optional<fs::path> target;
        if (app.fileDragging_ && app.folderDropIndex_ && *app.folderDropIndex_ < app.files_.size()) target = app.files_[*app.folderDropIndex_].path;
        const bool dragged = app.fileDragging_;
        if (!dragged && app.collapseFileSelectionOnRelease_) { app.selectedFiles_ = {source}; app.fileSelectionAnchor_ = source; }
        app.collapseFileSelectionOnRelease_ = false;
        app.endFileDragImage();
        app.dragFile_.reset(); app.folderDropIndex_.reset(); app.fileDragging_ = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        if (GetCapture() == hwnd) ReleaseCapture();
        if (dragged && target) {
            std::set<std::wstring> targetNames;
            for (const auto& item : sources) {
                auto name = item.filename().native();
                std::transform(name.begin(), name.end(), name.begin(), towlower);
                std::error_code ec;
                if (!targetNames.insert(name).second || (!samePath(item.parent_path(), *target) && fs::exists(*target / item.filename(), ec)) || ec) {
                    app.alert(L"Un élément portant ce nom existe déjà dans le dossier de destination."); return 0;
                }
                if (isAnimationFolder(item.parent_path())) {
                    const auto stem = item.stem().native();
                    if (!stem.empty() && std::all_of(stem.begin(), stem.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; })) {
                        app.alert(L"Déplacez le dossier du sprite pour conserver ses subimages."); return 0;
                    }
                }
            }
            for (const auto& item : sources) if (!app.moveFolderEntry(item, *target)) break;
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        app.endFileDragImage();
        app.dragFile_.reset(); app.folderDropIndex_.reset(); app.fileDragging_ = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_LBUTTONDBLCLK: {
        app.setFileHover({});
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const auto hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
        const auto index = static_cast<std::size_t>(LOWORD(hit)); RECT row{};
        if (!HIWORD(hit) && index < app.files_.size() &&
            SendMessageW(hwnd, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) != LB_ERR && inside(row, point)) {
            SendMessageW(hwnd, LB_SETCURSEL, index, 0);
            app.activateFile(); return 0;
        }
        break;
    }
    case WM_RBUTTONUP: {
        if (app.layerRename_ && !app.finishLayerRename(true, false)) return 0;
        if (app.tabRename_ && !app.finishTabRename(true, false)) return 0;
        if (app.inlineRename_ && !app.finishInlineRename(true, false)) return 0;
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        app.showFolderMenu(point);
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            app.selectedFiles_.clear();
            for (const auto& file : app.files_) if (!file.parent) app.selectedFiles_.insert(file.path);
            InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        if ((wParam == VK_UP || wParam == VK_DOWN) && !app.files_.empty()) {
            const auto current = SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
            auto next = std::clamp<int>(static_cast<int>(current) + (wParam == VK_UP ? -1 : 1), 0, static_cast<int>(app.files_.size()) - 1);
            if (app.files_[next].parent && app.files_.size() > 1) next = 1;
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (shift && app.fileSelectionAnchor_) {
                const auto anchor = std::find_if(app.files_.begin(), app.files_.end(), [&](const FolderEntry& entry) { return entry.path == *app.fileSelectionAnchor_; });
                const auto first = anchor == app.files_.end() ? next : static_cast<int>(anchor - app.files_.begin());
                if (!ctrl) app.selectedFiles_.clear();
                for (int i = std::min(first, next); i <= std::max(first, next); ++i) if (!app.files_[i].parent) app.selectedFiles_.insert(app.files_[i].path);
            } else if (!ctrl) {
                app.selectedFiles_ = {app.files_[next].path}; app.fileSelectionAnchor_ = app.files_[next].path;
            }
            SendMessageW(hwnd, LB_SETCURSEL, next, 0);
            InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        if (wParam == VK_LEFT || wParam == VK_RIGHT) {
            const auto index = SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
            if (index >= 0 && static_cast<std::size_t>(index) < app.files_.size()) {
                const auto& file = app.files_[index];
                if (file.expandable && ((wParam == VK_RIGHT && !file.expanded) || (wParam == VK_LEFT && file.expanded))) {
                    app.toggleFolder(static_cast<std::size_t>(index)); return 0;
                }
            }
        }
        break;
    case WM_MOUSEWHEEL:
    case WM_VSCROLL: {
        if (app.inlineRename_ && !app.finishInlineRename(true, false)) return 0;
        const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        POINT cursor{};
        if (GetCursorPos(&cursor) && WindowFromPoint(cursor) == hwnd) {
            ScreenToClient(hwnd, &cursor);
            app.updateFileHover(cursor);
        } else {
            app.setFileHover({});
        }
        return result;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, listProc, id);
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

LRESULT App::message(UINT message, WPARAM wParam, LPARAM lParam) {
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message) {
    case appWarningMessage:
        alert(reinterpret_cast<const wchar_t*>(lParam)); return 0;
    case appInlineRenameMessage:
        if (inlineRename_ == reinterpret_cast<HWND>(lParam) && (wParam != 2 || GetFocus() != inlineRename_))
            finishInlineRename(wParam != 0, wParam != 2);
        return 0;
    case appTabRenameMessage:
        if (tabRename_ == reinterpret_cast<HWND>(lParam) && (wParam != 2 || GetFocus() != tabRename_))
            finishTabRename(wParam != 0, wParam != 2);
        return 0;
    case appLayerRenameMessage:
        if (layerRename_ == reinterpret_cast<HWND>(lParam) && (wParam != 2 || GetFocus() != layerRename_))
            finishLayerRename(wParam != 0, wParam != 2);
        return 0;
    case WM_CREATE: {
        dpi_ = GetDpiForWindow(hwnd_);
        DragAcceptFiles(hwnd_, TRUE);
        dropperCursor_ = createDropperCursor(GetSystemMetricsForDpi(SM_CXCURSOR, dpi_));
        grabCursor_ = createGrabCursor(GetSystemMetricsForDpi(SM_CXCURSOR, dpi_));
        applyTheme();
        list_ = CreateWindowExW(0, L"LISTBOX", L"Sprites du dossier de travail",
                                WS_VISIBLE | WS_CHILD | WS_CLIPCHILDREN | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                                LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                                0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(folderListId)), instance_, nullptr);
        if (!list_) return -1;
        rescaleWidth_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                       0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESCALE_WIDTH)), instance_, nullptr);
        rescaleHeight_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                        0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESCALE_HEIGHT)), instance_, nullptr);
        selectionScale_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"100", WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                         0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SELECTION_SCALE)), instance_, nullptr);
        gridWidthEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                        0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_GRID_WIDTH)), instance_, nullptr);
        gridHeightEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                         0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_GRID_HEIGHT)), instance_, nullptr);
        gridColorEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                        0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_GRID_COLOR)), instance_, nullptr);
        if (!rescaleWidth_ || !rescaleHeight_ || !selectionScale_ || !gridWidthEdit_ || !gridHeightEdit_ || !gridColorEdit_) return -1;
        styleEdit(gridWidthEdit_); styleEdit(gridHeightEdit_); styleEdit(gridColorEdit_);
        setEditStepLimits(gridWidthEdit_, 1, maxSpriteSize); setEditStepLimits(gridHeightEdit_, 1, maxSpriteSize);
        SendMessageW(gridWidthEdit_, EM_SETLIMITTEXT, 5, 0); SendMessageW(gridHeightEdit_, EM_SETLIMITTEXT, 5, 0);
        SendMessageW(gridColorEdit_, EM_SETLIMITTEXT, 7, 0);
        styleEdit(rescaleWidth_); styleEdit(rescaleHeight_); styleEdit(selectionScale_);
        setEditStepLimits(rescaleWidth_, 1, maxSpriteSize); setEditStepLimits(rescaleHeight_, 1, maxSpriteSize);
        setEditStepLimits(selectionScale_, 1, 1600);
        SendMessageW(rescaleWidth_, EM_SETLIMITTEXT, 5, 0);
        SendMessageW(rescaleHeight_, EM_SETLIMITTEXT, 5, 0);
        SendMessageW(selectionScale_, EM_SETLIMITTEXT, 4, 0);
        SetWindowSubclass(list_, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
        setFonts();
        layout();
        setFitZoom();
        std::wstring exe(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        favoriteFolders_ = savedFavoriteFolders();
        if (const auto saved = savedWorkingFolder()) {
            setFolder(*saved);
        } else if (length > 0 && length < exe.size()) {
            exe.resize(length);
            setFolder(fs::path(exe).parent_path());
        } else {
            std::error_code error;
            setFolder(fs::current_path(error));
        }
        updateRescaleFields();
        SetTimer(hwnd_, selectionTimer, 120, nullptr);
        return 0;
    }
    case WM_SIZE:
        if (list_ && wParam != SIZE_MINIMIZED) {
                    layout();
            pointerPixel_.reset();
            invalidate();
        }
        return 0;
    case WM_DPICHANGED: {
        toolsScroll_ = MulDiv(toolsScroll_, HIWORD(wParam), dpi_);
        dpi_ = HIWORD(wParam);
        if (dropperCursor_) DestroyCursor(dropperCursor_);
        dropperCursor_ = createDropperCursor(GetSystemMetricsForDpi(SM_CXCURSOR, dpi_));
        if (grabCursor_) DestroyCursor(grabCursor_);
        grabCursor_ = createGrabCursor(GetSystemMetricsForDpi(SM_CXCURSOR, dpi_));
        setFonts();
        const auto& bounds = *reinterpret_cast<RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr, bounds.left, bounds.top, width(bounds), height(bounds), SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        invalidate();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto& info = *reinterpret_cast<MINMAXINFO*>(lParam);
        RECT bounds = box(0, 0, dp(830), dp(590));
        AdjustWindowRectExForDpi(&bounds, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi_);
        info.ptMinTrackSize = {width(bounds), height(bounds)};
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT state{};
        const auto dc = BeginPaint(hwnd_, &state);
        if (focusScale_ && buffer_) {
            Painter p{bufferDc_};
            drawFocusCanvas(p);
            drawCanvasOverlays(p);
            for (const auto& button : buttons_) {
                RECT intersection{};
                if (IntersectRect(&intersection, &button.rect, &canvas_)) drawButton(p, button);
            }
            drawMultiViewTip(p);
            if (gridPanelOpen_) drawGridPanel(p);
            const auto bounds = box(canvas_.right - dp(73), canvas_.bottom, dp(59), dp(50));
            p.fill(bounds, theme.panel);
            p.text(bounds, std::to_wstring(static_cast<int>(std::lround(viewScale() * 100))) + L" %", mono_, theme.ink, DT_RIGHT);
            BitBlt(dc, state.rcPaint.left, state.rcPaint.top, width(state.rcPaint), height(state.rcPaint), bufferDc_, state.rcPaint.left, state.rcPaint.top, SRCCOPY);
        } else paintWindow(dc);
        EndPaint(hwnd_, &state);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) setFileHover({});
        break;
    case WM_TIMER:
        if (wParam == gridTipTimer) {
            KillTimer(hwnd_, gridTipTimer);
            showGridTip_ = gridPanelOpen_ && (hovered_ == gridToggleVisible || hovered_ == gridToggleSnap);
            invalidate(); return 0;
        }
        if (wParam == warningTimer) { KillTimer(hwnd_, warningTimer); errorNotice_.clear(); InvalidateRect(hwnd_, &status_, FALSE); return 0; }
        if (wParam == focusTimer && focusScale_) {
            const double t = std::min(1.0, static_cast<double>(GetTickCount64() - focusStartTime_) / 450.0);
            const double eased = canvas_view::easeInOut(t);
            *focusScale_ = focusStartScale_ + (focusTargetZoom_ / 100.0 - focusStartScale_) * eased;
            tab().pan = {static_cast<LONG>(std::lround(focusStartPan_.x * (1 - eased))),
                         static_cast<LONG>(std::lround(focusStartPan_.y * (1 - eased)))};
            if (t >= 1) { KillTimer(hwnd_, focusTimer); focusScale_.reset(); tab().zoom = focusTargetZoom_; tab().pan = {}; releaseFocusPreview(); }
            RECT area = canvas_; area.bottom = std::min(client_.bottom, canvas_.bottom + dp(50));
            InvalidateRect(hwnd_, &area, FALSE);
            return 0;
        }
        if (wParam == playbackTimer) {
            if (playing_ && tab().animation) {
                if (!tab().loop && tab().currentFrame + 1 >= tab().frames.size()) setPlaying(false);
                else selectFrame((tab().currentFrame + 1) % tab().frames.size());
            }
            return 0;
        }
        if (wParam == selectionTimer) {
            if (tab().frame().selection || marquee_) {
                selectionPhase_ = (selectionPhase_ + 1) & 7;
                InvalidateRect(hwnd_, &canvas_, FALSE);
            }
            return 0;
        }
        break;
    case WM_CTLCOLORSTATIC: {
        wchar_t kind[16]{};
        GetClassNameW(reinterpret_cast<HWND>(lParam), kind, static_cast<int>(std::size(kind)));
        if (_wcsicmp(kind, L"Edit") != 0) break;
        [[fallthrough]];
    }
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lParam) == layerRename_) {
            SetBkColor(reinterpret_cast<HDC>(wParam), theme.accentBg);
            SetTextColor(reinterpret_cast<HDC>(wParam), theme.ink);
            SetDCBrushColor(reinterpret_cast<HDC>(wParam), theme.accentBg);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        SetBkColor(reinterpret_cast<HDC>(wParam), theme.listBg);
        SetTextColor(reinterpret_cast<HDC>(wParam), theme.ink);
        return reinterpret_cast<LRESULT>(listBrush_);
    case WM_CTLCOLORLISTBOX:
        SetBkColor(reinterpret_cast<HDC>(wParam), theme.listBg);
        SetTextColor(reinterpret_cast<HDC>(wParam), theme.ink);
        return reinterpret_cast<LRESULT>(listBrush_);
    case WM_MEASUREITEM:
        if (wParam == folderListId) {
            reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = dp(24);
            return TRUE;
        }
        if (auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(lParam); item.CtlType == ODT_MENU && item.itemData) {
            const auto& command = *reinterpret_cast<const MenuEntry*>(item.itemData);
            item.itemWidth = dp(258);
            item.itemHeight = dp(command.action == preferences || command.action == quitApp ? 38 : 31);
            return TRUE;
        }
        break;
    case WM_DRAWITEM:
        if (wParam == folderListId) {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            InvalidateRect(item.hwndItem, &item.rcItem, FALSE);
            return TRUE;
        }
        if (const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam); item.CtlType == ODT_MENU && item.itemData) {
            drawMenuItem(item);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_GRID_WIDTH || LOWORD(wParam) == ID_GRID_HEIGHT || LOWORD(wParam) == ID_GRID_COLOR) {
            if (HIWORD(wParam) == EN_CHANGE) updateGridInputs();
            return 0;
        }
        if (LOWORD(wParam) == folderListId) {
            frameKeyboardFocus_ = false;
            if (HIWORD(wParam) == LBN_DBLCLK) activateFile();
        } else if (LOWORD(wParam) == ID_RESCALE_WIDTH || LOWORD(wParam) == ID_RESCALE_HEIGHT || LOWORD(wParam) == ID_SELECTION_SCALE) {
            return 0;
        } else {
            perform(static_cast<Action>(LOWORD(wParam)));
        }
        return 0;
    case WM_LBUTTONDOWN: pointerDown(point, PointerButton::left); return 0;
    case WM_LBUTTONUP: pointerUp(point, PointerButton::left); return 0;
    case WM_MBUTTONDOWN: pointerDown(point, PointerButton::middle); return 0;
    case WM_MBUTTONUP: pointerUp(point, PointerButton::middle); return 0;
    case WM_RBUTTONDOWN: pointerDown(point, PointerButton::right); return 0;
    case WM_RBUTTONUP: pointerUp(point, PointerButton::right); return 0;
    case WM_MOUSEMOVE: pointerMove(point); return 0;
    case WM_MOUSELEAVE:
        showGridTip_ = false; KillTimer(hwnd_, gridTipTimer);
        hovered_ = none;
        hoveredTab_.reset();
        hoveredFrame_.reset();
        hoveredSplitter_ = Gesture::idle;
        pointerPixel_.reset();
        invalidate();
        return 0;
    case WM_KEYDOWN:
        if (gesture_ == Gesture::idle && !pendingPaste_ && tab().frame().selection &&
            !layerKeyboardFocus_ && !frameKeyboardFocus_ &&
            !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000) &&
            (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_UP || wParam == VK_DOWN)) {
            auto& frame = tab().frame();
            const Point offset{(wParam == VK_RIGHT) - (wParam == VK_LEFT), (wParam == VK_DOWN) - (wParam == VK_UP)};
            const auto previous = *frame.selection;
            const auto revision = frame.editor.revision();
            frame.editor.beginEdit();
            if (floatingPaste_) {
                floatingPaste_->origin.x += offset.x; floatingPaste_->origin.y += offset.y;
                floatingPaste_->mirrorH |= brushMirrorH_; floatingPaste_->mirrorV |= brushMirrorV_;
                frame.editor.previewPasteOn(floatingPaste_->background, floatingPaste_->pixels, floatingPaste_->origin,
                                            floatingPaste_->mirrorH, floatingPaste_->mirrorV);
            } else frame.editor.moveSelection(previous, offset, brushMirrorH_, brushMirrorV_);
            frame.selection = previous.translated(offset);
            if (frame.editor.finishEdit()) {
                if (frame.selectionRevisions.size() > 128) frame.selectionRevisions.clear();
                frame.selectionRevisions[revision] = previous;
                frame.selectionRevisions[frame.editor.revision()] = frame.selection;
                updateTitle();
            }
            const auto& sprite = frame.editor.sprite();
            if (frame.selection->left >= sprite.width || frame.selection->top >= sprite.height ||
                frame.selection->right <= 0 || frame.selection->bottom <= 0) {
                frame.selection.reset(); floatingPaste_.reset(); layoutTools();
            }
            invalidate(true); return 0;
        }
        [[fallthrough]];
    case WM_KEYUP:
        if (wParam == VK_SHIFT && gesture_ == Gesture::shape) {
            POINT cursor{}; GetCursorPos(&cursor); ScreenToClient(hwnd_, &cursor);
            if (const auto pixel = canvasPixel(cursor, true)) { updateShape(*pixel); invalidate(true); }
        }
        if (wParam == VK_SHIFT && gesture_ == Gesture::line) {
            POINT cursor{}; GetCursorPos(&cursor); ScreenToClient(hwnd_, &cursor);
            pointerMove(cursor);
        }
        if (wParam == VK_SHIFT && geometryDraft_) invalidate();
        if (wParam == VK_CONTROL) {
            POINT cursor{};
            if (GetCursorPos(&cursor)) {
                ScreenToClient(hwnd_, &cursor);
                if (inside(canvas_, cursor)) SendMessageW(hwnd_, WM_SETCURSOR, reinterpret_cast<WPARAM>(hwnd_), HTCLIENT);
            }
            invalidate();
        }
        break;
    case WM_MOUSEWHEEL: {
        POINT cursor = point;
        ScreenToClient(hwnd_, &cursor);
        if (inside(canvas_, cursor) && (gesture_ == Gesture::idle || gesture_ == Gesture::selection)) {
            wheelRemainder_ += GET_WHEEL_DELTA_WPARAM(wParam);
            const int steps = wheelRemainder_ / WHEEL_DELTA;
            wheelRemainder_ %= WHEEL_DELTA;
            if (steps) {
                setZoom(canvas_view::stepZoom(tab().zoom, steps, (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT) != 0), cursor);
                if (gesture_ == Gesture::selection) pointerMove(cursor);
            }
        } else if (inside(toolsPanel_, cursor) && gesture_ == Gesture::idle) {
            scrollTools(toolsScroll_ - MulDiv(GET_WHEEL_DELTA_WPARAM(wParam), dp(42), WHEEL_DELTA));
        } else if (tab().animation && inside(timeline_, cursor) && gesture_ == Gesture::idle) {
            perform(GET_WHEEL_DELTA_WPARAM(wParam) < 0 ? nextFrame : previousFrame);
        }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && reinterpret_cast<HWND>(wParam) == hwnd_) {
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(hwnd_, &cursor);
            const auto action = hit(cursor);
            const auto split = splitterAt(cursor);
            const int edges = (gesture_ == Gesture::resizeSprite || gesture_ == Gesture::resizeSelection) ? resizeEdges_ :
                              (resizeEdgesAt(cursor) ? resizeEdgesAt(cursor) : selectionResizeEdgesAt(cursor));
            LPCWSTR kind = IDC_ARROW;
            if (gesture_ == Gesture::resizeFolder || gesture_ == Gesture::resizeTools || split != Gesture::idle) kind = IDC_SIZEWE;
            else if (((GetKeyState(VK_CONTROL) & 0x8000) || tool_ == eyedropper) && action == none && canvasPixel(cursor) && dropperCursor_) {
                SetCursor(dropperCursor_); return TRUE;
            }
            else if (edges) {
                if ((edges & 3) && (edges & 12)) kind = ((edges == 5 || edges == 10) ? IDC_SIZENWSE : IDC_SIZENESW);
                else kind = (edges & 3) ? IDC_SIZEWE : IDC_SIZENS;
            }
            else if (gesture_ == Gesture::pan || gesture_ == Gesture::moveSelection) kind = IDC_SIZEALL;
            else if (gesture_ == Gesture::rotateSelection || (tool_ == rotateFree && inside(canvas_, cursor))) kind = IDC_SIZEWE;
            else if ((action != none && enabled(action)) || hitTab(cursor) || hitFrame(cursor) || (tool_ == hand && inside(canvas_, cursor))) kind = IDC_HAND;
            else if (gesture_ == Gesture::idle && !pendingPaste_ && isMarqueeTool(tool_) &&
                     selectionEditFromKeys() == SelectionEdit::replace && overSelection(canvasPixel(cursor))) kind = IDC_SIZEALL;
            else if ((isMarqueeTool(tool_) && inside(canvas_, cursor)) || (tool_ != brush && canvasPixel(cursor))) kind = IDC_CROSS;
            SetCursor(LoadCursorW(nullptr, kind));
            return TRUE;
        }
        break;
    case WM_DROPFILES: {
        const auto drop = reinterpret_cast<HDROP>(wParam);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<fs::path> paths;
        for (UINT i = 0; i < count; ++i) {
            const UINT length = DragQueryFileW(drop, i, nullptr, 0);
            if (!length) continue;
            std::wstring name(static_cast<std::size_t>(length) + 1, L'\0');
            if (!DragQueryFileW(drop, i, name.data(), length + 1)) continue;
            name.resize(length);
            fs::path path(name);
            std::error_code ec;
            if (imageReaderForPath(path) && fs::is_regular_file(path, ec))
                paths.push_back(std::move(path));
        }
        DragFinish(drop);
        if (paths.empty()) {
            alert(L"Déposez un ou plusieurs fichiers PNG, JPEG ou WebP.");
            return 0;
        }
        if (layerRename_ && !finishLayerRename(true, false)) return 0;
        if (tabRename_ && !finishTabRename(true, false)) return 0;
        if (inlineRename_ && !finishInlineRename(true, false)) return 0;
        finishGesture();
        if (pendingPaste_) finishPaste(true);
        for (const auto& path : paths) loadDocument(path);
        return 0;
    }
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if (gesture_ != Gesture::idle || pressed_ != none || pressedTab_ || pressedFrame_ || dragLayer_) finishGesture();
        return 0;
    case WM_CLOSE:
        setPlaying(false);
        finishGesture();
        if (pendingPaste_) finishPaste(true);
        for (std::size_t i = 0; i < tabs_.size(); ++i) {
            if (!tabs_[i].dirty()) continue;
            activateTab(i);
            if (!confirmClose()) return 0;
        }
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY: KillTimer(hwnd_, gridTipTimer); KillTimer(hwnd_, focusTimer); KillTimer(hwnd_, selectionTimer); PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

int App::run() {
    WNDCLASSEXW kind{};
    kind.cbSize = sizeof(kind);
    kind.style = CS_HREDRAW | CS_VREDRAW;
    kind.lpfnWndProc = windowProc;
    kind.hInstance = instance_;
    kind.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(ID_APP_ICON));
    kind.hIconSm = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(ID_APP_ICON), IMAGE_ICON, 32, 32, LR_SHARED));
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    kind.lpszClassName = L"SpriteEditorWindow";
    if (!RegisterClassExW(&kind)) return 1;

    dpi_ = GetDpiForSystem();
    RECT bounds{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &bounds, 0);
    const int w = std::min(dp(1250), width(bounds));
    const int h = std::min(dp(805), height(bounds));
    const auto window = CreateWindowExW(0, kind.lpszClassName, appName,
                                        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, bounds.left + (width(bounds) - w) / 2,
                                        bounds.top + (height(bounds) - h) / 2, w, h, nullptr, nullptr, instance_, this);
    if (!window) return 1;
    updateTitle();
    ShowWindow(window, SW_SHOWMAXIMIZED);
    if (!IsZoomed(window)) ShowWindow(window, SW_SHOWMAXIMIZED);
    setFitZoom();
    invalidate(true);
    UpdateWindow(window);

    constexpr BYTE ctrl = FVIRTKEY | FCONTROL;
    ACCEL keys[] = {{ctrl, 'N', newSprite}, {ctrl, 'O', openSprite}, {ctrl, 'S', saveSprite},
        {ctrl, 'C', copySelection}, {ctrl, 'V', pasteSelection}, {FVIRTKEY, 'F', recenterSprite}, {FVIRTKEY, 'K', gridToggleVisible},
        {FVIRTKEY | FALT, 'F', fileMenu}, {FVIRTKEY | FALT, 'O', toolsMenu}, {ctrl, 'W', closeTab},
        {ctrl, VK_TAB, nextTab}, {ctrl | FSHIFT, VK_TAB, previousTab},
        {ctrl | FSHIFT, 'S', saveAll}, {ctrl, 'Z', undo}, {ctrl, 'Y', redo}, {ctrl | FSHIFT, 'Z', redo},
        {ctrl, 'A', selectAll}, {ctrl, 'D', deselect}, {FVIRTKEY, VK_ESCAPE, deselect},
        {FVIRTKEY, VK_DELETE, deleteSelection}, {FVIRTKEY, VK_F5, refreshFolder},
        {FVIRTKEY, VK_ADD, zoomIn}, {FVIRTKEY, VK_SUBTRACT, zoomOut}};
    const auto shortcuts = CreateAcceleratorTableW(keys, static_cast<int>(std::size(keys)));
    MSG event{};
    while (GetMessageW(&event, nullptr, 0, 0) > 0) {
        if (event.hwnd == inlineRename_ || event.hwnd == tabRename_ || event.hwnd == layerRename_) {
            TranslateMessage(&event); DispatchMessageW(&event); continue;
        }
        if (event.hwnd == gridWidthEdit_ || event.hwnd == gridHeightEdit_ || event.hwnd == gridColorEdit_) {
            if (event.message == WM_KEYDOWN && (event.wParam == VK_RETURN || event.wParam == VK_ESCAPE)) {
                if (event.wParam == VK_ESCAPE) showGridMenu();
                SetFocus(hwnd_); continue;
            }
            if (event.message == WM_KEYDOWN && event.wParam == VK_TAB) {
                SetFocus(event.hwnd == gridWidthEdit_ ? gridHeightEdit_ : (event.hwnd == gridHeightEdit_ ? gridColorEdit_ : gridWidthEdit_));
                continue;
            }
            TranslateMessage(&event); DispatchMessageW(&event); continue;
        }
        if (event.hwnd == selectionScale_) {
            if (event.message == WM_KEYDOWN && event.wParam == VK_RETURN) {
                perform(applySelectionScale);
                SetFocus(hwnd_);
                continue;
            }
            if (event.message == WM_KEYDOWN && event.wParam == VK_ESCAPE) {
                SetWindowTextW(selectionScale_, L"100");
                SetFocus(hwnd_);
                continue;
            }
            if (event.message == WM_KEYDOWN && event.wParam == VK_TAB) {
                SetFocus(hwnd_);
                continue;
            }
            TranslateMessage(&event);
            DispatchMessageW(&event);
            continue;
        }
        if (event.hwnd == rescaleWidth_ || event.hwnd == rescaleHeight_) {
            if (event.message == WM_KEYDOWN && event.wParam == VK_RETURN) {
                perform(applyRescale);
                SetFocus(hwnd_);
                continue;
            }
            if (event.message == WM_KEYDOWN && event.wParam == VK_ESCAPE) {
                updateRescaleFields();
                SetFocus(hwnd_);
                continue;
            }
            if (event.message == WM_KEYDOWN && event.wParam == VK_TAB) {
                SetFocus(event.hwnd == rescaleWidth_ ? rescaleHeight_ : rescaleWidth_);
                continue;
            }
            TranslateMessage(&event);
            DispatchMessageW(&event);
            continue;
        }
        if (event.message == WM_KEYDOWN && event.wParam == VK_F2 && (event.hwnd == window || event.hwnd == list_)) {
            if (event.hwnd == list_) {
                const auto selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
                if (selected >= 0 && static_cast<std::size_t>(selected) < files_.size() && !files_[selected].parent)
                    performFolderAction(6, files_[selected]);
            } else if (layerKeyboardFocus_) beginLayerRename(tab().frame().activeLayer);
            else renameTab(activeTab_);
            continue;
        }
        if (event.hwnd == list_ && event.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) &&
            (event.wParam == 'C' || event.wParam == 'V')) {
            const auto selected = SendMessageW(list_, LB_GETCURSEL, 0, 0);
            std::optional<FolderEntry> entry;
            if (selected >= 0 && static_cast<std::size_t>(selected) < files_.size() && !files_[selected].parent) entry = files_[selected];
            performFolderAction(event.wParam == 'C' ? 2 : 3, entry);
            continue;
        }
        if (event.hwnd == list_ && event.message == WM_KEYDOWN && event.wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            DispatchMessageW(&event);
            continue;
        }
        if (event.message == WM_KEYDOWN && event.wParam == VK_DELETE && event.hwnd != window) {
            TranslateMessage(&event);
            DispatchMessageW(&event);
            continue;
        }
        if (pendingPaste_ && event.message == WM_KEYDOWN && event.wParam == VK_RETURN) {
            finishPaste(true);
            continue;
        }
        if (TranslateAcceleratorW(window, shortcuts, &event)) continue;
        if (event.message == WM_MOUSEWHEEL) {
            POINT cursor{GET_X_LPARAM(event.lParam), GET_Y_LPARAM(event.lParam)};
            ScreenToClient(hwnd_, &cursor);
            if (event.hwnd != window && IsChild(window, event.hwnd) &&
                (inside(canvas_, cursor) || inside(toolsPanel_, cursor) || inside(timeline_, cursor))) {
                SendMessageW(window, event.message, event.wParam, event.lParam);
                continue;
            }
            if (event.hwnd == window && inside(listBounds_, cursor)) {
                SendMessageW(list_, event.message, event.wParam, event.lParam);
                continue;
            }
        }
        if (event.message == WM_KEYDOWN && event.wParam == VK_TAB) {
            SetFocus(event.hwnd == list_ ? window : list_);
            continue;
        }
        if (event.message == WM_KEYDOWN && event.hwnd == list_ && event.wParam == VK_RETURN) {
            activateFile();
            continue;
        }
        if (event.message == WM_CHAR) {
            if (event.wParam == '+' || event.wParam == '=' || event.wParam == '-') {
                perform(event.wParam == '+' ? zoomIn : (event.wParam == '=' ? zoomActual : zoomOut));
                continue;
            }
            if (event.hwnd == window) {
                for (const auto& tool : toolList) {
                    if (event.wParam == static_cast<WPARAM>(tool.key) || event.wParam == static_cast<WPARAM>(tool.key + L'a' - L'A')) {
                        perform(tool.action);
                        break;
                    }
                }
                if (event.wParam >= 32) continue;
            }
        }
        TranslateMessage(&event);
        DispatchMessageW(&event);
    }
    if (shortcuts) DestroyAcceleratorTable(shortcuts);
    return static_cast<int>(event.wParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(com)) {
        OutputDebugStringW(L"SpriteEditor : impossible d’initialiser les composants Windows.\n");
        return 1;
    }
    App app(instance);
    loadAppearance();
    const int result = app.run();
    CoUninitialize();
    return result;
}
