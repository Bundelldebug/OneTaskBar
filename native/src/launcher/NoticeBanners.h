#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "launcher/FluidUnfold.h"
#include "system/NotificationFeed.h"

namespace otb {

// The notification popups (C# NotificationBanners / NotificationBanner, non-Fluid): a new Windows notification shows
// for 7 s as a dark card at the bottom right above the dock (370 wide, 98 or 126 high, radius 27), at most three
// stacked upward 9 apart, one per app (a newer one from the same app takes its place and counts "알림 N개"). It
// slides 8 DIP in from the right while fading in (280 ms) and back out (160 ms); hovering keeps it; its X only hides
// it (the history keeps the notification); a click opens the sending app.
// Galaxy Connect's phone notifications (and Samsung's storage / camera sharing and browser helper) are small instead:
// 330 wide, 54 or 68 high, radius 22, centred words, rising from the bottom centre above the dock, and never taken by
// the island or the Buds popup.
// Only notifications that arrive while the app runs count (the first snapshot is the baseline), only those created in
// the last 25 s, and only for apps Windows lets show banners. While the C# One TaskBar runs it shows its own popups,
// so these stay quiet then.
class NoticeBanners {
public:
    // No popups of its own: Windows shows its toasts (the "Windows notifications" setting).
    static inline bool muted = false;
    NoticeBanners();
    ~NoticeBanners();
    // A new snapshot from the feed.
    void Observe(const NotificationFeed::State& state);
    std::function<void(const NotificationFeed::Item&)> open;
    // Samsung's Galaxy Buds notice shows in the Buds popup when this returns true.
    std::function<bool(const NotificationFeed::Item&)> buds;
    // The Dynamic Island takes a popup in place of the banner when this returns true.
    std::function<bool(const NotificationFeed::Item&)> island;
    // The Fluid UI: the dock piece below the popups (screen pixels); a popup grows out of it and folds back into it.
    std::function<bool(RECT&)> bar;
    // Returns true when the actual Home owns presentation (or an existing live source already owns it).
    std::function<bool(const NotificationFeed::Item&)> inlineHome;
    // --panel-probe: shows `item` as a new popup without the freshness, app and C# checks.
    void Probe(const NotificationFeed::Item& item);

    static bool CheckHomeRoute(std::string& report);
    struct Banner;

private:
    void Show(const NotificationFeed::Item& item,bool audible=true);
    void Layout();
    void Paint(Banner* banner);
    void PaintCompact(Banner* banner, ID2D1DeviceContext* context, ID2D1Bitmap* picture);
    void LayoutCompact();
    void Present(Banner* banner, int x, int y, int width, int height);
    void ReadStill(Banner* banner, const MONITORINFO& monitor, int x, int y, int width, int height);
    void GlideFrom(Banner* banner, float stood);
    void Animate(Banner* banner, bool in);
    void Close(Banner* banner, bool animate);
    void Purge();

    std::vector<std::unique_ptr<Banner>> visible;
    // Closed banners wait here until no window callback or frame step of theirs is running.
    std::vector<std::unique_ptr<Banner>> retired;
    std::set<std::wstring> known;
    bool baseline = false;

    bool PrepareBanner(auto& banner, UINT& message, WPARAM& wParam, LRESULT& result, float& x, float& y);
    void PaintBannerFace(auto& banner, float& height, float& width, D2D1_RECT_F& shape, int& legibility, bool& pill,
        ID2D1DeviceContext*& context);
    void PaintBannerContents(float& width, float& height, D2D1_RECT_F& shape, bool& pill, D2D1_COLOR_F& muted,
        D2D1_COLOR_F& title, D2D1_COLOR_F& words, auto& entry, size_t& count, ID2D1DeviceContext*& context,
        auto& picture);
    bool AnimateBannerSurface(auto& banner, double& seconds);
    void Park(Banner* banner);
    static bool CheckOrdinaryBanner(bool& passed, auto& expect, auto& feed, RECT& area);
    static void CheckIslandRoute(auto& expect, auto& host, auto& feed, auto& firstNotice, auto& secondNotice, auto& thirdNotice, auto& updated);
    static bool ExerciseHomeFeed(bool& passed, auto& expect, auto& settings, auto& host, const HWND& center,
        auto& feed, auto& firstNotice, auto& secondNotice, RECT& area);
};

}  // namespace otb
