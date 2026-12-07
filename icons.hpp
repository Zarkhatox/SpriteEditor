#pragma once

#include "ui.hpp"

// Order of the 96 px cells in icons.png. Artwork from Lucide, commit 27f08c06887c.
enum class Icon {
    blank, folder, open, save, saveCopy, undo, redo, refresh, brush, eraser, dropper,
    rectangle, ellipse, hand, fill, replace, minus, equal, plus, file, up, editColor,
    down, left, right, close, settings, exit, moon, sun, check,
    film, play, pause, rotateCw, rotateCcw, mirrorH, mirrorV, circle, square,
    wand, eye, eyeOff, grid, crosshair, focus, magnet, count,
};

void drawIcon(ui::Painter p, Icon icon, int x, int y, int size, COLORREF tint);

HCURSOR createDropperCursor(int size);

HCURSOR createGrabCursor(int size);
