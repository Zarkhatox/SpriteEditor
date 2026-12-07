#include "../sprite.hpp"
#include <cassert>
#include <iostream>
int main() {
    const auto wide = shapeBounds({2, 3}, {7, 5}, true, false);
    assert(wide.left == 2 && wide.top == 3 && wide.right == 8 && wide.bottom == 6 && wide.ellipse);
    const auto circle = shapeBounds({7, 5}, {2, 3}, true, true);
    assert(circle.left == 2 && circle.top == 0 && circle.right == 8 && circle.bottom == 6);
    const auto even = shapeBounds({2, 3}, {5, 6}, true, true);
    assert(even.right - even.left == 4 && even.bottom - even.top == 4);
    const auto rect = shapeBounds({2, 3}, {5, 4}, false, true);
    assert(rect.right - rect.left == 4 && rect.bottom - rect.top == 2 && !rect.ellipse);
    std::cout << "Ellipse bounding boxes passed\n";
}
