#pragma once
#include <string>

#include "desktop/DesktopWidgets.h"
#include "ui/TouchInput.h"

namespace otb {

// One widget window and its drawing (shared by DesktopWidgets.cpp and WidgetEditing.cpp).
struct DesktopWidgets::Widget {
    DesktopWidgets* owner = nullptr;
    std::wstring id;  // the slot's Id in desktop-widgets.json
    HWND window = nullptr;
    input::TouchInput touch;
    WidgetTile tile;
    int screen = 0;                             // which of the owner's monitors
    bool borrowed = false;                      // shown away from its saved monitor (not connected)
    float x = 0, y = 0, width = 0, height = 0;  // DIPs from that monitor's work area corner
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
    POINT startPixel{};
    bool held = false, dragging = false;
    // Drops the drawing (the end, or a move to a monitor of another scale).
    void ReleaseDrawing() {
        target.Reset();
        source.Reset();
        tile.cover.Reset();
        tile.coverVersion = ~0u;
        if (memory) {
            SelectObject(memory, old);
            DeleteDC(memory);
            memory = nullptr;
        }
        if (bitmap) DeleteObject(bitmap);
        bitmap = nullptr;
        bits = nullptr;
    }
    ~Widget() {
        touch.Detach();
        if (window) DestroyWindow(window);
        ReleaseDrawing();
    }
};

}  // namespace otb
