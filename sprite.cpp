#include "sprite.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <utility>

Point snapToGrid(Point point, int cellWidth, int cellHeight) {
    const auto nearest = [](int coordinate, int spacing) {
        if (spacing <= 1) return coordinate;
        const auto magnitude = std::llabs(static_cast<long long>(coordinate));
        const auto rounded = ((magnitude + spacing / 2) / spacing) * spacing;
        return static_cast<int>(coordinate < 0 ? -rounded : rounded);
    };
    return {nearest(point.x, cellWidth), nearest(point.y, cellHeight)};
}

Point constrainLineDirection(Point start, Point end) {
    const int dx = end.x - start.x, dy = end.y - start.y;
    const int ax = std::abs(dx), ay = std::abs(dy);
    constexpr double diagonalThreshold = 0.414213562373095;
    if (ay <= ax * diagonalThreshold) return {end.x, start.y};
    if (ax <= ay * diagonalThreshold) return {start.x, end.y};
    const int length = (ax + ay + 1) / 2;
    return {start.x + (dx < 0 ? -length : length), start.y + (dy < 0 ? -length : length)};
}

Point constrainLineToSprite(Point start, Point end, int width, int height) {
    end = constrainLineDirection(start, end);
    const int dx = end.x - start.x, dy = end.y - start.y;
    int distance = std::max(std::abs(dx), std::abs(dy));
    if (dx > 0) distance = std::min(distance, width - 1 - start.x);
    if (dx < 0) distance = std::min(distance, start.x);
    if (dy > 0) distance = std::min(distance, height - 1 - start.y);
    if (dy < 0) distance = std::min(distance, start.y);
    return {start.x + (dx > 0 ? distance : dx < 0 ? -distance : 0),
            start.y + (dy > 0 ? distance : dy < 0 ? -distance : 0)};
}

