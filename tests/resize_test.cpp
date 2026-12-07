#include "../sprite.hpp"

#include <cassert>
#include <iostream>

int main() {
    Sprite source(2, 2);
    source.pixels = {0xffff0000, 0xff00ff00, 0xff0000ff, 0};
    Editor editor;
    editor.reset(source);
    editor.beginEdit();
    editor.previewResize(4, 3);
    assert((editor.sprite().pixels == std::vector<Pixel>{
        0xffff0000, 0xff00ff00, 0, 0,
        0xff0000ff, 0, 0, 0,
        0, 0, 0, 0}));
    editor.previewResize(3, 3, {1, 1});
    assert(editor.sprite().at({1, 1}) == source.at({0, 0}));
    assert(editor.sprite().at({2, 2}) == source.at({1, 1}));
    editor.previewResize(1, 2, {-1, 0});
    assert(editor.sprite().at({0, 0}) == source.at({1, 0}));
    assert(editor.finishEdit());
    assert(editor.sprite().width == 1 && editor.sprite().height == 2);
    assert(editor.undo());
    assert(editor.sprite().width == 2 && editor.sprite().height == 2);
    assert(editor.sprite().pixels == source.pixels);
    assert(!editor.dirty());
    assert(editor.redo());
    assert(editor.sprite().width == 1 && editor.sprite().height == 2);
    editor.beginEdit();
    editor.previewResize(3, 5);
    editor.cancelEdit();
    assert(editor.sprite().width == 1 && editor.sprite().height == 2);
    editor.beginEdit();
    editor.previewResize(0, 9999);
    assert(!editor.finishEdit());
    std::cout << "Canvas resize and history passed\n";
}
