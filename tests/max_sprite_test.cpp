#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    static_assert(maxSpriteSize == 16384);
    Editor editor;
    editor.reset(Sprite(maxSpriteSize, maxSpriteSize));
    editor.beginStroke();
    assert(editor.line({16383,16383}, {16383,16383}, 0xff123456, nullptr));
    assert(editor.finishEdit());
    assert(editor.sprite().at({16383,16383}) == 0xff123456);
    assert(editor.undo() && editor.sprite().at({16383,16383}) == 0);
    assert(editor.redo() && editor.sprite().at({16383,16383}) == 0xff123456);
    std::cout << "16384 x 16384 paint and undo passed\n";
}