std::optional<Selection> selectColorRegion(const Sprite& image, Point start) {
    if (!image.contains(start)) return {};
    const Pixel target = image.at(start);
    std::vector<std::uint8_t> visited(image.pixels.size());
    std::vector<Point> pending{start};
    visited[static_cast<std::size_t>(start.y) * image.width + start.x] = 1;
    int left = start.x, right = start.x, top = start.y, bottom = start.y;
    constexpr Point neighbors[]{{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto current = pending[i];
        for (const auto offset : neighbors) {
            const Point next{current.x + offset.x, current.y + offset.y};
            if (!image.contains(next)) continue;
            const auto index = static_cast<std::size_t>(next.y) * image.width + next.x;
            if (visited[index] || image.pixels[index] != target) continue;
            visited[index] = 1; pending.push_back(next);
            left = std::min(left, next.x); right = std::max(right, next.x);
            top = std::min(top, next.y); bottom = std::max(bottom, next.y);
        }
    }
    const int width = right - left + 1, height = bottom - top + 1;
    auto mask = std::make_shared<SelectionMask>(static_cast<std::size_t>(width) * height);
    for (const auto point : pending) (*mask)[static_cast<std::size_t>(point.y - top) * width + point.x - left] = 1;
    return Selection{left, top, right + 1, bottom + 1, false, std::move(mask)};
}

Selection shapeBounds(Point start, Point end, bool ellipse, bool constrainCircle) {
    if (ellipse && constrainCircle) {
        const int side = std::max(std::abs(end.x - start.x), std::abs(end.y - start.y));
        end.x = start.x + (end.x < start.x ? -side : side);
        end.y = start.y + (end.y < start.y ? -side : side);
    }
    return {std::min(start.x, end.x), std::min(start.y, end.y),
            std::max(start.x, end.x) + 1, std::max(start.y, end.y) + 1, ellipse};
}

bool Selection::contains(int x, int y) const {
    if (x < left || x >= right || y < top || y >= bottom) return false;
    if (mask) return (*mask)[static_cast<std::size_t>(y - top) * (right - left) + x - left] != 0;
    if (!ellipse) return true;

    const auto w = static_cast<std::int64_t>(right) - left;
    const auto h = static_cast<std::int64_t>(bottom) - top;
    if (w == 1 || h == 1) return true;
    const auto dx = 2LL * x + 1 - left - right;
    const auto dy = 2LL * y + 1 - top - bottom;
    if (w > 32768 || h > 32768) {
        const double nx = static_cast<double>(dx) / w;
        const double ny = static_cast<double>(dy) / h;
        return nx * nx + ny * ny <= 1.0;
    }
    return dx * dx * h * h + dy * dy * w * w <= w * w * h * h;
}

std::optional<Selection> Selection::clippedTo(int width, int height) const {
    Selection clipped{std::max(0, left), std::max(0, top), std::min(width, right), std::min(height, bottom), ellipse};
    if (clipped.left >= clipped.right || clipped.top >= clipped.bottom) return std::nullopt;
    if (clipped.left == left && clipped.top == top && clipped.right == right && clipped.bottom == bottom) return *this;
    if (!ellipse && !mask) return clipped;

    const int stride = clipped.right - clipped.left;
    auto pixels = std::make_shared<SelectionMask>(static_cast<std::size_t>(stride) * (clipped.bottom - clipped.top));
    bool any = false;
    for (int y = clipped.top; y < clipped.bottom; ++y) {
        for (int x = clipped.left; x < clipped.right; ++x) {
            if (!contains(x, y)) continue;
            (*pixels)[static_cast<std::size_t>(y - clipped.top) * stride + x - clipped.left] = 1;
            any = true;
        }
    }
    if (!any) return std::nullopt;
    clipped.mask = std::move(pixels);
    return clipped;
}

Selection Selection::translated(Point offset) const {
    return {left + offset.x, top + offset.y, right + offset.x, bottom + offset.y, ellipse, mask};
}

Selection Selection::reflected(int width, int height, bool horizontal, bool vertical) const {
    Selection result{horizontal ? width - right : left, vertical ? height - bottom : top,
                     horizontal ? width - left : right, vertical ? height - top : bottom, ellipse};
    if (mask && (horizontal || vertical)) {
        const int w = right - left, h = bottom - top;
        auto reflectedMask = std::make_shared<SelectionMask>(mask->size());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                (*reflectedMask)[static_cast<std::size_t>(y) * w + x] =
                    (*mask)[static_cast<std::size_t>(vertical ? h - 1 - y : y) * w + (horizontal ? w - 1 - x : x)];
        result.mask = std::move(reflectedMask);
    } else result.mask = mask;
    return result;
}

std::optional<Selection> Selection::combinedWith(const Selection& area, bool subtract, int width, int height) const {
    const int x0 = std::max(0, subtract ? left : std::min(left, area.left));
    const int y0 = std::max(0, subtract ? top : std::min(top, area.top));
    const int x1 = std::min(width, subtract ? right : std::max(right, area.right));
    const int y1 = std::min(height, subtract ? bottom : std::max(bottom, area.bottom));
    if (x0 >= x1 || y0 >= y1) return {};

    const int stride = x1 - x0;
    auto pixels = std::make_shared<SelectionMask>(static_cast<std::size_t>(stride) * (y1 - y0));
    Selection bounds{x1, y1, x0, y0, false};
    bool changed = left < 0 || top < 0 || right > width || bottom > height;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const bool before = contains(x, y);
            const bool after = subtract ? before && !area.contains(x, y) : before || area.contains(x, y);
            changed |= before != after;
            if (!after) continue;
            (*pixels)[static_cast<std::size_t>(y - y0) * stride + x - x0] = 1;
            bounds.left = std::min(bounds.left, x);
            bounds.top = std::min(bounds.top, y);
            bounds.right = std::max(bounds.right, x + 1);
            bounds.bottom = y + 1;
        }
    }
    if (bounds.left >= bounds.right) return {};
    if (!changed) return *this;
    const int trimmedWidth = bounds.right - bounds.left;
    for (int y = bounds.top; y < bounds.bottom; ++y) {
        const auto* source = pixels->data() + static_cast<std::size_t>(y - y0) * stride + bounds.left - x0;
        auto* destination = pixels->data() + static_cast<std::size_t>(y - bounds.top) * trimmedWidth;
        std::memmove(destination, source, trimmedWidth);
    }
    pixels->resize(static_cast<std::size_t>(trimmedWidth) * (bounds.bottom - bounds.top));
    bounds.mask = std::move(pixels);
    return bounds;
}

Selection Brush::footprint(Point center) const {
    if (custom) {
        return custom->translated({center.x - (custom->left + (custom->right - custom->left) / 2),
                                   center.y - (custom->top + (custom->bottom - custom->top) / 2)});
    }
    const int diameter = std::clamp(size, 1, maxBrushSize);
    const int left = center.x - diameter / 2;
    const int top = center.y - diameter / 2;
    return {left, top, left + diameter, top + diameter, shape == BrushShape::round};
}

Sprite::Sprite(int width, int height)
    : width(width), height(height), pixels(static_cast<std::size_t>(width) * height) {}

bool Sprite::contains(Point point) const {
    return point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
}

