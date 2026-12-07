#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    Sprite source(5, 1);
    source.pixels = {0x80ff0000, 0xff00ff00, 0xff808080, 0x00112233, 0xff0000ff};
    Editor editor;
    editor.reset(source);
    editor.beginEdit();
    assert(editor.line({0, 0}, {0, 0}, 0xffffffff, nullptr, {}, false, false, false, -120));
    assert(editor.sprite().at({0, 0}) == 0x8000ff00);
    editor.line({0, 0}, {0, 0}, 0xffffffff, nullptr, {}, false, false, false, -120);
    assert(editor.sprite().at({0, 0}) == 0x8000ff00);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().pixels == source.pixels);
    editor.beginEdit();
    editor.line({0, 0}, {0, 0}, 0, nullptr, {}, false, false, false, 120);
    assert(editor.sprite().at({0, 0}) == 0x800000ff);
    editor.cancelEdit();
    editor.beginEdit();
    assert(!editor.line({2, 0}, {3, 0}, 0xffffffff, nullptr, {}, false, false, false, -90));
    assert(editor.sprite().pixels == source.pixels);
    editor.cancelEdit();
    editor.beginEdit();
    assert(!editor.line({0, 0}, {4, 0}, 0xffffffff, nullptr, {}, false, false, false, 0));
    assert(editor.sprite().pixels == source.pixels);
    editor.cancelEdit();
    editor.beginEdit();
    editor.line({0, 0}, {0, 0}, 0, nullptr, {}, false, true, false, -120);
    assert(editor.sprite().at({0, 0}) == 0x8000ff00);
    assert(editor.sprite().at({4, 0}) == 0xffff0000);
    editor.cancelEdit();
    std::cout << "Hue shift passed\n";
}
