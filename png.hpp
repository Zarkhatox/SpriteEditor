#pragma once

#include "sprite.hpp"

#include <filesystem>
#include <optional>
#include <string>

struct PngThumbnail {
    Sprite image;
    unsigned width;
    unsigned height;
};

bool readPng(const std::filesystem::path& path, Sprite& sprite, std::wstring& error);
bool readJpeg(const std::filesystem::path& path, Sprite& sprite, std::wstring& error);
bool readWebp(const std::filesystem::path& path, Sprite& sprite, std::wstring& error);
using ImageReader = bool (*)(const std::filesystem::path&, Sprite&, std::wstring&);
ImageReader imageReaderForPath(const std::filesystem::path& path);
std::optional<PngThumbnail> readPngThumbnail(const std::filesystem::path& path, unsigned maxSide);
bool writePng(const std::filesystem::path& path, const Sprite& sprite, std::wstring& error, bool replaceExisting = true);
