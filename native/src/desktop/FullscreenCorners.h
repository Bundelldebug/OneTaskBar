#pragma once
#include <functional>
#include <vector>
#include "desktop/WidgetTiles.h"
#include "shell/StartData.h"
#include "ui/TextField.h"

namespace otb {
class FullscreenCorners {
public:
    void Load(HWND host);
    void Retire();
    void Draw(ID2D1DeviceContext* context, float width, float height, bool visible, const TileScheme& scheme);
    bool Message(UINT message, WPARAM w, LPARAM l, float scale);
    bool Escape();
    void ProbePicker();
    std::function<void()> redraw;
    std::function<void(const StartTile&)> launch;
private:
    void Pick(bool left);
    void Choose(const std::wstring& key);
    const StartTile* Resolve(const std::wstring& key) const;
    struct Spot { D2D1_RECT_F box; int id; };
    HWND host = nullptr;
    TextField search;
    std::vector<StartTile> apps;
    std::vector<const StartTile*> shown;
    std::vector<Spot> spots;
    std::wstring leftKey, rightKey;
    bool picking = false, pickingLeft = true;
    int pressed = -1;
    float scroll = 0;

    bool HandleCornerSelection(int& hit);
    void DrawCornerApps(ID2D1DeviceContext*& context, float& x, float& y, float& wide, float& tall, D2D1_COLOR_F& ink);
};
}  // namespace otb
