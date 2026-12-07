#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    Editor editor;
    Sprite big(4096, 2048);
    big.pixels[0] = 0xff0000ff;
    editor.reset(std::move(big));
    editor.beginStroke();
    editor.line({0,0}, {1,0}, 0x80ff0000, nullptr);
    editor.line({0,0}, {1,0}, 0x80ff0000, nullptr);
    assert(editor.sprite().at({0,0}) == 0xff80007f);
    assert(editor.sprite().at({1,0}) == 0x80ff0000);
    assert(editor.finishEdit());
    assert(editor.undo() && editor.sprite().at({0,0}) == 0xff0000ff && editor.sprite().at({1,0}) == 0);
    assert(editor.redo() && editor.sprite().at({0,0}) == 0xff80007f && editor.sprite().at({1,0}) == 0x80ff0000);
    editor.beginStroke(); editor.line({0,0}, {0,0}, 0, nullptr, {}, true); editor.cancelEdit();
    assert(editor.sprite().at({0,0}) == 0xff80007f);
    editor.beginStroke(); editor.line({1,1}, {1,1}, 0, nullptr); assert(!editor.finishEdit());
    std::cout << "Large sparse stroke history passed\n";
}