Pixel Sprite::at(Point point) const {
    return pixels[static_cast<std::size_t>(point.y) * width + point.x];
}

std::optional<SelectionPixels> copyPixels(const Sprite& source, const Selection& selection) {
    const auto clipped = selection.clippedTo(source.width, source.height);
    if (!clipped) return {};
    Sprite patch(clipped->right - clipped->left, clipped->bottom - clipped->top);
    for (int y = 0; y < patch.height; ++y) {
        for (int x = 0; x < patch.width; ++x) {
            const Point point{x + clipped->left, y + clipped->top};
            if (clipped->contains(point.x, point.y)) patch.pixels[static_cast<std::size_t>(y) * patch.width + x] = source.at(point);
        }
    }
    return SelectionPixels{std::move(patch), clipped->translated({-clipped->left, -clipped->top})};
}

Editor::Editor() = default;

void Editor::reset(Sprite sprite) {
    image_ = std::move(sprite);
    beforeEdit_.clear();
    strokeBefore_.clear(); sparseStroke_ = false;
    undo_.clear();
    redo_.clear();
    revision_ = ++nextRevision_;
    markSaved();
}

void Editor::beginEdit() {
    if (beforeEdit_.empty()) {
        beforeEdit_ = image_.pixels;
        beforeWidth_ = image_.width;
        beforeHeight_ = image_.height;
    }
}

void Editor::beginStroke() {
    if (image_.pixels.size() <= 4 * 1024 * 1024) { beginEdit(); return; }
    if (beforeEdit_.empty() && !sparseStroke_) {
        sparseStroke_ = true;
        strokeBefore_.clear();
    }
}

bool Editor::finishEdit() {
    if (sparseStroke_) {
        sparseStroke_ = false;
        State state{{}, image_.width, image_.height, revision_, {}, true};
        state.changes.reserve(strokeBefore_.size());
        for (const auto& [index, pixel] : strokeBefore_)
            if (image_.pixels[index] != pixel) state.changes.emplace_back(index, pixel);
        strokeBefore_.clear();
        if (state.changes.empty()) return false;
        redo_.clear(); undo_.push_back(std::move(state));
        while (undo_.size() > 64) undo_.pop_front();
        revision_ = ++nextRevision_;
        return true;
    }
    if (beforeEdit_.empty()) return false;
    if (beforeWidth_ == image_.width && beforeHeight_ == image_.height && beforeEdit_ == image_.pixels) {
        beforeEdit_.clear();
        return false;
    }

    redo_.clear();
    undo_.push_back({std::move(beforeEdit_), beforeWidth_, beforeHeight_, revision_});
    beforeEdit_.clear();
    revision_ = ++nextRevision_;
    constexpr std::size_t historyBudget = 32 * 1024 * 1024;
    const auto historyLimit = std::max<std::size_t>(1, std::min<std::size_t>(64, historyBudget / (image_.pixels.size() * sizeof(Pixel))));
    while (undo_.size() > historyLimit) undo_.pop_front();
    return true;
}

void Editor::cancelEdit() {
    if (sparseStroke_) {
        for (const auto& [index, pixel] : strokeBefore_) image_.pixels[index] = pixel;
        strokeBefore_.clear(); sparseStroke_ = false;
        return;
    }
    if (!beforeEdit_.empty()) {
        image_.pixels = std::move(beforeEdit_);
        image_.width = beforeWidth_;
        image_.height = beforeHeight_;
    }
    beforeEdit_.clear();
}

bool Editor::restore(std::deque<State>& from, std::deque<State>& to) {
    if (from.empty()) return false;
    if (from.back().sparse) {
        auto state = std::move(from.back()); from.pop_back();
        for (auto& [index, pixel] : state.changes) std::swap(image_.pixels[index], pixel);
        std::swap(revision_, state.revision);
        to.push_back(std::move(state));
        return true;
    }
    to.push_back({std::move(image_.pixels), image_.width, image_.height, revision_});
    image_.width = from.back().width;
    image_.height = from.back().height;
    image_.pixels = std::move(from.back().pixels);
    revision_ = from.back().revision;
    from.pop_back();
    return true;
}

bool Editor::undo() { return restore(undo_, redo_); }
bool Editor::redo() { return restore(redo_, undo_); }

