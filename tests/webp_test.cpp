#include "../png.hpp"
#include <windows.h>
#include <objbase.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    // A one-pixel WebP image.
    const unsigned char webp[] = {
        0x52, 0x49, 0x46, 0x46, 0x22, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50,
        0x56, 0x50, 0x38, 0x20, 0x16, 0x00, 0x00, 0x00, 0x30, 0x01, 0x00, 0x9d,
        0x01, 0x2a, 0x01, 0x00, 0x01, 0x00, 0x0e, 0xc0, 0xfe, 0x25, 0xa4, 0x00,
        0x03, 0x70, 0x00, 0x00, 0x00, 0x00
    };
    const auto path = std::filesystem::temp_directory_path() / L"spriteeditor-webp-test.webp";
    { std::ofstream file(path, std::ios::binary); file.write(reinterpret_cast<const char*>(webp), sizeof(webp)); }
    Sprite image;
    std::wstring error;
    if (!readWebp(path, image, error)) { std::wcerr << error << L'\n'; return 1; }
    assert(image.width == 1 && image.height == 1);
    assert(!readPng(path, image, error));
    const auto png = path.parent_path() / L"spriteeditor-webp-test.png";
    assert(writePng(png, image, error));
    Sprite reopened;
    assert(readPng(png, reopened, error));
    assert(reopened.pixels == image.pixels);
    assert(!readWebp(png, reopened, error));
    std::filesystem::remove(path);
    std::filesystem::remove(png);
    CoUninitialize();
    std::cout << "WebP decoding passed\n";
}
