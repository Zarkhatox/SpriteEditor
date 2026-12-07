#include "../file_ops.hpp"
#include "../localization.hpp"
#include <windows.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs = std::filesystem;
int main() {
    const auto root = fs::temp_directory_path() / (L"sprite-copy-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    const auto src = root / L"spr_original";
    const auto dest = root / L"destination";
    fs::create_directories(src / L"nested"); fs::create_directories(dest);
    std::ofstream(src / L"0.png") << "pixels";
    std::ofstream(src / L"nested" / L"data.txt") << "data";
    fs::path result; std::wstring error;
    assert(!copySpriteEntry(src, src / L"nested", result, error));
    assert(copySpriteEntry(src, dest, result, error));
    assert(result == dest / L"spr_original" && fs::exists(result / L"nested" / L"data.txt"));
    assert(copySpriteEntry(src, dest, result, error));
    assert(result.filename() == L"spr_original - Copy");
    assert(copySpriteEntry(src / L"0.png", dest, result, error));
    assert(result.filename() == L"0.png");
    assert(copySpriteEntry(src / L"0.png", dest, result, error));
    assert(result.filename() == L"0 - Copy.png");
    ui::english = false;
    assert(copySpriteEntry(src / L"0.png", dest, result, error));
    assert(result.filename() == L"0 - Copie.png");
    ui::english = true;
    fs::create_directories(src / L".spriteeditor" / L"0.png");
    std::ofstream(src / L".spriteeditor" / L"0.png" / L"layers.txt") << "1\n1\n";
    assert(copySpriteEntry(src / L"0.png", dest, result, error));
    assert(fs::exists(dest / L".spriteeditor" / result.filename() / L"layers.txt"));
    assert(pathInside(src / L"nested", src) && !pathInside(dest, src));
    fs::remove_all(root);
    std::cout << "Sprite copying and collision handling passed\n";
}
