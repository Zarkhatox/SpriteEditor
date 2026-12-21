#include "../png.hpp"
#include <windows.h>
#include <objbase.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    namespace fs = std::filesystem;
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    assert(imageReaderForPath(L"sprite.jpeg") == readJpeg);
    assert(imageReaderForPath(L"sprite.JpEg") == readJpeg);
    assert(imageReaderForPath(L"sprite.JPG") == readJpeg);
    assert(imageReaderForPath(L"sprite.PNG") == readPng);
    assert(imageReaderForPath(L"sprite.WeBp") == readWebp);
    assert(!imageReaderForPath(L"sprite.jpeg.txt"));

    // Baseline JPEG, 2 x 1 pixels of middle gray.
    const unsigned char jpeg[] = {
        0xff, 0xd8,
        0xff, 0xdb, 0, 67, 0,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0xff, 0xc0, 0, 11, 8, 0, 1, 0, 2, 1, 1, 0x11, 0,
        0xff, 0xc4, 0, 38,
        0x00, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0x10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0xff, 0xda, 0, 8, 1, 1, 0, 0, 63, 0, 0x3f, 0xff, 0xd9
    };
    const auto root = fs::temp_directory_path() / (L"sprite-jpeg-test-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directory(root);
    const auto path = root / L"héros.jpeg";
    { std::ofstream file(path, std::ios::binary); file.write(reinterpret_cast<const char*>(jpeg), sizeof(jpeg)); }
    Sprite image;
    std::wstring error;
    const auto reader = imageReaderForPath(path);
    assert(reader && reader(path, image, error));
    assert(image.width == 2 && image.height == 1);
    assert(image.pixels[0] == 0xff808080 && image.pixels[1] == 0xff808080);
    assert(!readPng(path, image, error));

    const auto png = root / L"héros.png";
    assert(writePng(png, image, error));
    Sprite reopened;
    assert(readPng(png, reopened, error));
    assert(reopened.pixels == image.pixels);
    const auto invalid = root / L"invalid.jpg";
    fs::rename(png, invalid);
    reopened.pixels[0] = 0xff123456;
    assert(!readJpeg(invalid, reopened, error));
    assert(error == L"Ce fichier n’est pas une image JPEG.");
    assert(reopened.pixels[0] == 0xff123456);
    fs::remove(invalid);
    fs::remove(path);
    fs::remove(root);
    CoUninitialize();
    std::cout << "JPEG import and PNG roundtrip passed\n";
}
