#include "../file_ops.hpp"
#include <windows.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs = std::filesystem;
int main() {
    const auto root = fs::temp_directory_path() / (L"sprite-rename-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    const auto sprite = root / L"spr_original";
    fs::create_directories(sprite / L".spriteeditor" / L"0.png");
    std::ofstream(sprite / L"0.png") << "pixels";
    std::ofstream(sprite / L".spriteeditor" / L"0.png" / L"layers.txt") << "layers";
    fs::path result; std::wstring error;
    assert(!validEntryName(L"CON.png") && !validEntryName(L"bad/name") && !validEntryName(L"bad."));
    assert(validEntryName(L"spr_étoile"));
    assert(renameSpriteEntry(sprite, L"spr_autre", result, error));
    assert(!fs::exists(sprite) && fs::exists(result / L".spriteeditor" / L"0.png" / L"layers.txt"));
    assert(rebaseEntryPath(sprite / L"0.png", sprite, result) == result / L"0.png");
    assert(rebaseEntryPath(sprite / L"pending.png", sprite, result) == result / L"pending.png");
    assert(rebaseEntryPath(root / L"spr_original_other" / L"0.png", sprite, result) == root / L"spr_original_other" / L"0.png");
    const auto png = root / L"image.png";
    fs::create_directories(root / L".spriteeditor" / L"image.png");
    std::ofstream(png) << "pixels";
    std::ofstream(root / L".spriteeditor" / L"image.png" / L"layers.txt") << "layers";
    assert(renameSpriteEntry(png, L"image2.png", result, error));
    assert(fs::exists(root / L"image2.png") && fs::exists(root / L".spriteeditor" / L"image2.png" / L"layers.txt"));
    fs::create_directories(root / L".spriteeditor" / L"blocked.png");
    fs::path blocked;
    assert(!renameSpriteEntry(result, L"blocked.png", blocked, error));
    assert(fs::exists(root / L"image2.png") && fs::exists(root / L".spriteeditor" / L"image2.png" / L"layers.txt"));
    std::ofstream(root / L"already.png") << "keep";
    fs::path rejected;
    assert(!renameSpriteEntry(result, L"already.png", rejected, error));
    assert(fs::exists(root / L"image2.png") && fs::exists(root / L"already.png"));
    assert(renameSpriteEntry(result, L"IMAGE2.png", result, error));
    assert(fs::exists(root / L"IMAGE2.png") && fs::exists(root / L".spriteeditor" / L"IMAGE2.png" / L"layers.txt"));
    fs::remove_all(root);
    std::cout << "Sprite renaming and layer paths passed\n";
}
