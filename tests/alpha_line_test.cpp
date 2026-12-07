#include "../sprite.hpp"

#include <cassert>
#include <iostream>

int main() {
    constexpr Pixel blue = 0xff0000ff;
    constexpr Pixel halfRed = 0x80ff0000;
    constexpr Pixel mixed = 0xff80007f;
    Editor editor;
    Sprite source(4, 4);
    source.pixels.assign(16, blue);
    editor.reset(source);
    editor.beginEdit();
    editor.line({0, 0}, {2, 0}, halfRed, nullptr, {3, BrushShape::square});
    editor.line({0, 0}, {2, 0}, halfRed, nullptr, {3, BrushShape::square});
    assert(editor.sprite().at({1, 0}) == mixed);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == source.pixels);

    editor.beginEdit();
    editor.previewLine({0, 0}, {3, 0}, halfRed, nullptr);
    editor.previewLine({0, 0}, {0, 3}, halfRed, nullptr);
    assert(editor.sprite().at({0, 3}) == mixed);
    assert(editor.sprite().at({3, 0}) == blue);
    editor.cancelEdit();
    assert(editor.sprite().pixels == source.pixels);

    const Selection selection{0, 0, 2, 4, false};
    editor.beginEdit();
    assert(editor.fill({0, 0}, halfRed, &selection));
    assert(editor.sprite().at({1, 3}) == mixed);
    assert(editor.sprite().at({2, 3}) == blue);
    editor.cancelEdit();

    editor.beginEdit();
    editor.previewShape({0, 0, 2, 2, false}, true, halfRed, nullptr);
    assert(editor.sprite().at({1, 1}) == mixed);
    assert(editor.sprite().at({3, 3}) == blue);
    editor.cancelEdit();
    editor.beginEdit();
    assert(editor.replace({0, 0}, halfRed));
    assert(editor.sprite().at({3, 3}) == mixed);
    editor.cancelEdit();

    editor.beginEdit();
    editor.line({0, 0}, {0, 0}, 0, nullptr, {}, true);
    assert(editor.sprite().at({0, 0}) == 0);
    editor.line({1, 0}, {1, 0}, 0, nullptr);
    assert(editor.sprite().at({1, 0}) == blue);
    editor.cancelEdit();

    Sprite transparent(1, 1);
    transparent.pixels[0] = 0x800000ff;
    editor.reset(transparent);
    editor.beginEdit();
    editor.line({0, 0}, {0, 0}, halfRed, nullptr);
    assert(editor.sprite().at({0, 0}) == 0xc0aa0055);
    editor.cancelEdit();

    editor.reset(source);
    Sprite patch(1, 1);
    patch.pixels[0] = halfRed;
    editor.beginEdit();
    editor.previewPaste({patch, {0, 0, 1, 1, false}}, {0, 0});
    assert(editor.sprite().at({0, 0}) == mixed);
    editor.cancelEdit();
    std::cout << "Alpha compositing and line passed\n";
}
