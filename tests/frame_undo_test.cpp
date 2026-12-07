#include "../animation.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <windows.h>
bool readPng(const std::filesystem::path&, Sprite&, std::wstring&) { return true; }
bool writePng(const std::filesystem::path&, const Sprite&, std::wstring&, bool) { return true; }
int main() {
    namespace fs = std::filesystem;
    auto root = fs::temp_directory_path() / (L"sprite-undo-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(root);
    std::vector<SpriteFrame> frames(3);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i].path = root / (std::to_wstring(i) + L".png");
        std::ofstream(frames[i].path) << "x";
    }
    FrameRemovalHistory history; std::vector<fs::path> pending; bool changed = false; std::size_t selected = 1;
    assert(history.remove(frames, pending, true, selected, changed));
    assert(frames.size() == 2 && pending.size() == 1 && history.canUndo(frames));
    frames[selected].editor.beginEdit(); frames[selected].editor.line({0,0},{0,0},0xff123456,nullptr); frames[selected].editor.finishEdit();
    assert(!history.canUndo(frames));
    assert(frames[selected].editor.undo() && history.canUndo(frames));
    assert(history.undo(frames, pending, true, selected, changed));
    assert(frames.size() == 3 && selected == 1 && pending.empty() && !changed);
    assert(history.canRedo(frames));
    assert(history.redo(frames, pending, true, selected, changed));
    assert(frames.size() == 2 && pending.size() == 1);
    fs::remove(pending.front()); pending.clear(); changed = false;
    assert(history.undo(frames, pending, true, selected, changed));
    assert(frames.size() == 3 && frames[1].newFrame && frames[1].dirty() && changed);
    assert(history.redo(frames, pending, true, selected, changed) && pending.empty());
    fs::remove_all(root);
    std::cout << "Frame deletion undo and redo passed\n";
}
