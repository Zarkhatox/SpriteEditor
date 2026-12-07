#pragma once

#include "sprite.hpp"

#include <windows.h>

#include <optional>

struct OutlineOptions {
    int thickness;
    Pixel color;
};

std::optional<OutlineOptions> chooseOutline(HINSTANCE instance, HWND owner, Pixel initialColor);
