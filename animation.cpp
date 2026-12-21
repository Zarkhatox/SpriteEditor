#include "animation.hpp"
#include "png.hpp"

#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <utility>
#include <fstream>
#include <iomanip>
#include <cwctype>

namespace fs = std::filesystem;

bool isAnimationFolder(const fs::path& path) {
    auto name = path.filename();
    if (name.empty()) name = path.parent_path().filename();
    return name.native().size() >= 4 && _wcsnicmp(name.c_str(), L"spr_", 4) == 0;
}

std::vector<fs::path> animationPaths(const fs::path& folder, std::wstring& error) {
    error.clear();
    std::vector<fs::path> paths;
    std::error_code status;
    for (fs::directory_iterator item(folder, status), end; !status && item != end; item.increment(status)) {
        const auto& path = item->path();
        if (_wcsicmp(path.extension().c_str(), L".png") != 0) continue;
        const auto stem = path.stem().native();
        if (stem.empty() || !std::all_of(stem.begin(), stem.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; })) continue;
        if (item->is_regular_file(status)) paths.push_back(path);
        if (status) break;
    }
    if (status) {
        error = L"Impossible de lire le dossier de l’animation.";
        return {};
    }
    std::sort(paths.begin(), paths.end(), [](const fs::path& a, const fs::path& b) {
        const auto left = a.filename();
        const auto right = b.filename();
        const int order = StrCmpLogicalW(left.c_str(), right.c_str());
        return order == 0 ? left.native() < right.native() : order < 0;
    });
    return paths;
}

std::vector<SpriteFrame> readAnimation(const fs::path& folder, std::wstring& error) {
    auto paths = animationPaths(folder, error);
    if (paths.empty()) {
        if (error.empty()) error = L"Ce dossier ne contient aucun PNG numéroté (0.png, 1.png, …).";
        return {};
    }
    std::vector<SpriteFrame> frames;
    frames.reserve(paths.size());
    for (auto& path : paths) {
        Sprite sprite;
        if (!readPng(path, sprite, error)) {
            error = path.filename().native() + L"\n" + error;
            return {};
        }
        auto& frame = frames.emplace_back();
        frame.editor.reset(std::move(sprite));
        frame.path = std::move(path);
        if (!readFrameLayers(frame, error)) return {};
    }
    return frames;
}


Editor& SpriteFrame::layerEditor(std::size_t index) {
    return index == activeLayer ? editor : layers[index].editor;
}
const Editor& SpriteFrame::layerEditor(std::size_t index) const {
    return index == activeLayer ? editor : layers[index].editor;
}
void SpriteFrame::beginResize() {
    pendingResize = {};
    for (std::size_t i = 0; i < layers.size(); ++i) {
        pendingResize.labels.push_back(layers[i].label);
        pendingResize.before.push_back(layerEditor(i).revision());
        layerEditor(i).beginEdit();
    }
}
void SpriteFrame::previewResize(int width, int height, Point offset) {
    for (std::size_t i = 0; i < layers.size(); ++i) layerEditor(i).previewResize(width, height, offset);
}
bool SpriteFrame::finishResize() {
    bool changed = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        changed |= layerEditor(i).finishEdit();
        pendingResize.after.push_back(layerEditor(i).revision());
    }
    if (changed && layers.size() > 1) {
        resizeHistory.push_back(std::move(pendingResize));
        if (resizeHistory.size() > 64) resizeHistory.erase(resizeHistory.begin());
    }
    pendingResize = {};
    return changed;
}
void SpriteFrame::cancelResize() {
    for (std::size_t i = 0; i < layers.size(); ++i) layerEditor(i).cancelEdit();
    pendingResize = {};
}
ResizeHistoryResult SpriteFrame::restoreResize(bool undo) {
    for (auto it = resizeHistory.rbegin(); it != resizeHistory.rend(); ++it) {
        const auto& from = undo ? it->after : it->before;
        const auto& to = undo ? it->before : it->after;
        auto active = std::find(it->labels.begin(), it->labels.end(), layers[activeLayer].label);
        if (active == it->labels.end()) continue;
        const auto activeIndex = static_cast<std::size_t>(active - it->labels.begin());
        if (editor.revision() != from[activeIndex] ||
            (undo ? editor.nextUndoRevision() : editor.nextRedoRevision()) != to[activeIndex]) continue;
        if (layers.size() != it->labels.size()) return ResizeHistoryResult::blocked;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            auto label = std::find(it->labels.begin(), it->labels.end(), layers[i].label);
            if (label == it->labels.end()) return ResizeHistoryResult::blocked;
            const auto index = static_cast<std::size_t>(label - it->labels.begin());
            const auto& item = layerEditor(i);
            if (item.revision() != from[index] || (undo ? item.nextUndoRevision() : item.nextRedoRevision()) != to[index])
                return ResizeHistoryResult::blocked;
        }
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (undo) layerEditor(i).undo(); else layerEditor(i).redo();
        }
        return ResizeHistoryResult::restored;
    }
    return ResizeHistoryResult::notResize;
}

