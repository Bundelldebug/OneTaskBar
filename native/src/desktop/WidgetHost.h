#pragma once
#include <string>

#include "desktop/DesktopWidgets.h"

namespace otb {

// One widget window and its drawing (shared by DesktopWidgets.cpp and WidgetEditing.cpp).
struct DesktopWidgets::Widget {
    DesktopWidgets* owner = nullptr;
    std::wstring id;  // the slot's Id in desktop-widgets.json
    HWND window = nullptr;
    WidgetTile tile;
    float x = 0, y = 0, width = 0, height = 0;  // DIPs from the monitor's top left
    int px = 0, py = 0, pw = 0, ph = 0;           // the same in pixels (screen)
    float tileScale = 1;
    // The drawing: a 32-bit DIB the layered window takes, a DC render target bound to it.
    HDC memory = nullptr;
    HBITMAP bitmap = nullptr;
    void* bits = nullptr;
    HGDIOBJ old = nullptr;
    Com<ID2D1DCRenderTarget> target;
    Com<ID2D1Bitmap> source;  // the wallpaper behind the widget (half detail), read once
    int sourceLeft = 0, sourceTop = 0;
    float tileX = 0, tileY = 0;
    // A press that may become a drag.
    POINT grabbed{};
    float startX = 0, startY = 0;
    bool held = false, dragging = false;
    ~Widget() {
        if (window) DestroyWindow(window);
        if (memory) {
            SelectObject(memory, old);
            DeleteDC(memory);
        }
        if (bitmap) DeleteObject(bitmap);
    }
};

}  // namespace otb
