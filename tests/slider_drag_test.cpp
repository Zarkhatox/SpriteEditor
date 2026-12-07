#include "../slider_drag.hpp"
#include <cassert>
#include <iostream>

int main() {
    SliderDrag slider;
    slider.begin(20, 10, true);
    assert(slider.move(20, 10, 70, 0, 360, 100, true) == 10);
    assert(slider.move(21, 10, 76, 0, 360, 100, true) == 11);
    assert(slider.move(24, 11, 86, 0, 360, 100, true) == 14);
    assert(slider.move(25, 14, 90, 0, 360, 100, false) == 18);
    assert(slider.move(26, 18, 94, 0, 360, 100, true) == 19);
    assert(slider.move(500, 19, 360, 0, 360, 100, true) == 360);
    slider.begin(20, 42, false);
    assert(slider.move(20, 42, 72, 0, 360, 100, false) == 72);
    assert(slider.move(21, 72, 76, 0, 360, 100, true) == 73);
    slider.begin(100, 1, true);
    assert(slider.move(90, 1, 0, 1, 64, 100, true) == 1);
    slider.begin(0, 10, true);
    assert(slider.move(1, 10, 10, 1, 64, 126, true) == 11);
    assert(slider.move(10, 11, 15, 1, 64, 126, true) == 15);
    std::cout << "Slider precision passed\n";
}