namespace {
Pixel sourceOver(Pixel source, Pixel destination) {
    const unsigned sa = source >> 24;
    const unsigned da = destination >> 24;
    if (sa == 0) return destination;
    if (sa == 255 || da == 0) return source;
    const unsigned alpha = sa * 255 + da * (255 - sa);
    const auto channel = [&](int shift) {
        const unsigned s = (source >> shift) & 255;
        const unsigned d = (destination >> shift) & 255;
        return ((s * sa * 255 + d * da * (255 - sa) + alpha / 2) / alpha) << shift;
    };
    return ((alpha + 127) / 255 << 24) | channel(16) | channel(8) | channel(0);
}
}

// Rotate the existing pixel on the picker's hue spectrum while retaining alpha,
// saturation and value. Negative amounts move right on that spectrum.
static Pixel shiftHue(Pixel pixel, int degrees) {
    if (!(pixel >> 24) || !degrees) return pixel;
    const double r = ((pixel >> 16) & 255) / 255.0;
    const double g = ((pixel >> 8) & 255) / 255.0;
    const double b = (pixel & 255) / 255.0;
    const double high = std::max({r, g, b});
    const double range = high - std::min({r, g, b});
    if (range == 0) return pixel;
    double hue = high == r ? (g - b) / range : (high == g ? 2 + (b - r) / range : 4 + (r - g) / range);
    hue = std::fmod(hue - degrees / 60.0 + 12.0, 6.0);
    const double saturation = range / high;
    const auto channel = [&](double offset) {
        const double k = std::fmod(offset + hue, 6.0);
        const double value = high * (1 - saturation * std::clamp(std::min(k, 4 - k), 0.0, 1.0));
        return static_cast<Pixel>(std::lround(value * 255));
    };
    return (pixel & 0xff000000) | (channel(5) << 16) | (channel(3) << 8) | channel(1);
}

bool Editor::paint(Point point, Pixel color, const Selection* selection, bool erase, bool stroke, std::optional<int> hueShift) {
    if (selection && !selection->contains(point.x, point.y)) return false;
    const auto index = static_cast<std::size_t>(point.y) * image_.width + point.x;
    auto& pixel = image_.pixels[index];
    const auto saved = sparseStroke_ && stroke ? strokeBefore_.find(index) : strokeBefore_.end();
    const Pixel base = saved != strokeBefore_.end() ? saved->second : (stroke && !beforeEdit_.empty() ? beforeEdit_[index] : pixel);
    const Pixel result = erase ? 0 : (hueShift ? shiftHue(base, *hueShift) : sourceOver(color, base));
    if (pixel == result) return false;
    if (sparseStroke_ && stroke && saved == strokeBefore_.end()) strokeBefore_.emplace(index, pixel);
    pixel = result;
    return true;
}

bool Editor::paintMirrored(Point point, Pixel color, const Selection* selection, bool erase, bool mirrorH, bool mirrorV, std::optional<int> hueShift) {
    bool changed = paint(point, color, selection, erase, true, hueShift);
    if (mirrorH) changed |= paint({image_.width - 1 - point.x, point.y}, color, selection, erase, true, hueShift);
    if (mirrorV) changed |= paint({point.x, image_.height - 1 - point.y}, color, selection, erase, true, hueShift);
    if (mirrorH && mirrorV) changed |= paint({image_.width - 1 - point.x, image_.height - 1 - point.y}, color, selection, erase, true, hueShift);
    return changed;
}

bool Editor::stamp(Point point, Pixel color, const Selection* selection, Brush brush, bool erase, bool mirrorH, bool mirrorV, std::optional<int> hueShift) {
    const auto area = brush.footprint(point);
    bool changed = false;
    for (int y = std::max(0, area.top); y < std::min(image_.height, area.bottom); ++y) {
        for (int x = std::max(0, area.left); x < std::min(image_.width, area.right); ++x) {
            if (!area.contains(x, y)) continue;
            changed |= paintMirrored({x, y}, color, selection, erase, mirrorH, mirrorV, hueShift);
        }
    }
    return changed;
}

bool Editor::line(Point from, Point to, Pixel color, const Selection* selection, Brush brush, bool erase, bool mirrorH, bool mirrorV, std::optional<int> hueShift) {
    const int dx = std::abs(to.x - from.x);
    const int dy = -std::abs(to.y - from.y);
    const int sx = from.x < to.x ? 1 : -1;
    const int sy = from.y < to.y ? 1 : -1;
    int error = dx + dy;
    bool changed = false;
    for (;;) {
        changed |= stamp(from, color, selection, brush, erase, mirrorH, mirrorV, hueShift);
        if (from.x == to.x && from.y == to.y) break;
        const int doubled = 2 * error;
        if (doubled >= dy) { error += dy; from.x += sx; }
        if (doubled <= dx) { error += dx; from.y += sy; }
    }
    return changed;
}

