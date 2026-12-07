#include "../file_ops.hpp"
#include <windows.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs = std::filesystem;
int main() {
    const auto root = fs::temp_directory_path() / (L"sprite-move-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    const auto src = root / L"spr_original";
    const auto dest = root / L"destination";
    fs::create_directories(src / L"nested"); fs::create_directories(dest);
    std::ofstream(src / L"0.png") << "pixels";
    fs::path result; std::wstring error;
    assert(!moveSpriteEntry(src, src / L"nested", result, error));
    assert(fs::exists(src / L"0.png"));
    assert(moveSpriteEntry(src, dest, result, error));
    assert(result == dest / L"spr_original" && fs::exists(result / L"0.png") && !fs::exists(src));
    const auto png = root / L"image.png";
    fs::create_directories(root / L".spriteeditor" / L"image.png");
    std::ofstream(png) << "pixels";
    std::ofstream(root / L".spriteeditor" / L"image.png" / L"layers.txt") << "layers";
    assert(moveSpriteEntry(png, dest, result, error));
    assert(fs::exists(dest / L"image.png") && fs::exists(dest / L".spriteeditor" / L"image.png" / L"layers.txt"));
    std::ofstream(root / L"image.png") << "other";
    assert(!moveSpriteEntry(root / L"image.png", dest, result, error));
    assert(fs::exists(root / L"image.png") && fs::exists(dest / L"image.png"));
    fs::remove_all(root);
    std::cout << "Sprite moves, layers and collision protection passed\n";
}
