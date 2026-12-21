#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    constexpr Pixel red = 0xffff0000, blue = 0xff0000ff, green = 0xff00ff00;
    Sprite patch(2, 1);
    patch.pixels = {red, blue};
    SelectionPixels pixels{patch, {0, 0, 2, 1, false}};
    Editor editor;
    editor.reset(Sprite(8, 5));
    editor.beginEdit();
    editor.previewPaste(pixels, {1, 1}, true, true);
    for (int y : {1, 3}) {
        assert(editor.sprite().at({1, y}) == red && editor.sprite().at({2, y}) == blue);
        assert(editor.sprite().at({5, y}) == blue && editor.sprite().at({6, y}) == red);
    }
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().at({1, 1}) == 0);
    assert(editor.redo() && editor.sprite().at({6, 3}) == red);

    Sprite background(5, 1);
    background.pixels.assign(5, 0xff000000);
    Sprite alpha(1, 1); alpha.pixels[0] = 0x80ff0000;
    editor.reset(background);
    editor.beginEdit();
    editor.previewPaste({alpha, {0, 0, 1, 1, false}}, {2, 0}, true, true);
    assert(editor.sprite().at({2, 0}) == 0xff800000);
    editor.cancelEdit();
    assert(editor.sprite().pixels == background.pixels);

    auto mask = std::make_shared<SelectionMask>(SelectionMask{1, 0, 0, 1});
    Selection irregular{1, 0, 3, 2, false, mask};
    const auto reflected = irregular.reflected(8, 5, true, true);
    assert(reflected.contains(6, 4) && reflected.contains(5, 3));
    assert(!reflected.contains(5, 4) && !reflected.contains(6, 3));

    Sprite source(8, 5);
    source.pixels[1 * 8 + 1] = red;
    source.pixels[1 * 8 + 6] = blue;
    source.pixels[3 * 8 + 1] = green;
    source.pixels[3 * 8 + 6] = red;
    editor.reset(source);
    editor.beginEdit();
    editor.moveSelection({1, 1, 2, 2, false}, {1, 0}, true, true);
    assert(editor.sprite().at({2, 1}) == red && editor.sprite().at({5, 1}) == blue);
    assert(editor.sprite().at({2, 3}) == green && editor.sprite().at({5, 3}) == red);
    editor.cancelEdit();
    assert(editor.sprite().pixels == source.pixels);
    editor.beginEdit();
    editor.moveSelection({1, 1, 2, 2, false}, {1, 1}, true, true);
    assert(editor.sprite().at({2, 2}) == red);
    assert(editor.sprite().at({5, 2}) == blue);
    assert(editor.sprite().at({1, 1}) == 0 && editor.sprite().at({6, 3}) == 0);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == source.pixels);
    assert(editor.redo());

    Sprite asymmetric(8, 5);
    asymmetric.pixels[1 * 8 + 1] = red;
    asymmetric.pixels[1 * 8 + 2] = blue;
    asymmetric.pixels[1 * 8 + 5] = green;
    asymmetric.pixels[1 * 8 + 6] = blue;
    editor.reset(asymmetric);
    editor.beginEdit();
    const auto rotated = editor.transformSelection({1, 1, 3, 2, false}, SelectionTransform::rotation, 90, true, false);
    assert(rotated);
    assert(editor.sprite().at({1, 1}) == red && editor.sprite().at({1, 2}) == blue);
    assert(editor.sprite().at({6, 1}) == blue && editor.sprite().at({6, 2}) == green);
    assert(editor.sprite().at({2, 1}) == 0 && editor.sprite().at({5, 1}) == 0);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == asymmetric.pixels);
    assert(editor.redo());

    FloatingPaste floating{Sprite(8, 5), pixels, {1, 1}, true, true};
    const auto transformed = transformPaste(floating, SelectionTransform::mirrorHorizontal);
    const auto resized = resizePaste(floating, 3, 2, {1, 1});
    assert(transformed && transformed->mirrorH && transformed->mirrorV);
    assert(resized && resized->mirrorH && resized->mirrorV);
    std::cout << "Selection symmetry passed\n";
}