void Editor::previewImage(const Sprite& image) {
    if (!beforeEdit_.empty() && image.width == image_.width && image.height == image_.height)
        image_.pixels = image.pixels;
}

Sprite rasterizeGeometry(int width, int height, const Geometry& geometry) {
    Sprite result(width, height);
    if (geometry.vertices.size() < 3) return result;
    auto plot = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        auto put = [&](int px, int py) { result.pixels[static_cast<std::size_t>(py) * width + px] = geometry.color; };
        put(x, y);
        if (geometry.mirrorH) put(width - 1 - x, y);
        if (geometry.mirrorV) put(x, height - 1 - y);
        if (geometry.mirrorH && geometry.mirrorV) put(width - 1 - x, height - 1 - y);
    };
    int minY = height - 1, maxY = 0;
    for (auto p : geometry.vertices) { minY = std::min(minY, p.y); maxY = std::max(maxY, p.y); }
    for (int y = std::max(0, minY); y <= std::min(height - 1, maxY); ++y) {
        std::vector<double> crossings;
        for (std::size_t i = 0; i < geometry.vertices.size(); ++i) {
            auto a = geometry.vertices[i], b = geometry.vertices[(i + 1) % geometry.vertices.size()];
            if ((a.y <= y && b.y > y) || (b.y <= y && a.y > y))
                crossings.push_back(a.x + (static_cast<double>(y) - a.y) * (b.x - a.x) / (b.y - a.y));
        }
        std::sort(crossings.begin(), crossings.end());
        for (std::size_t i = 1; i < crossings.size(); i += 2)
            for (int x = std::max(0, static_cast<int>(std::ceil(crossings[i - 1]))); x <= std::min(width - 1, static_cast<int>(std::floor(crossings[i]))); ++x) plot(x, y);
    }
    for (std::size_t i = 0; i < geometry.vertices.size(); ++i) {
        auto a = geometry.vertices[i], b = geometry.vertices[(i + 1) % geometry.vertices.size()];
        int dx = std::abs(b.x-a.x), dy = -std::abs(b.y-a.y), sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1, error = dx + dy;
        for (;;) { plot(a.x, a.y); if (a.x == b.x && a.y == b.y) break; int twice = 2 * error; if (twice >= dy) { error += dy; a.x += sx; } if (twice <= dx) { error += dx; a.y += sy; } }
    }
    return result;
}

void Editor::previewLine(Point from, Point to, Pixel color, const Selection* selection, Brush brush, bool mirrorH, bool mirrorV) {
    if (beforeEdit_.empty()) return;
    image_.pixels = beforeEdit_;
    line(from, to, color, selection, brush, false, mirrorH, mirrorV);
}

bool Editor::fill(Point start, Pixel color, const Selection* selection, bool mirrorH, bool mirrorV) {
    if (selection && !selection->contains(start.x, start.y)) return false;
    const Pixel target = image_.at(start);
    if (!mirrorH && !mirrorV && sourceOver(color, target) == target) return false;
    constexpr Point neighbors[] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    std::vector<Point> pending{start};
    std::vector<std::uint8_t> visited(image_.pixels.size());
    visited[static_cast<std::size_t>(start.y) * image_.width + start.x] = 1;
    bool changed = false;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const Point current = pending[i];
        for (const Point offset : neighbors) {
            const Point next{current.x + offset.x, current.y + offset.y};
            if (!image_.contains(next) || (selection && !selection->contains(next.x, next.y))) continue;
            const auto index = static_cast<std::size_t>(next.y) * image_.width + next.x;
            if (visited[index] || image_.at(next) != target) continue;
            visited[index] = 1;
            pending.push_back(next);
        }
    }
    for (const Point point : pending) changed |= paintMirrored(point, color, selection, false, mirrorH, mirrorV);
    return changed;
}

bool Editor::replace(Point start, Pixel color, bool mirrorH, bool mirrorV) {
    const Pixel target = image_.at(start);
    if (!mirrorH && !mirrorV) {
        const Pixel result = sourceOver(color, target);
        if (target == result) return false;
        std::replace(image_.pixels.begin(), image_.pixels.end(), target, result);
        return true;
    }
    std::vector<std::uint8_t> matches(image_.pixels.size());
    for (std::size_t i = 0; i < matches.size(); ++i) matches[i] = image_.pixels[i] == target;
    bool changed = false;
    for (int y = 0; y < image_.height; ++y)
        for (int x = 0; x < image_.width; ++x)
            if (matches[static_cast<std::size_t>(y) * image_.width + x])
                changed |= paintMirrored({x, y}, color, nullptr, false, mirrorH, mirrorV);
    return changed;
}

