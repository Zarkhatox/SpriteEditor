#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace canvas_view {
constexpr int minZoom = 10;
constexpr int maxZoom = 6400;
constexpr std::array zoomStops{10, 25, 50, 75, 100, 200, 300, 400, 600, 800, 1200, 1600, 2400, 3200, 4800, 6400};

inline int clampZoom(std::int64_t zoom) {
    return static_cast<int>(std::clamp<std::int64_t>(zoom, minZoom, maxZoom));
}

inline int stepZoom(int current, int steps, bool fine) {
    current = clampZoom(current);
    if (fine) return clampZoom(static_cast<std::int64_t>(current) + static_cast<std::int64_t>(steps) * 5);
    steps = std::clamp(steps, -static_cast<int>(zoomStops.size()), static_cast<int>(zoomStops.size()));
    while (steps > 0) {
        const auto next = std::upper_bound(zoomStops.begin(), zoomStops.end(), current);
        current = next == zoomStops.end() ? maxZoom : *next;
        --steps;
    }
    while (steps < 0) {
        const auto next = std::lower_bound(zoomStops.begin(), zoomStops.end(), current);
        current = next == zoomStops.begin() ? minZoom : *std::prev(next);
        ++steps;
    }
    return current;
}

inline int fitZoom(int canvasWidth, int canvasHeight, int spriteWidth, int spriteHeight) {
    const double percent = 79.0 * std::min(static_cast<double>(canvasWidth) / std::max(1, spriteWidth),
                                          static_cast<double>(canvasHeight) / std::max(1, spriteHeight));
    const auto next = std::upper_bound(zoomStops.begin(), zoomStops.end(), percent);
    return next == zoomStops.begin() ? minZoom : *std::prev(next);
}

struct PreviewSize { int width, height; double scale; };

inline PreviewSize fitPreview(int paneWidth, int paneHeight, int spriteWidth, int spriteHeight, int maxScale) {
    paneWidth = std::max(1, paneWidth); paneHeight = std::max(1, paneHeight);
    spriteWidth = std::max(1, spriteWidth); spriteHeight = std::max(1, spriteHeight);
    double scale = std::min({static_cast<double>(std::max(1, maxScale)),
                             static_cast<double>(paneWidth) / spriteWidth,
                             static_cast<double>(paneHeight) / spriteHeight});
    if (scale >= 1.0) scale = std::floor(scale);
    return {std::clamp(static_cast<int>(std::lround(spriteWidth * scale)), 1, paneWidth),
            std::clamp(static_cast<int>(std::lround(spriteHeight * scale)), 1, paneHeight), scale};
}

inline double easeInOut(double time) {
    const double t = std::clamp(time, 0.0, 1.0);
    return t * t * t * (t * (t * 6 - 15) + 10);
}

inline bool checkerLight(int x, int y) { return ((x + y) & 1) == 0; }
} // namespace canvas_view
