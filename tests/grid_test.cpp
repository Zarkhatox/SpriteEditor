#include "../sprite.hpp"
#include <cassert>
#include <iostream>
int main() {
    const auto a = snapToGrid({5, 15}, 8, 8);
    assert(a.x == 8 && a.y == 16);
    const auto b = snapToGrid({-5, -12}, 8, 8);
    assert(b.x == -8 && b.y == -16);
    const auto c = snapToGrid({7, 11}, 1, 5);
    assert(c.x == 7 && c.y == 10);
    const auto d = snapToGrid({1023, 1023}, 16, 32);
    assert(d.x == 1024 && d.y == 1024);
    std::cout << "Grid snapping passed\n";
}