bool Editor::clear(const Selection& selection) {
    bool changed = false;
    for (int y = std::max(0, selection.top); y < std::min(image_.height, selection.bottom); ++y) {
        for (int x = std::max(0, selection.left); x < std::min(image_.width, selection.right); ++x) {
            changed |= paint({x, y}, 0, &selection, true);
        }
    }
    return changed;
}

void Editor::previewResize(int width, int height, Point offset) {
    if (beforeEdit_.empty() || width < 1 || height < 1 || width > maxSpriteSize || height > maxSpriteSize) return;
    Sprite resized(width, height);
    for (int y = std::max(0, -offset.y); y < std::min(beforeHeight_, height - offset.y); ++y) {
        for (int x = std::max(0, -offset.x); x < std::min(beforeWidth_, width - offset.x); ++x) {
            resized.pixels[static_cast<std::size_t>(y + offset.y) * width + x + offset.x] =
                beforeEdit_[static_cast<std::size_t>(y) * beforeWidth_ + x];
        }
    }
    image_ = std::move(resized);
}

void Editor::previewPaste(const SelectionPixels& pixels, Point origin, bool mirrorH, bool mirrorV) {
    if (beforeEdit_.empty()) return;
    Sprite background(image_.width, image_.height);
    background.pixels = beforeEdit_;
    previewPasteOn(background, pixels, origin, mirrorH, mirrorV);
}

void Editor::previewPasteOn(const Sprite& background, const SelectionPixels& pixels, Point origin, bool mirrorH, bool mirrorV) {
    if (beforeEdit_.empty() || background.width != image_.width || background.height != image_.height) return;
    image_.pixels = background.pixels;
    const auto& patch = pixels.image;
    std::vector<std::uint8_t> visited;
    if (mirrorH || mirrorV) visited.resize(image_.pixels.size());
    for (int copy = 0; copy < 4; ++copy) {
        if (((copy & 1) && !mirrorH) || ((copy & 2) && !mirrorV)) continue;
        for (int y = 0; y < patch.height; ++y) {
            for (int x = 0; x < patch.width; ++x) {
                const auto pixel = patch.at({x, y});
                if (!(pixel >> 24) || !pixels.shape.contains(x, y)) continue;
                Point p{x + origin.x, y + origin.y};
                if (copy & 1) p.x = image_.width - 1 - p.x;
                if (copy & 2) p.y = image_.height - 1 - p.y;
                if (!image_.contains(p)) continue;
                const auto index = static_cast<std::size_t>(p.y) * image_.width + p.x;
                if (!visited.empty() && std::exchange(visited[index], 1)) continue;
                paint(p, pixel, nullptr);
            }
        }
    }
}

void Editor::moveSelection(const Selection& selection, Point offset, bool mirrorH, bool mirrorV) {
    if (beforeEdit_.empty()) return;
    image_.pixels = beforeEdit_;
    if (offset.x == 0 && offset.y == 0) return;

    for (int copy = 0; copy < 4; ++copy) {
        if (((copy & 1) && !mirrorH) || ((copy & 2) && !mirrorV)) continue;
        clear(selection.reflected(image_.width, image_.height, copy & 1, copy & 2));
    }
    std::vector<std::uint8_t> visited;
    if (mirrorH || mirrorV) visited.resize(image_.pixels.size());
    for (int copy = 0; copy < 4; ++copy) {
        if (((copy & 1) && !mirrorH) || ((copy & 2) && !mirrorV)) continue;
        const auto area = selection.reflected(image_.width, image_.height, copy & 1, copy & 2);
        const Point delta{(copy & 1) ? -offset.x : offset.x, (copy & 2) ? -offset.y : offset.y};
        for (int y = std::max(0, area.top); y < std::min(image_.height, area.bottom); ++y) {
            for (int x = std::max(0, area.left); x < std::min(image_.width, area.right); ++x) {
                if (!area.contains(x, y)) continue;
                const Point dest{x + delta.x, y + delta.y};
                if (!image_.contains(dest)) continue;
                const auto index = static_cast<std::size_t>(dest.y) * image_.width + dest.x;
                if (!visited.empty() && std::exchange(visited[index], 1)) continue;
                const auto pixel = beforeEdit_[static_cast<std::size_t>(y) * image_.width + x];
                if (pixel >> 24) paint(dest, pixel, nullptr);
            }
        }
    }
}

