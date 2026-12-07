#pragma once

#include "sprite.hpp"

#include <windows.h>

#include <optional>

enum class ColorTarget { primary, secondary, outline, grid };

std::optional<Pixel> chooseSpriteColor(HINSTANCE instance, HWND owner, Pixel initial, ColorTarget target);
