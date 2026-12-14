#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "ui/FluidArrival.h"
#include "ui/OutsideClick.h"
#include "core/Com.h"
#include "gfx/Surface.h"
#include "system/NotificationFeed.h"

namespace otb {

// The Galaxy Buds connection popup (C# BudsConnections.Show and BudsConnectionPopup): a 356 wide card of the panel
// glass at the bottom middle of the screen, above the dock, with the model's picture from Samsung Settings, the name and
// "연결됨 · 배터리 N%". It rises 12 DIP while fading in (240 ms), stays 7 s (the pointer holds it) and leaves in 150 ms.
// Samsung's own "connected" notification about Buds shows in the same card instead of the usual popup, and outranks the
// plain one. Wide notification artwork keeps its aspect ratio below the header. With the Dynamic Island on, the
// notice drops out of the island. Notification action buttons are not ported.
class BudsPopup {
public:
    BudsPopup();
    ~BudsPopup();
    // A Buds device connected (BudsWatcher).
    void Connected(const std::wstring& name, const std::wstring& detail);
    // A new notification: true when it is Samsung's Buds notice and the card takes it.
    bool Take(const NotificationFeed::Item& item);

    std::function<void(const NotificationFeed::Item&)> openNotification;
    std::function<void()> openBluetooth;
    // The Dynamic Island takes the notice when this returns true.
    std::function<bool(const NotificationFeed::Item&, std::function<void(const NotificationFeed::Item&)>)> island;

    // --buds-test: shows a sample whatever the settings say.
    void Probe();
    static bool Check();

private:
    struct Info {
        std::wstring name, detail;
        bool native = false;
        NotificationFeed::Item source;  // Samsung's notification, when native
    };
    void Show(Info info, bool connection);
    void Present(const Info& info);
    void Paint();
    void RetireArtwork();
    void Move();
    void Animate(bool in);
    void Hide(bool animate);
    void Open();
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);

    std::unique_ptr<Surface> surface;
    OutsideClick outside;  // a press elsewhere puts it away
    FluidArrival arrival;  // the Fluid UI's entrance
    Info current;
    Com<IWICBitmapSource> picture;
    Com<ID2D1Bitmap1> modelBitmap, heroBitmap;
    ID2D1Device* bitmapDevice = nullptr;
    std::wstring pictureModel;
    std::wstring lastName;
    ULONGLONG lastShown = 0, expires = 0;
    bool lastNative = false, visible = false, hovered = false, tracking = false;
    float x = 0, y = 0, width = 356, height = 82, headerHeight = 82, heroHeight = 0;
    double progress = 0, from = 0, to = 0, elapsed = 0;
    RECT screen{};
    int legibility = 0;

    void ReadBluetoothEntry(auto& info, std::wstring& name, ULONGLONG& now);
    void PlaceBudsPopup();
    void DrawModelBitmap(ID2D1DeviceContext*& context, float& left);
    void DrawBudsHero(D2D1_RECT_F& shape, ID2D1DeviceContext*& context);
    static void CheckSyntheticBuds(auto& record, auto& card, bool& tall);
    static void CheckRetainedModel(auto& record, bool& modelAvailable);
};

}  // namespace otb
