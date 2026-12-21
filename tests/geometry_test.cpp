#include "../animation.hpp"
#include "../png.hpp"
#include <windows.h>
#include <objbase.h>
#include <cassert>
#include <filesystem>
#include <iostream>

int main() {
    const Point center{4, 4};
    const Point targets[] = {{8, 5}, {0, 3}, {5, 8}, {3, 0}, {8, 7}, {0, 7}, {8, 1}, {0, 1}};
    const Point expected[] = {{8, 4}, {0, 4}, {4, 8}, {4, 0}, {8, 8}, {0, 8}, {8, 0}, {0, 0}};
    for (std::size_t i = 0; i < std::size(targets); ++i) {
        const Point target = targets[i];
        const auto end = constrainLineToSprite(center, target, 9, 9);
        assert(end.x == expected[i].x && end.y == expected[i].y);
        const int dx = end.x - center.x, dy = end.y - center.y;
        assert(dx == 0 || dy == 0 || std::abs(dx) == std::abs(dy));
        assert(end.x >= 0 && end.x < 9 && end.y >= 0 && end.y < 9);
    }
    const auto edge = constrainLineToSprite({0, 4}, {8, 8}, 9, 9);
    assert(edge.x == 4 && edge.y == 8);
    const auto oppositeEdge = constrainLineToSprite({8, 4}, {0, 0}, 9, 9);
    assert(oppositeEdge.x == 4 && oppositeEdge.y == 0);
    Geometry shape{{{0, 0}, {2, 0}, {2, 2}, {1, 1}, {0, 2}}, 0x80ff0000, true, true};
    const auto image = rasterizeGeometry(7, 7, shape);
    assert(image.at({1, 0}) == shape.color && image.at({5, 0}) == shape.color);
    assert(image.at({1, 6}) == shape.color && image.at({5, 6}) == shape.color);
    assert(image.at({3, 3}) == 0);
    Geometry overlap{{{1, 1}, {5, 1}, {3, 5}}, 0x80ff0000, true, true};
    const auto overlapImage = rasterizeGeometry(7, 7, overlap);
    assert(overlapImage.at({3, 3}) == overlap.color);
    for (int y = 0; y < image.height; ++y) for (int x = 0; x < image.width; ++x) {
        assert(image.at({x, y}) == image.at({6 - x, y}));
        assert(image.at({x, y}) == image.at({x, 6 - y}));
    }
    Editor editor; editor.reset(image);
    editor.beginEdit();
    auto moved = shape; moved.vertices[1] = {3, 1};
    const auto changed = rasterizeGeometry(7, 7, moved);
    editor.previewImage(changed); assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == image.pixels);
    assert(editor.redo() && editor.sprite().pixels == changed.pixels);

    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    const auto root = std::filesystem::temp_directory_path() / (L"sprite-geometry-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(root);
    const auto path = root / L"geometry.png";
    SpriteFrame frame; frame.editor.reset(image);
    frame.layers[0].geometries.emplace(frame.editor.revision(), shape);
    std::wstring error;
    assert(writeFrameLayers(frame, path, error));
    assert(writePng(path, frame.composite(), error));
    Sprite flattened; assert(readPng(path, flattened, error));
    SpriteFrame loaded; loaded.path = path; loaded.editor.reset(std::move(flattened));
    assert(readFrameLayers(loaded, error));
    const auto& geometry = loaded.layers[0].geometries.at(loaded.editor.revision());
    assert(geometry.vertices.size() == shape.vertices.size() && geometry.mirrorH && geometry.mirrorV);
    assert(rasterizeGeometry(7, 7, geometry).pixels == image.pixels);
    loaded.editor.beginEdit(); loaded.editor.line({3, 3}, {3, 3}, 0xff0000ff, nullptr); assert(loaded.editor.finishEdit());
    assert(loaded.layers[0].geometries.find(loaded.editor.revision()) == loaded.layers[0].geometries.end());
    assert(loaded.editor.undo());
    assert(loaded.layers[0].geometries.find(loaded.editor.revision()) != loaded.layers[0].geometries.end());
    std::filesystem::remove_all(root);
    CoUninitialize();
    std::cout << "Geometry rasterization, history and persistence passed\n";
}
