#include "../sprite.hpp"
#include <cassert>
#include <iostream>

int main() {
    Sprite image(5, 4);
    image.pixels = {
        0xffff0000, 0xffff0000, 0xff0000ff, 0xffff0000, 0xffff0000,
        0xffff0000, 0xff0000ff, 0xff0000ff, 0xffff0000, 0x80ff0000,
        0xffff0000, 0xffff0000, 0xff0000ff, 0xffff0000, 0xffff0000,
        0x00000000, 0x00000000, 0xff0000ff, 0x00000000, 0x00000000,
    };
    const auto left = selectColorRegion(image, {0, 0});
    assert(left && left->left == 0 && left->top == 0 && left->right == 2 && left->bottom == 3);
    assert(left->contains(0, 0) && left->contains(1, 0) && left->contains(1, 2));
    assert(!left->contains(1, 1) && !left->contains(3, 0));
    const auto right = selectColorRegion(image, {3, 0});
    assert(right && right->contains(3, 2) && !right->contains(4, 1));
    const auto both = left->combinedWith(*right, false, image.width, image.height);
    assert(both && both->contains(0, 0) && both->contains(3, 0) && !both->contains(2, 0));
    const auto remaining = both->combinedWith(*right, true, image.width, image.height);
    assert(remaining && remaining->contains(0, 0) && !remaining->contains(3, 0));
    const auto transparent = selectColorRegion(image, {0, 3});
    assert(transparent && transparent->contains(1, 3) && !transparent->contains(3, 3));
    assert(!selectColorRegion(image, {-1, 0}));
    Sprite large(1024, 1024);
    const auto all = selectColorRegion(large, {512, 512});
    assert(all && all->left == 0 && all->top == 0 && all->right == 1024 && all->bottom == 1024 && all->contains(1023, 1023));
    std::cout << "Connected color selection and modifiers passed\n";
}