void SpriteFrame::selectLayer(std::size_t index) {
    if (index >= layers.size() || index == activeLayer) return;
    std::swap(editor, layers[activeLayer].editor);
    activeLayer = index;
    std::swap(editor, layers[activeLayer].editor);
    selection.reset();
    selectionRevisions.clear();
}

void SpriteFrame::moveLayer(std::size_t from, std::size_t to) {
    if (from >= layers.size() || to >= layers.size() || from == to) return;
    std::swap(editor, layers[activeLayer].editor);
    auto moved = std::move(layers[from]);
    layers.erase(layers.begin() + from);
    layers.insert(layers.begin() + to, std::move(moved));
    if (activeLayer == from) activeLayer = to;
    else if (from < activeLayer && to >= activeLayer) --activeLayer;
    else if (from > activeLayer && to <= activeLayer) ++activeLayer;
    std::swap(editor, layers[activeLayer].editor);
    layersChanged = true;
}

static std::vector<std::uint64_t> layerSignature(const SpriteFrame& frame) {
    std::vector<std::uint64_t> signature{frame.opacity, frame.layers.size()};
    for (std::size_t i = 0; i < frame.layers.size(); ++i) {
        const auto& layer = frame.layers[i];
        signature.insert(signature.end(), {layer.label, layer.opacity, layer.visible, layer.name.size()});
        for (auto ch : layer.name) signature.push_back(static_cast<std::uint64_t>(ch));
        signature.push_back(frame.layerEditor(i).revision());
    }
    return signature;
}
static LayerSnapshot layerSnapshot(const SpriteFrame& frame) {
    LayerSnapshot state;
    state.editor = frame.editor; state.layers = frame.layers; state.activeLayer = frame.activeLayer;
    state.signature = layerSignature(frame);
    return state;
}

bool SpriteFrame::mergeLayers(std::vector<std::size_t> indices) {
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    if (indices.size() < 2 || indices.back() >= layers.size()) return false;
    LayerMergeRecord record; record.before = layerSnapshot(*this);
    SpriteFrame selected;
    selected.layers.clear(); selected.opacity = 100;
    for (const auto i : indices) {
        auto layer = layers[i]; layer.editor = layerEditor(i);
        selected.layers.push_back(std::move(layer));
    }
    selected.editor = selected.layers[0].editor;
    auto image = selected.composite();
    const auto target = indices.front();
    std::swap(editor, layers[activeLayer].editor);
    SpriteLayer merged = layers[target];
    merged.geometries.clear();
    merged.visible = true; merged.opacity = 100; merged.editor.reset(std::move(image));
    for (auto it = indices.rbegin(); it != indices.rend(); ++it) layers.erase(layers.begin() + *it);
    layers.insert(layers.begin() + target, std::move(merged));
    activeLayer = target;
    std::swap(editor, layers[activeLayer].editor);
    selectedLayers.clear(); layerAnchor = target;
    selection.reset(); selectionRevisions.clear(); layersChanged = true;
    record.after = layerSnapshot(*this);
    mergeUndo.push_back(std::move(record));
    if (mergeUndo.size() > 16) mergeUndo.erase(mergeUndo.begin());
    mergeRedo.clear();
    return true;
}

