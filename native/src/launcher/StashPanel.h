#pragma once
#include <windows.h>

#include <string>
#include <vector>

#include "gfx/Surface.h"

namespace otb {

// Oriel's stash: the files dropped on the pill, in a small dark panel near the pointer. A press opens a file, dragging
// one takes it back out (moved out of the stash when Explorer moves it), the cross takes it off the list, and more files
// can be dropped on the panel. A press outside or Escape closes it.
class StashPanel {
public:
    StashPanel();
    ~StashPanel();
    StashPanel(const StashPanel&) = delete;
    StashPanel& operator=(const StashPanel&) = delete;
    void Toggle();
    void Hide();
    bool Visible() const { return surface.Visible(); }

private:
    friend struct FeatureChecks;
    struct Row {
        std::wstring path, facts;  // facts: its size, or what else it is
        bool missing = false;
        D2D1_RECT_F box{}, remove{};
    };
    void Read();
    void Place();
    void Render();
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int Hit(float x, float y, bool& onRemove) const;
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Surface surface;
    std::vector<Row> rows;
    D2D1_RECT_F clear{};
    float width = 320, height = 0;
    int hover = -1, pressed = -1;
    POINT pressedAt{};
    bool dropping = false;
    HHOOK outside = nullptr;

    void Menu(int index);
    bool InvokeStashAction(const float& x, const float& y);
    bool MoveStashFile(LPARAM& lParam, const float& scale, const float& x, const float& y);
};

}  // namespace otb
