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
std::optional<PngThumbnail> readPngThumbnail(const std::filesystem::path& path, unsigned maxSide);
bool writePng(const std::filesystem::path& path, const Sprite& sprite, std::wstring& error, bool replaceExisting = true);
