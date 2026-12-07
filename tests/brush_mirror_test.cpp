#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    constexpr Pixel color = 0x80ff0000;
    Editor editor;
    Sprite source(6, 5);
    editor.reset(source);
    editor.beginEdit();
    assert(editor.line({1, 1}, {2, 1}, color, nullptr, {}, false, true, true));
    for (Point p : {Point{1,1}, Point{2,1}, Point{3,1}, Point{4,1}, Point{1,3}, Point{2,3}, Point{3,3}, Point{4,3}})
        assert(editor.sprite().at(p) == color);
    assert(editor.sprite().at({0, 0}) == 0);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == source.pixels);
    assert(editor.redo() && editor.sprite().at({4, 3}) == color);

    editor.reset(source);
    Selection selected{3, 0, 6, 5, false};
    editor.beginEdit();
    editor.line({1, 2}, {1, 2}, color, &selected, {}, false, true, false);
    assert(editor.sprite().at({1, 2}) == 0 && editor.sprite().at({4, 2}) == color);
    editor.cancelEdit();

    editor.beginEdit();
    editor.line({1, 2}, {1, 2}, color, nullptr, {2, BrushShape::square}, false, true, false);
    assert(editor.sprite().at({0, 1}) == color && editor.sprite().at({1, 1}) == color);
    assert(editor.sprite().at({4, 1}) == color && editor.sprite().at({5, 1}) == color);
    assert(editor.sprite().at({3, 1}) == 0);
    editor.cancelEdit();

    editor.beginEdit();
    editor.line({3, 2}, {3, 2}, color, nullptr, {3, BrushShape::square}, false, true, true);
    assert(editor.sprite().at({3, 2}) == color);
    assert(editor.sprite().at({2, 2}) == color);
    editor.cancelEdit();
    std::cout << "Brush symmetry passed\n";
}
