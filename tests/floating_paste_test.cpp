#include "../sprite.hpp"

#include <cassert>
#include <iostream>

int main() {
    constexpr Pixel red = 0xffff0000;
    constexpr Pixel blue = 0xff0000ff;
    Sprite background(6, 6);
    for (std::size_t i = 0; i < background.pixels.size(); ++i)
        background.pixels[i] = 0xff001000 + static_cast<Pixel>(i);

    Sprite patch(2, 2);
    patch.pixels = {red, 0, blue, 0};
    FloatingPaste original{background, {patch, {0, 0, 2, 2, false}}, {2, 2}};

    const auto verify = [&](SelectionTransform transform, int degrees, Pixel topLeft, Pixel topRight,
                            Pixel bottomLeft, Pixel bottomRight) {
        const auto result = transformPaste(original, transform, degrees);
        assert(result);
        Editor editor;
        editor.reset(background);
        editor.beginEdit();
        editor.previewPasteOn(result->background, result->pixels, result->origin);
        assert(editor.finishEdit());
        const Pixel expected[] = {topLeft, topRight, bottomLeft, bottomRight};
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                Pixel value = background.at({x, y});
                if (x >= 2 && x < 4 && y >= 2 && y < 4) {
                    const auto overlay = expected[(y - 2) * 2 + x - 2];
                    if (overlay) value = overlay;
                }
                assert(editor.sprite().at({x, y}) == value);
            }
        }
        assert(editor.undo());
        assert(editor.sprite().pixels == background.pixels);
        assert(editor.redo());
    };

    verify(SelectionTransform::mirrorHorizontal, 0, 0, red, 0, blue);
    verify(SelectionTransform::mirrorVertical, 0, blue, 0, red, 0);
    verify(SelectionTransform::rotation, 90, blue, red, 0, 0);
    verify(SelectionTransform::rotation, -90, 0, 0, red, blue);
    verify(SelectionTransform::rotation, 180, 0, blue, 0, red);

    const auto mirrored = transformPaste(original, SelectionTransform::mirrorHorizontal);
    assert(mirrored);
    const auto restored = transformPaste(*mirrored, SelectionTransform::mirrorHorizontal);
    assert(restored && restored->pixels.image.pixels == original.pixels.image.pixels);

    FloatingPaste moved = original;
    moved.origin = {3, 3};
    const auto movedMirror = transformPaste(moved, SelectionTransform::mirrorHorizontal);
    assert(movedMirror);
    Editor movedEditor;
    movedEditor.reset(background);
    movedEditor.beginEdit();
    movedEditor.previewPasteOn(movedMirror->background, movedMirror->pixels, movedMirror->origin);
    assert(movedEditor.sprite().at({2, 2}) == background.at({2, 2}));
    assert(movedEditor.sprite().at({3, 3}) == background.at({3, 3}));
    assert(movedEditor.sprite().at({4, 3}) == red);

    auto mask = std::make_shared<SelectionMask>(SelectionMask{1, 0, 1, 1});
    FloatingPaste irregular = original;
    irregular.pixels.shape.mask = mask;
    const auto masked = transformPaste(irregular, SelectionTransform::mirrorHorizontal);
    assert(masked);
    assert(!masked->pixels.shape.contains(0, 0));
    assert(masked->pixels.shape.contains(1, 0));

    FloatingPaste clipped = original;
    clipped.origin = {4, 5};
    const auto clippedResult = transformPaste(clipped, SelectionTransform::rotation, 90);
    assert(clippedResult);
    assert(clippedResult->origin.x >= 0 && clippedResult->origin.y >= 0);

    const auto rotated = transformPaste(original, SelectionTransform::rotation, 45);
    assert(rotated);
    Editor editor;
    editor.reset(background);
    editor.beginEdit();
    editor.previewPasteOn(rotated->background, rotated->pixels, rotated->origin);
    for (std::size_t i = 0; i < background.pixels.size(); ++i) {
        const auto pixel = editor.sprite().pixels[i];
        assert(pixel == background.pixels[i] || pixel == red || pixel == blue);
    }
    editor.cancelEdit();
    assert(editor.sprite().pixels == background.pixels);
    std::cout << "Floating paste transformations passed\n";
}
