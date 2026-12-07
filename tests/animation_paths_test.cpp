#include "../animation.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <windows.h>

bool readPng(const std::filesystem::path&, Sprite&, std::wstring&) { return true; }
bool writePng(const std::filesystem::path&, const Sprite&, std::wstring&, bool) { return true; }

int main() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / (L"sprite-animation-test-" + std::to_wstring(GetCurrentProcessId()));
    const auto folder = root / L"spr_test";
    fs::create_directories(folder);
    const wchar_t* names[] = {L"10.png", L"2.png", L"0.png", L"1.PNG", L"preview.png", L"-1.png", L"3.txt"};
    for (const auto* name : names)
        std::ofstream(folder / name).put('x');
    std::wstring error;
    assert(isAnimationFolder(folder));
    assert(isAnimationFolder(root / L"spr_"));
    const auto paths = animationPaths(folder, error);
    assert(error.empty() && paths.size() == 4);
    assert(paths[0].stem() == L"0" && paths[1].stem() == L"1");
    assert(paths[2].stem() == L"2" && paths[3].stem() == L"10");
    for (const auto* name : names) fs::remove(folder / name);
    fs::remove(folder);
    fs::remove(root);
    std::cout << "Numbered animation frames passed\n";
}