bool SpriteFrame::canRestoreMerge(bool undo) const {
    const auto& stack = undo ? mergeUndo : mergeRedo;
    return !stack.empty() && layerSignature(*this) == (undo ? stack.back().after.signature : stack.back().before.signature);
}

bool SpriteFrame::restoreMerge(bool undo) {
    if (!canRestoreMerge(undo)) return false;
    auto& from = undo ? mergeUndo : mergeRedo;
    auto& to = undo ? mergeRedo : mergeUndo;
    auto record = std::move(from.back()); from.pop_back();
    const auto& state = undo ? record.before : record.after;
    editor = state.editor; layers = state.layers; activeLayer = state.activeLayer;
    selectedLayers.clear(); layerAnchor = activeLayer;
    selection.reset(); selectionRevisions.clear(); layersChanged = true;
    to.push_back(std::move(record));
    return true;
}

bool SpriteFrame::dirty() const {
    if (layersChanged || editor.dirty()) return true;
    for (std::size_t i = 0; i < layers.size(); ++i)
        if (i != activeLayer && layers[i].editor.dirty()) return true;
    return false;
}

void SpriteFrame::markSaved() {
    editor.markSaved();
    for (auto& layer : layers) layer.editor.markSaved();
    layersChanged = false;
}

Pixel SpriteFrame::compositeAt(Point point) const {
    Pixel dst = 0;
    const auto& base = editor.sprite();
    if (!base.contains(point)) return dst;
    if (layers.size() == 1 && layers[0].visible && layers[0].opacity == 100 && opacity == 100) {
        const Pixel pixel = base.at(point);
        return pixel >> 24 ? pixel : 0;
    }
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (!layers[i].visible) continue;
        const auto& source = layerEditor(i).sprite();
        if (source.width != base.width || source.height != base.height) continue;
        const Pixel src = source.at(point);
        const unsigned sa = ((src >> 24) * layers[i].opacity + 50) / 100, da = dst >> 24;
        const unsigned alpha = sa * 255 + da * (255 - sa);
        if (!alpha) { dst = 0; continue; }
        const auto channel = [&](int shift) {
            const unsigned a = (src >> shift) & 255, b = (dst >> shift) & 255;
            return ((a * sa * 255 + b * da * (255 - sa) + alpha / 2) / alpha) << shift;
        };
        dst = ((alpha + 127) / 255 << 24) | channel(16) | channel(8) | channel(0);
    }
    if (opacity != 100) {
        const unsigned alpha = ((dst >> 24) * opacity + 50) / 100;
        dst = alpha ? (dst & 0x00ffffff) | (alpha << 24) : 0;
    }
    return dst;
}

Sprite SpriteFrame::thumbnail(int maxWidth, int maxHeight) const {
    const auto& base = editor.sprite();
    const double scale = std::min({1.0, static_cast<double>(std::max(1, maxWidth)) / base.width,
                                   static_cast<double>(std::max(1, maxHeight)) / base.height});
    const int w = std::max(1, static_cast<int>(base.width * scale));
    const int h = std::max(1, static_cast<int>(base.height * scale));
    Sprite result(w, h);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
        result.pixels[static_cast<std::size_t>(y) * w + x] =
            compositeAt({static_cast<int>(static_cast<std::int64_t>(x) * base.width / w),
                         static_cast<int>(static_cast<std::int64_t>(y) * base.height / h)});
    return result;
}

Sprite SpriteFrame::composite() const {
    const auto& base = editor.sprite();
    Sprite result(base.width, base.height);
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (!layers[i].visible) continue;
        const auto& source = i == activeLayer ? editor.sprite() : layers[i].editor.sprite();
        if (source.width != result.width || source.height != result.height) continue;
        for (std::size_t n = 0; n < result.pixels.size(); ++n) {
            const Pixel src = source.pixels[n], dst = result.pixels[n];
            const unsigned sa = ((src >> 24) * layers[i].opacity + 50) / 100, da = dst >> 24;
            const unsigned alpha = sa * 255 + da * (255 - sa);
            if (!alpha) { result.pixels[n] = 0; continue; }
            auto channel = [&](int shift) {
                const unsigned a = (src >> shift) & 255, b = (dst >> shift) & 255;
                return ((a * sa * 255 + b * da * (255 - sa) + alpha / 2) / alpha) << shift;
            };
            result.pixels[n] = ((alpha + 127) / 255 << 24) | channel(16) | channel(8) | channel(0);
        }
    }
    if (opacity != 100) {
        for (auto& pixel : result.pixels) {
            const unsigned alpha = ((pixel >> 24) * opacity + 50) / 100;
            pixel = alpha ? (pixel & 0x00ffffff) | (alpha << 24) : 0;
        }
    }
    return result;
}

