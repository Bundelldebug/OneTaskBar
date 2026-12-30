#pragma once
#include <d2d1_1.h>
#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "ui/DragTiming.h"
#include "ui/Motion.h"

namespace otb {

// Dragging a tile of Start or all apps (C# DragReorder with StartWindow.PreviewPinDrop / DropPin and DrawerWindow's
// twins): the tile's picture follows the pointer, its place dims to 28 %, the others slide (DragTiming) to where they would
// end up, the middle of an app or folder takes it into a folder, and an open folder's heading takes it out. It starts
// only while the C# app is off, because the order is its file (shell/DataStore).
class TileDrag {
public:
    struct Host {
        std::function<bool(const std::wstring&, POINT)> pin;
        std::function<void()> render;
        std::function<void()> resetPresses;
        // The tile's own drawing at `box`, for the picture under the pointer.
        std::function<void(ID2D1DeviceContext*, const std::wstring& key, const D2D1_RECT_F& box)> draw;
        // The saved order changed: read it again; `closeFolder` after an app was taken out of the open folder.
        std::function<void(bool closeFolder)> changed;
        // Scrolls the grid while the pointer rests near its edge (all apps).
        std::function<void(float delta)> scroll;
        // Flips pin pages while the pointer rests near the top or bottom edge (Start).
        std::function<bool(int delta)> turnPage;
    };

    TileDrag();
    ~TileDrag();
    void Bind(HWND window, Host bound);

    // Called while the panel draws: the file and open folder shown, the grid's visible area, the folder heading.
    void Begin(const wchar_t* file, const std::wstring& openFolder, const D2D1_RECT_F& viewport, const D2D1_RECT_F& heading);
    // Every shown tile's place, drawn or scrolled away, in the grid's order.
    void Slot(const std::wstring& key, bool folder, const D2D1_RECT_F& rect);
    // Draws a placed tile where the drag holds it.
    void Draw(ID2D1DeviceContext* context, const std::wstring& key, const std::function<void()>& body);

    // Pointer messages in the drawing's DIPs; true when the drag used them (the click is then not one).
    bool Pointer(UINT message, float x, float y);
    bool Dragging() const { return dragging; }
    // Recomputes the live preview after an external page flip during drag (e.g. mouse wheel).
    void Refresh();
    // Escape, a lost capture or the panel leaving: everything goes back. False when nothing was being dragged.
    bool Cancel();
    // --panel-probe: the tile `from` held over the right half (or the middle) of the tile `to`, without input.
    void Probe(size_t from, size_t to, bool combine);

private:
    struct Place {
        std::wstring key;
        bool folder = false;
        D2D1_RECT_F rect{};
    };
    struct Move {
        Tween x, y;
    };
    int Find(const std::wstring& key) const;
    int At(float x, float y) const;
    bool Groups(int target, float x, float y) const;
    void Start(float x, float y);
    void Follow();
    void Preview(float x, float y, bool immediate = false);
    void ApplyReorder(int target, bool after, int moving);
    void Slide(const std::wstring& key, float x, float y);
    void Drop(float x, float y);
    void Finish();
    void Animate();

    HWND owner = nullptr;
    Host host;
    std::vector<Place> places;
    std::wstring file, folder;
    D2D1_RECT_F view{}, title{};

    std::wstring armed, source, group;
    std::wstring pendingGroup, pendingReorderKey;
    bool pendingReorderAfter = false;
    D2D1_POINT_2F origin{}, last{};
    bool dragging = false, previewed = false, sourceFolder = false;
    std::map<std::wstring, Move> moves;
    // After a drop: where each tile was drawn, so it can slide from there to its new place.
    std::map<std::wstring, D2D1_POINT_2F> from;
    std::unique_ptr<Surface> ghost;
    D2D1_SIZE_F size{};
    double edge = 0, groupHold = 0, reorderHold = 0;
    DragTiming timing = DragTiming::For(prefs::kDragSpeed.fallback);
};

}  // namespace otb
