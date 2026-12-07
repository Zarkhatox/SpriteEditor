#include "../animation.hpp"
#include <cassert>
#include <filesystem>
#include <iostream>

bool readPng(const std::filesystem::path&, Sprite&, std::wstring&) { return true; }
bool writePng(const std::filesystem::path&, const Sprite&, std::wstring&, bool) { return true; }

int main() {
    std::vector<SpriteFrame> frames(3);
    frames[0].path = L"C:/sprites/spr_test/0.png";
    frames[1].path = L"C:/sprites/spr_test/1.png";
    frames[2].path = L"C:/sprites/spr_test/2.png";
    std::vector<std::filesystem::path> deleted;
    std::size_t selected = 1;
    assert(stageFrameRemoval(frames, deleted, true, selected));
    assert(frames.size() == 2 && selected == 1 && frames[selected].path.filename() == L"2.png");
    assert(deleted.size() == 1 && deleted[0].filename() == L"1.png");
    frames[1].newFrame = true;
    assert(stageFrameRemoval(frames, deleted, true, selected));
    assert(frames.size() == 1 && selected == 0 && deleted.size() == 1);
    assert(!stageFrameRemoval(frames, deleted, true, selected));
    assert(frames.size() == 1 && deleted.size() == 1);
    frames.emplace_back(); selected = 1; frames[1].path = L"1.png";
    assert(stageFrameRemoval(frames, deleted, false, selected));
    assert(deleted.size() == 1);
    std::cout << "Frame deletion staging passed\n";
}