static fs::path layerFolder(const fs::path& path) {
    return path.parent_path() / L".spriteeditor" / path.filename();
}

static bool encodeLayerName(const std::wstring& name, std::string& encoded) {
    encoded.clear();
    if (name.empty()) return true;
    if (name.size() > 128 || std::any_of(name.begin(), name.end(), [](wchar_t c) { return iswcntrl(c) != 0; })) return false;
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return false;
    encoded.resize(size);
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), encoded.data(), size, nullptr, nullptr) == size;
}

static bool decodeLayerName(const std::string& encoded, std::wstring& name) {
    name.clear();
    if (encoded.empty()) return true;
    if (encoded.size() > 512) return false;
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, encoded.data(), static_cast<int>(encoded.size()), nullptr, 0);
    if (size <= 0 || size > 128) return false;
    name.resize(size);
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, encoded.data(), static_cast<int>(encoded.size()), name.data(), size) != size) return false;
    return std::none_of(name.begin(), name.end(), [](wchar_t c) { return iswcntrl(c) != 0; });
}

bool readFrameLayers(SpriteFrame& frame, std::wstring& error) {
    const auto folder = layerFolder(frame.path);
    std::error_code ec;
    if (!fs::exists(folder, ec) && !ec) return true;
    std::ifstream manifest(folder / L"layers.txt");
    std::size_t count = 0;
    std::string version;
    unsigned frameOpacity = 100;
    if (!(manifest >> version)) {
        error = L"Impossible de lire les calques de " + frame.path.filename().native() + L"."; return false;
    }
    const bool version4 = version == "v4";
    const bool version3 = version == "v3" || version4;
    const bool version2 = version == "v2" || version3;
    if (version2) {
        if (!(manifest >> count >> frameOpacity) || frameOpacity > 100) count = 0;
    } else {
        try { std::size_t end = 0; count = std::stoul(version, &end); if (end != version.size()) count = 0; }
        catch (...) { count = 0; }
    }
    if (count == 0 || count > 5) {
        error = L"Impossible de lire les calques de " + frame.path.filename().native() + L"."; return false;
    }
    std::vector<SpriteLayer> layers(count);
    const auto flattened = frame.editor.sprite();
    for (std::size_t i = 0; i < count; ++i) {
        int visible = 0;
        unsigned opacity = 100, label = static_cast<unsigned>(i + 1);
        std::string encodedName;
        Sprite image;
        if (!(manifest >> visible) || (visible != 0 && visible != 1) ||
            (version2 && (!(manifest >> opacity >> label) || opacity > 100 || label == 0)) ||
            (version3 && (!(manifest >> std::quoted(encodedName)) || !decodeLayerName(encodedName, layers[i].name))) ||
            !readPng(folder / (std::to_wstring(i) + L".png"), image, error) ||
            image.width != flattened.width || image.height != flattened.height) {
            error = L"Calques incomplets ou incompatibles pour " + frame.path.filename().native() + L"."; return false;
        }
        layers[i].visible = visible != 0;
        layers[i].opacity = opacity; layers[i].label = label;
        layers[i].editor.reset(std::move(image));
        if (version4) {
            std::size_t countVertices = 0; unsigned color = 0; int mirrorH = 0, mirrorV = 0;
            if (!(manifest >> countVertices >> color >> mirrorH >> mirrorV) || countVertices > 4096 ||
                (countVertices != 0 && countVertices < 3) || (mirrorH != 0 && mirrorH != 1) || (mirrorV != 0 && mirrorV != 1)) {
                error = L"Géométrie de calque invalide."; return false;
            }
            Geometry geometry; geometry.color = color; geometry.mirrorH = mirrorH != 0; geometry.mirrorV = mirrorV != 0;
            for (std::size_t j = 0; j < countVertices; ++j) {
                Point point{};
                if (!(manifest >> point.x >> point.y) || !layers[i].editor.sprite().contains(point)) { error = L"Sommet de géométrie invalide."; return false; }
                geometry.vertices.push_back(point);
            }
            if (countVertices) {
                if (rasterizeGeometry(flattened.width, flattened.height, geometry).pixels != layers[i].editor.sprite().pixels) { error = L"Géométrie incompatible avec le calque."; return false; }
                layers[i].geometries.emplace(layers[i].editor.revision(), std::move(geometry));
            }
        }
    }
    frame.layers = std::move(layers);
    frame.opacity = frameOpacity;
    frame.activeLayer = 0;
    std::swap(frame.editor, frame.layers[0].editor);
    if (frame.composite().pixels != flattened.pixels) {
        error = L"Le PNG a été modifié hors de l’éditeur et ne correspond plus à ses calques : " + frame.path.filename().native() + L".";
        return false;
    }
    return true;
}

