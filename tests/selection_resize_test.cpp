#include "../sprite.hpp"

#include <cassert>
#include <iostream>

int main() {
    constexpr Pixel red = 0xffff0000;
    constexpr Pixel backgroundPixel = 0xff123456;
    Sprite background(8, 8);
    background.pixels.assign(64, backgroundPixel);
    Sprite pixels(2, 2);
    pixels.pixels = {red, 0, 0x800000ff, 0};
    auto mask = std::make_shared<SelectionMask>(SelectionMask{1, 0, 1, 1});
    FloatingPaste paste{background, {pixels, {0, 0, 2, 2, false, mask}}, {2, 2}};
    const auto scaled = resizePaste(paste, 4, 4, {1, 1});
    assert(scaled);
    assert(scaled->pixels.image.at({0, 0}) == red);
    assert(scaled->pixels.image.at({0, 3}) == 0x800000ff);
    assert(!scaled->pixels.shape.contains(3, 0));
    assert(scaled->pixels.shape.contains(3, 3));
    Editor editor;
    editor.reset(background);
    editor.beginEdit();
    editor.previewPasteOn(scaled->background, scaled->pixels, scaled->origin);
    assert(editor.sprite().at({1, 1}) == red);
    assert(editor.sprite().at({4, 1}) == backgroundPixel);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == background.pixels);

    auto sparseMask = std::make_shared<SelectionMask>(SelectionMask{0, 0, 0, 1});
    paste.pixels.shape.mask = sparseMask;
    const auto small = resizePaste(paste, 1, 1, {0, 0});
    assert(small && small->pixels.shape.contains(0, 0));
    assert(!resizePaste(paste, 0, 1, {0, 0}));
    std::cout << "Selection resizing passed\n";
}
