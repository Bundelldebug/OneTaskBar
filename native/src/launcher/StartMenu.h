#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "shell/PhoneCompanion.h"
#include "shell/StartData.h"
#include "ui/Motion.h"

namespace otb {

// The native Start menu (the C# StartWindow): a 940-wide glass panel above the dock with the search field, the pinned
// apps (six columns, eighteen to a page, folders), the recent documents and a footer (user folder, documents, phone,
// settings, power). The phone pane on the right is the Phone Link column of the C# menu.
// It opens with the C# LauncherMotion: the glass is there at once, the content rises 7 DIP from .985 and fades in from
// 15 % (280 ms / 200 ms); it closes by sinking back and fading out in 160 ms.
class StartMenu {
public:
    StartMenu();
    ~StartMenu();

    void Toggle();
    void Open();
    void Close();
    bool Visible() const { return surface.Visible() && !closing; }
    HWND Handle() const { return surface.Handle(); }
    // Points the owner treats as its own (the dock's start piece), so pressing them does not count as outside.
    void SetOwnedArea(std::function<bool(POINT)> owned) { ownedArea = std::move(owned); }

private:
    enum Hot : int {
        kNone = -1,
        kSearch = 1,
        kAllApps = 2,
        kFolderBack = 3,
        kRecentMore = 4,
        kUser = 10,
        kTools = 11,  // 11..14: documents, phone, settings, power
        kPhoneReload = 20,
        kPhoneShortcut = 21,  // 21..24: messages, calling, photos, file transfer
        kPhoneScreen = 25,
        kPhoneOpen = 26,
        kTiles = 100,
        kRecent = 300,
    };
    struct Spot {
        D2D1_RECT_F rect;
        int id;
    };

    void Load();
    void Measure();
    void Place();
    void Render();
    void DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& button);
    void DrawRecent(ID2D1DeviceContext* context, const RecentItem& item, const D2D1_RECT_F& button);
    void DrawPhone(ID2D1DeviceContext* context, const D2D1_RECT_F& pane, const std::function<void(int, const D2D1_RECT_F&, const std::function<void()>&)>& withPress);
    void DrawFolderIcon(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& icon);
    void Pressed(int id);
    int HitTest(float x, float y) const;
    bool Enabled(int id) const;
    void Animate();
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    const std::vector<StartTile>& Current() const;
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Surface surface;
    std::vector<StartTile> tiles;
    std::vector<RecentItem> recent;
    std::map<std::wstring, std::wstring> names;  // shell display names by key
    std::wstring openFolder;
    int page = 0;
    float width = 940, height = 620;
    std::vector<Spot> spots;
    std::map<int, ButtonPress> presses;
    int hover = kNone, down = kNone;
    bool tracking = false, closing = false;
    // LauncherMotion of the content layer.
    Tween opacity, scale, shift;
    HHOOK outside = nullptr;
    std::function<bool(POINT)> ownedArea;
    std::wstring account;
    PhoneSnapshot phone;
    Com<ID2D1Bitmap> phoneImage;
};

}  // namespace otb
