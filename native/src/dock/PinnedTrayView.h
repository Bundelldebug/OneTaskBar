#pragma once
#include "system/PinnedTray.h"
#include "core/Com.h"
#include <d2d1_1.h>
#include <functional>

namespace otb {
// A small inline strip shared by ordinary/side docks and the Dex topbar. UIA never runs on this thread.
class PinnedTrayView {
public:
    ~PinnedTrayView();
    void Attach(HWND window, std::shared_ptr<PinnedTraySource> value);
    void Detach();
    bool Update();
    float Layout(float start, float available, bool vertical, float cross = 44);
    float Length() const { return slots * 24.f; }
    int Hit(float x, float y) const;
    void Draw(ID2D1DeviceContext* context, D2D1_COLOR_F ink, float shift = 0);
    bool Message(UINT message, LPARAM point, float scale);
    std::function<void()> repaint;
    std::function<void(const RECT&)> more;
    size_t Count() const { return items.size(); }
    size_t BitmapBuilds() const { return builds; }
    bool HasMore() const { return slots > 0 && size_t(slots) < items.size(); }
private:
    struct Art { Com<ID2D1Bitmap> bitmap; bool neutral = false; D2D1_COLOR_F ink{}; };
    D2D1_RECT_F Cell(int index, float shift = 0) const;
    void Tip(int index);
    void Cancel();
    HWND window = nullptr, tip = nullptr;
    std::shared_ptr<PinnedTraySource> source;
    std::vector<PinnedTrayItem> items;
    std::vector<Art> artwork;
    Com<IUnknown> device;
    Com<ID2D1SolidColorBrush> hoverBrush;
    int slots = 0, hover = -1, down = -1;
    float start = 0, cross = 44;
    bool vertical = false;
    std::wstring heldKey, tipText;
    size_t builds = 0;

    bool ActivateTrayCell(UINT& message, float& scale, int& at);
    void DrawTrayArtwork(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& shift);
};
}
