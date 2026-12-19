#pragma once
#include <d2d1_1.h>
#include <functional>
#include "activity/Activities.h"

namespace otb {
struct LiveActivityArtwork {
    Com<IUnknown> device;
    Com<IWICBitmapSource> source;
    Com<ID2D1Bitmap> bitmap;
    Com<IUnknown> heroDevice;
    Com<IWICBitmapSource> heroSource;
    Com<ID2D1Bitmap> heroBitmap;
    bool heroTransparent = false;  // the Buds picture has a transparent background (its words were made light)
};
}

namespace otb::live_view {
bool LoadingBar(const activity::Item& item);
bool HasCardImage(const activity::Item& item);
// Samsung Settings' Buds notice carries its own picture (earbuds and battery levels): the card is taller for it.
bool BudsHasImage(const activity::Item& item);
D2D1_COLOR_F Background(const activity::Item& item);
D2D1_COLOR_F Ink(const activity::Item& item, float alpha = 1);
UINT Accent(const activity::Item& item);
void ClearAppearance();
void ClockSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float alpha = 1);
void ClockIcon(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha = 1);
void Icon(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box);
std::wstring Title(const activity::Item& item);
// The live fact in a narrow status chip: clock digits, response age, progress or current status.
std::wstring CompactText(const activity::Item& item);
enum class Action { Open, Close, Mute, Deafen, Leave, Microphone, Camera, Keep };
void SourceCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box,
                const std::function<void(const D2D1_RECT_F&, Action)>& key);
void Invoke(const activity::Item& item, Action action);
void ExternalCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
                  const std::function<void(const D2D1_RECT_F&, bool open)>& key);
void ClockCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
               const std::function<void(const D2D1_RECT_F&, activity::Control)>& key);
}  // namespace otb::live_view
