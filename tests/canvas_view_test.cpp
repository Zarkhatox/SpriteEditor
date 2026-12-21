#include "../canvas_view.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

int main() {
    using namespace canvas_view;
    assert(clampZoom(0) == 10 && clampZoom(7000) == 6400);
    assert(stepZoom(10, -1, false) == 10 && stepZoom(10, -1, true) == 10);
    assert(stepZoom(10, 1, false) == 25 && stepZoom(25, -1, false) == 10);
    assert(stepZoom(10, 1, true) == 15 && stepZoom(15, -1, true) == 10);
    assert(stepZoom(100, -1, false) == 75 && stepZoom(100, -1, true) == 95);
    assert(stepZoom(100, 1, true) == 105 && stepZoom(105, -1, true) == 100);
    assert(stepZoom(105, 1, false) == 200 && stepZoom(105, -1, false) == 100);
    assert(stepZoom(200, 1, true) == 205 && stepZoom(200, -1, true) == 195);
    assert(stepZoom(6395, 2, true) == 6400 && stepZoom(100, -20, false) == 10);
    assert(fitZoom(320, 320, 16384, 16384) == 10);
    assert(fitZoom(320, 320, 500, 500) == 50);
    assert(fitZoom(1000, 1000, 100, 100) == 600);
    const auto fullPreview = fitPreview(160, 130, 32, 32, 10);
    assert(fullPreview.width == 128 && fullPreview.height == 128 && fullPreview.scale == 4);
    const auto smallPreview = fitPreview(160, 130, 8, 8, 10);
    assert(smallPreview.width == 80 && smallPreview.height == 80 && smallPreview.scale == 10);
    const auto largePreview = fitPreview(160, 130, 16384, 8192, 10);
    assert(largePreview.width == 160 && largePreview.height == 80 && largePreview.scale < 1);
    for (const int scale : {1, 2, 4, 10}) {
        const auto preview = fitPreview(320, 130, 500, 500, scale);
        assert(preview.width == 130 && preview.height == 130);
        assert(std::abs(preview.scale - 0.26) < 0.00001);
    }
    assert(easeInOut(0) == 0 && easeInOut(1) == 1 && std::abs(easeInOut(0.5) - 0.5) < 0.00001);
    assert(checkerLight(0, 0) && !checkerLight(1, 0) && checkerLight(1, 1));
    assert(checkerLight(16383, 16383) && !checkerLight(16382, 16383));
    std::cout << "Canvas zoom, focus easing, and checker passed\n";
}
