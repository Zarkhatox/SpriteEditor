#include "../animation.hpp"
#include <cassert>
#include <iostream>

int main() {
    SpriteFrame frame;
    Sprite base(2, 2); base.pixels[0] = 0xff123456;
    frame.editor.reset(base);
    SpriteLayer layer; layer.label = 2;
    Sprite top(2, 2); top.pixels[3] = 0xffabcdef;
    layer.editor.reset(top); frame.layers.push_back(std::move(layer));
    frame.selectLayer(1);
    frame.beginResize(); frame.previewResize(4, 3, {1, 0});
    assert(frame.layerEditor(0).sprite().at({1, 0}) == 0xff123456);
    assert(frame.layerEditor(1).sprite().at({2, 1}) == 0xffabcdef);
    frame.previewResize(3, 4, {0, 1});
    assert(frame.layerEditor(0).sprite().at({0, 1}) == 0xff123456);
    assert(frame.finishResize());
    assert(frame.composite().width == 3 && frame.composite().height == 4);
    frame.selectLayer(0);
    assert(frame.restoreResize(true) == ResizeHistoryResult::restored);
    assert(frame.layerEditor(0).sprite().pixels == base.pixels);
    assert(frame.layerEditor(1).sprite().pixels == top.pixels);
    assert(frame.restoreResize(false) == ResizeHistoryResult::restored);
    assert(frame.layerEditor(0).sprite().width == 3 && frame.layerEditor(1).sprite().height == 4);
    frame.beginResize(); frame.previewResize(1, 1); frame.cancelResize();
    assert(frame.layerEditor(0).sprite().width == 3 && frame.layerEditor(1).sprite().width == 3);
    frame.selectLayer(1);
    frame.editor.beginEdit(); frame.editor.line({0, 0}, {0, 0}, 0xff0000ff, nullptr); frame.editor.finishEdit();
    frame.selectLayer(0);
    assert(frame.restoreResize(true) == ResizeHistoryResult::blocked);
    assert(frame.layerEditor(0).sprite().width == 3 && frame.layerEditor(1).sprite().width == 3);
    frame.selectLayer(1); assert(frame.editor.undo());
    assert(frame.restoreResize(true) == ResizeHistoryResult::restored);
    frame.editor.beginEdit(); frame.editor.line({1, 0}, {1, 0}, 0xffff0000, nullptr); frame.editor.finishEdit();
    assert(frame.editor.undo());
    assert(frame.restoreResize(false) == ResizeHistoryResult::notResize);
    assert(frame.editor.redo());
    assert(frame.editor.sprite().width == 2 && frame.layerEditor(0).sprite().width == 2);
    std::cout << "Multi-layer resize passed\n";
}
