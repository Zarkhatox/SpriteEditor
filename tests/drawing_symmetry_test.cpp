#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    constexpr Pixel blue = 0xff0000ff, red = 0x80ff0000, mixed = 0xff80007f;
    Sprite source(5, 5);
    source.pixels.assign(25, blue);
    Editor editor;
    editor.reset(source);

    editor.beginEdit();
    editor.line({0, 0}, {0, 1}, 0, nullptr, {}, true, true, true);
    for (Point p : {Point{0, 0}, Point{4, 0}, Point{0, 4}, Point{4, 4}}) assert(editor.sprite().at(p) == 0);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == source.pixels);

    editor.beginEdit();
    editor.previewLine({0, 1}, {2, 1}, red, nullptr, {}, true, true);
    assert(editor.sprite().at({2, 1}) == mixed && editor.sprite().at({4, 3}) == mixed);
    editor.previewLine({0, 0}, {0, 0}, red, nullptr, {}, true, false);
    assert(editor.sprite().at({4, 0}) == mixed && editor.sprite().at({4, 3}) == blue);
    editor.cancelEdit();

    editor.beginEdit();
    editor.previewShape({0, 0, 3, 3, false}, true, red, nullptr, true, true);
    assert(editor.sprite().at({2, 2}) == mixed && editor.sprite().at({4, 4}) == mixed);
    editor.cancelEdit();

    Sprite regions(5, 1);
    regions.pixels = {blue, blue, 0xff00ff00, 0xff00ff00, 0xff00ff00};
    editor.reset(regions);
    editor.beginEdit();
    assert(editor.fill({0, 0}, red, nullptr, true));
    assert(editor.sprite().at({0, 0}) == mixed && editor.sprite().at({4, 0}) == 0xff807f00);
    assert(editor.sprite().at({2, 0}) == 0xff00ff00);
    editor.cancelEdit();
    editor.beginEdit();
    assert(editor.replace({0, 0}, red, true));
    assert(editor.sprite().at({4, 0}) == 0xff807f00);
    editor.cancelEdit();

    editor.reset(source);
    Selection right{3, 0, 5, 5, false};
    editor.beginEdit();
    editor.previewShape({0, 0, 2, 2, false}, true, red, &right, true);
    assert(editor.sprite().at({0, 0}) == blue && editor.sprite().at({4, 0}) == mixed);
    editor.cancelEdit();

    const Point origin{10, 10};
    for (Point p : {Point{16, 11}, Point{4, 9}, Point{11, 16}, Point{9, 4},
                    Point{15, 14}, Point{5, 14}, Point{15, 6}, Point{5, 6}}) {
        const auto end = constrainLineDirection(origin, p);
        const int dx = end.x - origin.x, dy = end.y - origin.y;
        assert(dx == 0 || dy == 0 || std::abs(dx) == std::abs(dy));
        if (p.x != origin.x && p.y != origin.y && std::abs(p.x - origin.x) > 2 && std::abs(p.y - origin.y) > 2)
            assert((dx > 0) == (p.x > origin.x) && (dy > 0) == (p.y > origin.y));
    }
    std::cout << "Drawing symmetry and line directions passed\n";
}