bool writeFrameLayers(const SpriteFrame& frame, const fs::path& path, std::wstring& error) {
    std::vector<std::string> names(frame.layers.size());
    for (std::size_t i = 0; i < frame.layers.size(); ++i) {
        if (!encodeLayerName(frame.layers[i].name, names[i])) { error = L"Nom de calque invalide."; return false; }
    }
    const auto folder = layerFolder(path);
    auto temp = folder; temp += L".tmp";
    auto backup = folder; backup += L".bak";
    std::error_code ec;
    if (fs::exists(temp, ec) || fs::exists(backup, ec)) {
        error = L"Un dossier temporaire de calques existe déjà. Vérifiez le dossier .spriteeditor."; return false;
    }
    fs::create_directories(temp, ec);
    if (ec) { error = L"Impossible de créer le dossier des calques."; return false; }
    std::ofstream manifest(temp / L"layers.txt");
    manifest << "v4 " << frame.layers.size() << ' ' << frame.opacity << '\n';
    for (std::size_t i = 0; i < frame.layers.size(); ++i) {
        manifest << (frame.layers[i].visible ? 1 : 0) << ' ' << frame.layers[i].opacity << ' ' << frame.layers[i].label << ' ' << std::quoted(names[i]) << '\n';
        const auto& editor = frame.layerEditor(i);
        const auto geometry = frame.layers[i].geometries.find(editor.revision());
        if (geometry == frame.layers[i].geometries.end()) manifest << "0 0 0 0\n";
        else {
            const auto& g = geometry->second;
            manifest << g.vertices.size() << ' ' << g.color << ' ' << g.mirrorH << ' ' << g.mirrorV;
            for (auto point : g.vertices) manifest << ' ' << point.x << ' ' << point.y;
            manifest << '\n';
        }
        const auto& image = i == frame.activeLayer ? frame.editor.sprite() : frame.layers[i].editor.sprite();
        if (!writePng(temp / (std::to_wstring(i) + L".png"), image, error)) {
            manifest.close(); fs::remove_all(temp, ec); return false;
        }
    }
    manifest.close();
    if (!manifest) { error = L"Impossible d’écrire les informations des calques."; fs::remove_all(temp, ec); return false; }
    const bool existed = fs::exists(folder, ec);
    if (!ec && existed) fs::rename(folder, backup, ec);
    if (ec) { error = L"Impossible de sauvegarder les anciens calques."; fs::remove_all(temp, ec); return false; }
    fs::rename(temp, folder, ec);
    if (ec) {
        std::error_code ignored;
        if (existed) fs::rename(backup, folder, ignored);
        fs::remove_all(temp, ignored);
        error = L"Impossible de remplacer les calques."; return false;
    }
    if (existed) fs::remove_all(backup, ec);
    return true;
}


