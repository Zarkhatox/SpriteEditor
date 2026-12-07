#pragma once

#include <algorithm>
#include <cmath>

// A Shift-drag changes one integer unit per screen pixel. Switching modes
// keeps the current value and pointer position as the new anchor.
class SliderDrag {
public:
    void begin(int x, int value, bool fine) {
        lastX_ = anchorX_ = x;
        anchorValue_ = value;
        fine_ = fine;
        relative_ = fine;
    }

    int move(int x, int current, int absolute, int minimum, int maximum, int travel, bool fine) {
        if (fine != fine_) {
            anchorX_ = lastX_;
            anchorValue_ = current;
            fine_ = fine;
            relative_ = true;
        }
        lastX_ = x;
        if (!relative_) return std::clamp(absolute, minimum, maximum);
        const double normalSensitivity = static_cast<double>(maximum - minimum) / std::max(1, travel);
        const double sensitivity = fine ? std::min(1.0, normalSensitivity) : normalSensitivity;
        const auto value = anchorValue_ + static_cast<int>(std::lround((x - anchorX_) * sensitivity));
        return std::clamp(value, minimum, maximum);
    }

private:
    int lastX_ = 0;
    int anchorX_ = 0;
    int anchorValue_ = 0;
    bool fine_ = false;
    bool relative_ = false;
};
