#include "../animation.hpp"
#include <cassert>
#include <iostream>

static void paint(Editor& editor, Pixel color) {
    editor.beginEdit(); editor.line({0, 0}, {0, 0}, color, nullptr); editor.finishEdit();
}
int main() {
    SpriteFrame frame; frame.editor.reset(Sprite(2, 2));
    frame.layers[0].name = L"bottom"; paint(frame.editor, 0xff0000ff);
    SpriteLayer middle; middle.label = 2; middle.opacity = 50; middle.editor.reset(Sprite(2, 2));
    paint(middle.editor, 0x80ff0000); frame.layers.push_back(middle);
    SpriteLayer top; top.label = 3; top.visible = false; top.editor.reset(Sprite(2, 2));
    paint(top.editor, 0xff00ff00); frame.layers.push_back(top);
    frame.selectLayer(1);
    const auto original = frame.composite();
    assert(frame.mergeLayers({2, 0, 1, 1}));
    assert(frame.layers.size() == 1 && frame.activeLayer == 0);
    assert(frame.composite().pixels == original.pixels && frame.dirty());
    assert(frame.canRestoreMerge(true));
    paint(frame.editor, 0xff123456);
    assert(!frame.canRestoreMerge(true));
    assert(frame.editor.undo() && frame.canRestoreMerge(true));
    assert(frame.restoreMerge(true));
    assert(frame.layers.size() == 3 && frame.activeLayer == 1);
    assert(frame.layers[0].name == L"bottom" && frame.layers[1].opacity == 50 && !frame.layers[2].visible);
    assert(frame.composite().pixels == original.pixels && frame.canRestoreMerge(false));
    assert(frame.restoreMerge(false));
    assert(frame.layers.size() == 1 && frame.composite().pixels == original.pixels);
    assert(frame.restoreMerge(true));
    assert(frame.mergeLayers({0, 2}));
    assert(frame.layers.size() == 2 && frame.layers[1].label == 2);
    assert(frame.restoreMerge(true) && frame.layers.size() == 3);
    assert(!frame.mergeLayers({1}));
    std::cout << "Layer merge and history passed\n";
}
