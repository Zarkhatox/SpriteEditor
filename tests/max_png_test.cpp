#include "../png.hpp"
#include <windows.h>
#include <objbase.h>
#include <cassert>
#include <filesystem>
#include <iostream>

int main() {
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    const auto path = std::filesystem::temp_directory_path() / L"sprite-maximum-size-test.png";
    std::wstring error;
    {
        Sprite large(maxSpriteSize, maxSpriteSize);
        large.pixels.back() = 0xff123456;
        if (!writePng(path, large, error)) { std::wcerr << error << L'\n'; return 1; }
    }
    {
        Sprite decoded;
        if (!readPng(path, decoded, error)) { std::wcerr << error << L'\n'; return 1; }
        assert(decoded.width == maxSpriteSize && decoded.height == maxSpriteSize);
        assert(decoded.pixels.back() == 0xff123456);
    }
    std::filesystem::remove(path);
    CoUninitialize();
    std::cout << "16384 x 16384 PNG roundtrip passed\n";
}