std::optional<Selection> Editor::transformSelection(const Selection& selection, SelectionTransform transform, int degrees, bool mirrorH, bool mirrorV) {
    if (beforeEdit_.empty()) return {};
    image_.pixels = beforeEdit_;
    const int angle = ((degrees % 360) + 360) % 360;
    if (transform == SelectionTransform::rotation && angle == 0) return selection;

    const int sourceWidth = selection.right - selection.left;
    const int sourceHeight = selection.bottom - selection.top;
    const int left = std::max(selection.left, 0);
    const int top = std::max(selection.top, 0);
    const int right = std::min(selection.right, image_.width);
    const int bottom = std::min(selection.bottom, image_.height);
    if (left >= right || top >= bottom) return {};

    double cosine = 1;
    double sine = 0;
    if (transform == SelectionTransform::rotation) {
        if (angle % 90 == 0) {
            constexpr double axisCosine[] = {1, 0, -1, 0};
            constexpr double axisSine[] = {0, 1, 0, -1};
            cosine = axisCosine[angle / 90];
            sine = axisSine[angle / 90];
        } else {
            const double radians = angle * std::numbers::pi / 180;
            cosine = std::cos(radians);
            sine = std::sin(radians);
        }
    }

    const auto extent = [](double size) { return static_cast<int>(std::ceil(size - 1e-9)); };
    const int destWidth = extent(sourceWidth * std::abs(cosine) + sourceHeight * std::abs(sine));
    const int destHeight = extent(sourceWidth * std::abs(sine) + sourceHeight * std::abs(cosine));
    const int destLeft = selection.left + (sourceWidth - destWidth) / 2;
    const int destTop = selection.top + (sourceHeight - destHeight) / 2;
    const Selection bounds{std::max(0, destLeft), std::max(0, destTop),
                           std::min(image_.width, destLeft + destWidth), std::min(image_.height, destTop + destHeight), false};
    for (int copy = 0; copy < 4; ++copy) {
        if (((copy & 1) && !mirrorH) || ((copy & 2) && !mirrorV)) continue;
        clear(selection.reflected(image_.width, image_.height, copy & 1, copy & 2));
    }
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom) return {};

    const int clippedWidth = bounds.right - bounds.left;
    auto mask = std::make_shared<SelectionMask>(static_cast<std::size_t>(clippedWidth) * (bounds.bottom - bounds.top));
    bool any = false;
    std::vector<std::uint8_t> visited;
    if (mirrorH || mirrorV) visited.resize(image_.pixels.size());
    for (int y = bounds.top; y < bounds.bottom; ++y) {
        for (int x = bounds.left; x < bounds.right; ++x) {
            double dx = x - destLeft + 0.5 - destWidth / 2.0;
            double dy = y - destTop + 0.5 - destHeight / 2.0;
            if (transform == SelectionTransform::mirrorHorizontal) dx = -dx;
            if (transform == SelectionTransform::mirrorVertical) dy = -dy;
            const int sx = selection.left + static_cast<int>(std::floor(cosine * dx + sine * dy + sourceWidth / 2.0));
            const int sy = selection.top + static_cast<int>(std::floor(-sine * dx + cosine * dy + sourceHeight / 2.0));
            if (sx < left || sx >= right || sy < top || sy >= bottom || !selection.contains(sx, sy)) continue;
            (*mask)[static_cast<std::size_t>(y - bounds.top) * clippedWidth + x - bounds.left] = 1;
            any = true;
            for (int copy = 0; copy < 4; ++copy) {
                if (((copy & 1) && !mirrorH) || ((copy & 2) && !mirrorV)) continue;
                const Point source{(copy & 1) ? image_.width - 1 - sx : sx, (copy & 2) ? image_.height - 1 - sy : sy};
                const Point dest{(copy & 1) ? image_.width - 1 - x : x, (copy & 2) ? image_.height - 1 - y : y};
                const auto index = static_cast<std::size_t>(dest.y) * image_.width + dest.x;
                if (!visited.empty() && std::exchange(visited[index], 1)) continue;
                const auto pixel = beforeEdit_[static_cast<std::size_t>(source.y) * image_.width + source.x];
                if (pixel >> 24) paint(dest, pixel, nullptr);
            }
        }
    }
    if (!any) return {};
    return Selection{bounds.left, bounds.top, bounds.right, bounds.bottom, false, std::move(mask)};
}

