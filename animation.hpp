#pragma once

#include "sprite.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct SpriteLayer {
    Editor editor;
    bool visible = true;
    unsigned label = 1;
    unsigned opacity = 100;
    std::wstring name;
    std::unordered_map<std::uint64_t, Geometry> geometries;
};

struct LayerResizeRecord {
    std::vector<unsigned> labels;
    std::vector<std::uint64_t> before;
    std::vector<std::uint64_t> after;
};
struct LayerSnapshot {
    Editor editor;
    std::vector<SpriteLayer> layers;
    std::size_t activeLayer = 0;
    std::vector<std::uint64_t> signature;
};
struct LayerMergeRecord { LayerSnapshot before, after; };
enum class ResizeHistoryResult { notResize, restored, blocked };

struct SpriteFrame {
    Editor editor;
    std::vector<SpriteLayer> layers = std::vector<SpriteLayer>(1);
    std::size_t activeLayer = 0;
    bool layersChanged = false;
    bool newFrame = false;
    unsigned opacity = 100;
    std::vector<LayerResizeRecord> resizeHistory;
    LayerResizeRecord pendingResize;
    std::vector<std::size_t> selectedLayers;
    std::size_t layerAnchor = 0;
    std::vector<LayerMergeRecord> mergeUndo, mergeRedo;
    bool mergeLayers(std::vector<std::size_t> indices);
    bool canRestoreMerge(bool undo) const;
    bool restoreMerge(bool undo);
    Editor& layerEditor(std::size_t index);
    const Editor& layerEditor(std::size_t index) const;
    void beginResize();
    void previewResize(int width, int height, Point offset = {});
    bool finishResize();
    void cancelResize();
    ResizeHistoryResult restoreResize(bool undo);
    void selectLayer(std::size_t index);
    void moveLayer(std::size_t from, std::size_t to);
    bool dirty() const;
    void markSaved();
    Sprite composite() const;
    Pixel compositeAt(Point point) const;
    Sprite thumbnail(int maxWidth, int maxHeight) const;
    std::filesystem::path path;
    std::optional<Selection> selection;
    std::unordered_map<std::uint64_t, std::optional<Selection>> selectionRevisions;
};

bool isAnimationFolder(const std::filesystem::path& path);
std::vector<std::filesystem::path> animationPaths(const std::filesystem::path& folder, std::wstring& error);
std::vector<SpriteFrame> readAnimation(const std::filesystem::path& folder, std::wstring& error);

bool readFrameLayers(SpriteFrame& frame, std::wstring& error);
bool writeFrameLayers(const SpriteFrame& frame, const std::filesystem::path& path, std::wstring& error);

// Stages removal in the document. Disk files are handled only when saving.
bool stageFrameRemoval(std::vector<SpriteFrame>& frames, std::vector<std::filesystem::path>& deletedPaths,
                       bool hasFolder, std::size_t& selectedIndex);

struct FrameRemovalRecord {
    SpriteFrame frame;
    std::size_t index = 0;
    bool changedBefore = false;
    std::vector<std::vector<std::uint64_t>> before, after;
};

struct FrameRemovalHistory {
    std::vector<FrameRemovalRecord> undoStack, redoStack;
    bool canUndo(const std::vector<SpriteFrame>& frames) const;
    bool canRedo(const std::vector<SpriteFrame>& frames) const;
    bool remove(std::vector<SpriteFrame>& frames, std::vector<std::filesystem::path>& pending,
                bool hasFolder, std::size_t& selected, bool& changed);
    bool undo(std::vector<SpriteFrame>& frames, std::vector<std::filesystem::path>& pending,
              bool hasFolder, std::size_t& selected, bool& changed);
    bool redo(std::vector<SpriteFrame>& frames, std::vector<std::filesystem::path>& pending,
              bool hasFolder, std::size_t& selected, bool& changed);
};
