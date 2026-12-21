#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>
#include <unordered_map>
#include <utility>

using Pixel = std::uint32_t;
constexpr int maxSpriteSize = 16384;
constexpr int maxBrushSize = 64;

struct Point {
    int x;
    int y;
};

using SelectionMask = std::vector<std::uint8_t>;

Point snapToGrid(Point point, int cellWidth, int cellHeight);
Point constrainLineDirection(Point start, Point end);
Point constrainLineToSprite(Point start, Point end, int width, int height);

struct Selection {
    int left;
    int top;
    int right;
    int bottom;
    bool ellipse;
    std::shared_ptr<const SelectionMask> mask{};

    bool contains(int x, int y) const;
    std::optional<Selection> clippedTo(int width, int height) const;
    std::optional<Selection> combinedWith(const Selection& area, bool subtract, int width, int height) const;
    Selection translated(Point offset) const;
    Selection reflected(int width, int height, bool horizontal, bool vertical) const;
};

Selection shapeBounds(Point start, Point end, bool ellipse, bool constrainCircle);

struct Sprite;
struct Geometry {
    std::vector<Point> vertices;
    Pixel color = 0xff000000;
    bool mirrorH = false, mirrorV = false;
};

Sprite rasterizeGeometry(int width, int height, const Geometry& geometry);

enum class BrushShape { round, square };

struct Brush {
    int size = 1;
    BrushShape shape = BrushShape::round;
    std::optional<Selection> custom{};

    Selection footprint(Point center) const;
};

enum class SelectionTransform { rotation, mirrorHorizontal, mirrorVertical };

struct Sprite {
    int width;
    int height;
    std::vector<Pixel> pixels;

    Sprite(int width = 32, int height = 32);
    bool contains(Point point) const;
    Pixel at(Point point) const;
};

// Selects the four-connected region whose pixels exactly match the clicked color.
std::optional<Selection> selectColorRegion(const Sprite& image, Point start);

struct SelectionPixels {
    Sprite image;
    Selection shape;
};

std::optional<SelectionPixels> copyPixels(const Sprite& image, const Selection& selection);

struct FloatingPaste {
    Sprite background;
    SelectionPixels pixels;
    Point origin;
    bool mirrorH = false, mirrorV = false;
};

std::optional<FloatingPaste> transformPaste(const FloatingPaste& paste, SelectionTransform transform, int degrees = 0);
std::optional<FloatingPaste> resizePaste(const FloatingPaste& paste, int width, int height, Point origin);

class Editor {
public:
    Editor();
    void reset(Sprite sprite);
    const Sprite& sprite() const { return image_; }

    void beginEdit();
    void beginStroke();
    bool finishEdit();
    void cancelEdit();
    bool undo();
    bool redo();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    std::optional<std::uint64_t> nextUndoRevision() const { return undo_.empty() ? std::nullopt : std::optional{undo_.back().revision}; }
    std::optional<std::uint64_t> nextRedoRevision() const { return redo_.empty() ? std::nullopt : std::optional{redo_.back().revision}; }
    bool dirty() const { return revision_ != savedRevision_; }
    std::uint64_t revision() const { return revision_; }
    void markSaved() { savedRevision_ = revision_; }

    bool line(Point from, Point to, Pixel color, const Selection* selection, Brush brush = {}, bool erase = false, bool mirrorH = false, bool mirrorV = false, std::optional<int> hueShift = {});
    void previewImage(const Sprite& image);
    void previewLine(Point from, Point to, Pixel color, const Selection* selection, Brush brush = {}, bool mirrorH = false, bool mirrorV = false);
    bool fill(Point start, Pixel color, const Selection* selection, bool mirrorH = false, bool mirrorV = false);
    bool replace(Point start, Pixel color, bool mirrorH = false, bool mirrorV = false);
    bool clear(const Selection& selection);
    void previewResize(int width, int height, Point offset = {});
    void previewPaste(const SelectionPixels& pixels, Point origin, bool mirrorH = false, bool mirrorV = false);
    void previewPasteOn(const Sprite& background, const SelectionPixels& pixels, Point origin, bool mirrorH = false, bool mirrorV = false);
    void moveSelection(const Selection& selection, Point offset, bool mirrorH = false, bool mirrorV = false);
    std::optional<Selection> transformSelection(const Selection& selection, SelectionTransform transform, int degrees = 0, bool mirrorH = false, bool mirrorV = false);
    void previewShape(const Selection& shape, bool filled, Pixel color, const Selection* selection, bool mirrorH = false, bool mirrorV = false);
    bool outline(int thickness, Pixel color);

private:
    struct State {
        std::vector<Pixel> pixels;
        int width;
        int height;
        std::uint64_t revision;
        std::vector<std::pair<std::size_t, Pixel>> changes{};
        bool sparse = false;
    };

    bool paint(Point point, Pixel color, const Selection* selection, bool erase = false, bool stroke = false, std::optional<int> hueShift = {});
    bool paintMirrored(Point point, Pixel color, const Selection* selection, bool erase, bool mirrorH, bool mirrorV, std::optional<int> hueShift = {});
    bool stamp(Point point, Pixel color, const Selection* selection, Brush brush, bool erase, bool mirrorH, bool mirrorV, std::optional<int> hueShift);
    bool restore(std::deque<State>& from, std::deque<State>& to);

    Sprite image_;
    std::vector<Pixel> beforeEdit_;
    std::unordered_map<std::size_t, Pixel> strokeBefore_;
    bool sparseStroke_ = false;
    int beforeWidth_ = 0;
    int beforeHeight_ = 0;
    std::deque<State> undo_;
    std::deque<State> redo_;
    std::uint64_t revision_ = 0;
    std::uint64_t nextRevision_ = 0;
    std::uint64_t savedRevision_ = 0;
};