std::optional<FloatingPaste> transformPaste(const FloatingPaste& paste, SelectionTransform transform, int degrees) {
    Editor isolated;
    isolated.reset(Sprite(paste.background.width, paste.background.height));
    isolated.beginEdit();
    isolated.previewPaste(paste.pixels, paste.origin);
    isolated.finishEdit();
    isolated.beginEdit();
    const auto shape = paste.pixels.shape.translated(paste.origin);
    const auto transformed = isolated.transformSelection(shape, transform, degrees);
    if (!transformed) return {};
    auto pixels = copyPixels(isolated.sprite(), *transformed);
    if (!pixels) return {};
    return FloatingPaste{paste.background, std::move(*pixels), {transformed->left, transformed->top}, paste.mirrorH, paste.mirrorV};
}

std::optional<FloatingPaste> resizePaste(const FloatingPaste& paste, int width, int height, Point origin) {
    if (width < 1 || height < 1 || width > maxSpriteSize || height > maxSpriteSize) return {};
    const auto& source = paste.pixels.image;
    Sprite resized(width, height);
    auto mask = std::make_shared<SelectionMask>(static_cast<std::size_t>(width) * height);
    bool any = false;
    for (int y = 0; y < height; ++y) {
        const int sy = static_cast<int>(static_cast<std::int64_t>(y) * source.height / height);
        for (int x = 0; x < width; ++x) {
            const int sx = static_cast<int>(static_cast<std::int64_t>(x) * source.width / width);
            if (!paste.pixels.shape.contains(sx, sy)) continue;
            const auto index = static_cast<std::size_t>(y) * width + x;
            (*mask)[index] = 1;
            resized.pixels[index] = source.at({sx, sy});
            any = true;
        }
    }
    if (!any) {
        // A very small result can otherwise miss every pixel of a sparse mask.
        for (int sy = 0; sy < source.height && !any; ++sy) for (int sx = 0; sx < source.width && !any; ++sx) {
            if (!paste.pixels.shape.contains(sx, sy)) continue;
            const int x = std::min(width - 1, static_cast<int>(static_cast<std::int64_t>(sx) * width / source.width));
            const int y = std::min(height - 1, static_cast<int>(static_cast<std::int64_t>(sy) * height / source.height));
            const auto index = static_cast<std::size_t>(y) * width + x;
            (*mask)[index] = 1;
            resized.pixels[index] = source.at({sx, sy});
            any = true;
        }
    }
    if (!any) return {};
    return FloatingPaste{paste.background, {std::move(resized), {0, 0, width, height, false, std::move(mask)}}, origin, paste.mirrorH, paste.mirrorV};
}

void Editor::previewShape(const Selection& shape, bool filled, Pixel color, const Selection* selection, bool mirrorH, bool mirrorV) {
    if (beforeEdit_.empty()) return;
    image_.pixels = beforeEdit_;
    for (int y = std::max(0, shape.top); y < std::min(image_.height, shape.bottom); ++y) {
        for (int x = std::max(0, shape.left); x < std::min(image_.width, shape.right); ++x) {
            if (!shape.contains(x, y)) continue;
            if (filled || !shape.contains(x - 1, y) || !shape.contains(x + 1, y) ||
                          !shape.contains(x, y - 1) || !shape.contains(x, y + 1)) {
                paintMirrored({x, y}, color, selection, false, mirrorH, mirrorV);
            }
        }
    }
}

bool Editor::outline(int thickness, Pixel color) {
    if (thickness < 1 || (color >> 24) == 0) return false;
    const int w = image_.width;
    const int h = image_.height;
    const int limit = std::min(thickness, w + h) + 1;
    std::vector<int> distance(image_.pixels.size(), limit);

    // Measure the nearest painted pixel in horizontal/vertical pixel steps.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto i = static_cast<std::size_t>(y) * w + x;
            if (image_.pixels[i] >> 24) {
                distance[i] = 0;
            } else {
                if (x > 0) distance[i] = std::min(distance[i], distance[i - 1] + 1);
                if (y > 0) distance[i] = std::min(distance[i], distance[i - w] + 1);
            }
        }
    }

    bool changed = false;
    for (int y = h - 1; y >= 0; --y) {
        for (int x = w - 1; x >= 0; --x) {
            const auto i = static_cast<std::size_t>(y) * w + x;
            if (distance[i] == 0) continue;
            if (x + 1 < w) distance[i] = std::min(distance[i], distance[i + 1] + 1);
            if (y + 1 < h) distance[i] = std::min(distance[i], distance[i + w] + 1);
            if (distance[i] < limit) {
                image_.pixels[i] = color;
                changed = true;
            }
        }
    }
    return changed;
}
