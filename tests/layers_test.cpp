#include "../animation.hpp"
#include "../png.hpp"
#include <windows.h>
#include <objbase.h>
#include <cassert>
#include <filesystem>
#include <iostream>
#include <fstream>

int main() {
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / (L"sprite-layers-test-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(root);
    const auto png = root / L"0.png";
    SpriteFrame frame;
    frame.editor.reset(Sprite(2, 2));
    frame.editor.beginEdit(); frame.editor.line({0, 0}, {0, 0}, 0xff0000ff, nullptr); frame.editor.finishEdit();
    SpriteLayer layer; layer.editor.reset(Sprite(2, 2)); frame.layers.push_back(std::move(layer));
    frame.selectLayer(1);
    frame.editor.beginEdit(); frame.editor.line({0, 0}, {0, 0}, 0x80ff0000, nullptr); frame.editor.finishEdit();
    const auto combined = frame.composite();
    for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x)
        assert(frame.compositeAt({x, y}) == combined.at({x, y}));
    assert(combined.at({0, 0}) == 0xff80007f);
    frame.layers[1].visible = false;
    assert(frame.composite().at({0, 0}) == 0xff0000ff);
    frame.layers[1].visible = true;
    frame.layers[1].label = 2;
    frame.layers[1].name = L"Éclat \"nuit\" \\ fin";
    frame.layers[1].opacity = 50;
    frame.opacity = 80;
    assert(frame.compositeAt({0, 0}) == frame.composite().at({0, 0}));
    assert(frame.composite().at({0, 0}) == 0xcc4000bf);
    frame.moveLayer(1, 0);
    assert(frame.activeLayer == 0 && frame.layers[0].label == 2);
    assert(frame.editor.sprite().at({0, 0}) == 0x80ff0000);
    assert(frame.composite().at({0, 0}) == 0xcc0000ff);
    frame.moveLayer(0, 1);
    assert(frame.activeLayer == 1 && frame.layers[1].label == 2);
    frame.layers[1].opacity = 100;
    frame.opacity = 100;
    frame.layersChanged = true;
    assert(frame.dirty());
    std::wstring error;
    assert(writeFrameLayers(frame, png, error));
    assert(writePng(png, combined, error));
    SpriteFrame loaded; loaded.path = png; Sprite flattened;
    assert(readPng(png, flattened, error)); loaded.editor.reset(std::move(flattened));
    assert(readFrameLayers(loaded, error));
    assert(loaded.layers.size() == 2 && loaded.composite().pixels == combined.pixels && !loaded.dirty());
    assert(loaded.layers[1].name == L"Éclat \"nuit\" \\ fin");
    loaded.selectLayer(1);
    assert(loaded.editor.sprite().at({0, 0}) == 0x80ff0000);
    loaded.layers[1].visible = false; loaded.layers[1].opacity = 35; loaded.opacity = 60; loaded.layersChanged = true;
    loaded.moveLayer(1, 0);
    assert(writeFrameLayers(loaded, png, error));
    assert(writePng(png, loaded.composite(), error));
    SpriteFrame hidden; hidden.path = png;
    assert(readPng(png, flattened, error)); hidden.editor.reset(std::move(flattened));
    assert(readFrameLayers(hidden, error));
    assert(!hidden.layers[0].visible && hidden.layers[0].opacity == 35 && hidden.layers[0].label == 2 && hidden.opacity == 60);
    assert(hidden.layers[0].name == L"Éclat \"nuit\" \\ fin");
    assert(hidden.composite().at({0, 0}) == 0x990000ff);
    assert(writePng(png, combined, error));
    SpriteFrame changed; changed.path = png;
    assert(readPng(png, flattened, error)); changed.editor.reset(std::move(flattened));
    assert(!readFrameLayers(changed, error));
    const auto legacy = root / L"legacy.png";
    const auto legacyDir = root / L".spriteeditor" / L"legacy.png";
    fs::create_directories(legacyDir);
    Sprite legacyImage(1, 1); legacyImage.pixels[0] = 0xff123456;
    assert(writePng(legacy, legacyImage, error));
    assert(writePng(legacyDir / L"0.png", legacyImage, error));
    { std::ofstream manifest(legacyDir / L"layers.txt"); manifest << "1\n1\n"; }
    SpriteFrame old; old.path = legacy; old.editor.reset(legacyImage);
    assert(readFrameLayers(old, error));
    assert(old.opacity == 100 && old.layers[0].opacity == 100 && old.layers[0].label == 1);
    { std::ofstream manifest(legacyDir / L"layers.txt"); manifest << "v2 1 80\n1 100 7\n"; }
    SpriteFrame version2; version2.path = legacy;
    Sprite faded = legacyImage; faded.pixels[0] = 0xcc123456;
    version2.editor.reset(faded);
    assert(readFrameLayers(version2, error));
    assert(version2.opacity == 80 && version2.layers[0].label == 7 && version2.layers[0].name.empty());
    fs::remove_all(root);
    CoUninitialize();
    std::cout << "Layer compositing and persistence passed\n";
}