bool stageFrameRemoval(std::vector<SpriteFrame>& frames, std::vector<fs::path>& deletedPaths,
                       bool hasFolder, std::size_t& selectedIndex) {
    if (frames.size() <= 1 || selectedIndex >= frames.size()) return false;
    const auto& frame = frames[selectedIndex];
    if (hasFolder && !frame.newFrame && !frame.path.empty()) deletedPaths.push_back(frame.path);
    frames.erase(frames.begin() + selectedIndex);
    selectedIndex = std::min(selectedIndex, frames.size() - 1);
    return true;
}


static std::vector<std::vector<std::uint64_t>> frameSignatures(const std::vector<SpriteFrame>& frames) {
    std::vector<std::vector<std::uint64_t>> result;
    for (const auto& frame : frames) {
        std::vector<std::uint64_t> state{frame.opacity, frame.layers.size(),
            static_cast<std::uint64_t>(frame.editor.sprite().width), static_cast<std::uint64_t>(frame.editor.sprite().height)};
        for (std::size_t i = 0; i < frame.layers.size(); ++i) {
            const auto& layer = frame.layers[i];
            state.push_back(layer.label); state.push_back(layer.opacity); state.push_back(layer.visible);
            state.push_back(layer.name.size());
            for (const wchar_t ch : layer.name) state.push_back(static_cast<std::uint64_t>(ch));
            state.push_back(i == frame.activeLayer ? frame.editor.revision() : layer.editor.revision());
        }
        result.push_back(std::move(state));
    }
    return result;
}

bool FrameRemovalHistory::canUndo(const std::vector<SpriteFrame>& frames) const {
    return !undoStack.empty() && undoStack.back().after == frameSignatures(frames);
}
bool FrameRemovalHistory::canRedo(const std::vector<SpriteFrame>& frames) const {
    return !redoStack.empty() && redoStack.back().before == frameSignatures(frames);
}
bool FrameRemovalHistory::remove(std::vector<SpriteFrame>& frames, std::vector<fs::path>& pending,
                                 bool hasFolder, std::size_t& selected, bool& changed) {
    if (frames.size() <= 1 || selected >= frames.size()) return false;
    FrameRemovalRecord record;
    record.before = frameSignatures(frames); record.changedBefore = changed; record.index = selected;
    record.frame = std::move(frames[selected]);
    if (hasFolder && !record.frame.newFrame && !record.frame.path.empty()) pending.push_back(record.frame.path);
    frames.erase(frames.begin() + selected);
    selected = std::min(selected, frames.size() - 1); changed = true;
    record.after = frameSignatures(frames);
    undoStack.push_back(std::move(record));
    if (undoStack.size() > 16) undoStack.erase(undoStack.begin());
    redoStack.clear();
    return true;
}
bool FrameRemovalHistory::undo(std::vector<SpriteFrame>& frames, std::vector<fs::path>& pending,
                               bool hasFolder, std::size_t& selected, bool& changed) {
    if (!canUndo(frames)) return false;
    auto record = std::move(undoStack.back()); undoStack.pop_back();
    auto& restored = record.frame;
    const auto path = restored.path;
    std::erase_if(pending, [&](const fs::path& item) { return _wcsicmp(item.lexically_normal().c_str(), path.lexically_normal().c_str()) == 0; });
    std::error_code ec;
    const bool missing = hasFolder && !path.empty() && !fs::exists(path, ec) && !ec;
    if (missing) { restored.newFrame = true; restored.layersChanged = true; }
    frames.insert(frames.begin() + record.index, std::move(restored));
    selected = record.index;
    changed = record.changedBefore || missing || !pending.empty();
    redoStack.push_back(std::move(record));
    return true;
}
bool FrameRemovalHistory::redo(std::vector<SpriteFrame>& frames, std::vector<fs::path>& pending,
                               bool hasFolder, std::size_t& selected, bool& changed) {
    if (!canRedo(frames)) return false;
    auto record = std::move(redoStack.back()); redoStack.pop_back();
    record.changedBefore = changed;
    record.frame = std::move(frames[record.index]);
    if (hasFolder && !record.frame.newFrame && !record.frame.path.empty()) pending.push_back(record.frame.path);
    frames.erase(frames.begin() + record.index);
    selected = std::min(record.index, frames.size() - 1); changed = true;
    undoStack.push_back(std::move(record));
    return true;
}
