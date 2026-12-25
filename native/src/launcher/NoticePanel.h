#pragma once
#include <optional>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "launcher/NoticeCardLook.h"
#include "system/AudioWatcher.h"
#include "system/DoNotDisturb.h"
#include "system/MediaSession.h"
#include "system/NotificationFeed.h"
#include "ui/MediaCard.h"
#include "ui/ScrollView.h"

namespace otb {

// The notification centre (C# NotificationWindow, UI 9.5, non-Dex): a 394 x 584 glass panel above the status pill with
// the time (28 semibold) and date and the do-not-disturb key, "알림  N" and "모두 지우기", the Windows notifications
// grouped by app as light capsules (NotificationStackView: icon, title and time, two lines of body, the group's count;
// a group unfolds into its items), "빠른 설정  ›", and "Windows 알림 연결" while access is missing.
class NoticePanel : public LauncherPanel {
public:
    NoticePanel();
    ~NoticePanel() override;
    // "빠른 설정  ›" (ShellController.QuickFromNotifications).
    std::function<void()> openQuick;
    // The number of notifications changed (the dock clock's badge).
    std::function<void(int)> countChanged;
    // The media card's output key: the sound page.
    std::function<void()> openSound;
    // The clock: the calendar beside this panel (ToggleCalendar).
    std::function<void(HWND)> openCalendar;
    // Every new snapshot (the popups watch it).
    std::function<void(const NotificationFeed::State&)> snapshot;
    // The notification the probe sample shows first.
    NotificationFeed::Item SampleItem() const { return notices.items.empty() ? NotificationFeed::Item() : notices.items.front(); }
    // "Windows 알림 연결" while this app has no identity yet (registers it; see settings/SettingsActions).
    std::function<void()> link;
    // The settings page: "Windows 알림 연결 · 권한 관리".
    void RequestAccess() {
        if (feed) feed->RequestAccess();
    }
    void Dismiss(const std::vector<UINT32>& ids) { if (feed) for (auto id : ids) feed->Remove(id); }
    void ClearNotices() { if (feed) feed->Clear(); }
    // Starts reading notifications (after the windows exist).
    void Start();
    // --panel-probe: the C# notification-stack check's four items (three from one app) instead of Windows' own.
    void ProbeSample(bool unfold, int extra = 0);
    // --panel-probe: folds or unfolds the group, as a press on it does.
    void ProbeGroup(const std::wstring& key);
    // --panel-probe: that sample item with its text shown whole.
    void ProbeDetail(UINT32 id) { full.insert(id); }
    // The probe: the first card as a drag of `offset` would hold it (no input is sent).
    void ProbeSwipe(float offset);

private:
    enum Hot : int { kDisturb = 1, kClear, kAccess, kQuick, kClock, kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek, kArt, kGroups = 100, kHeaders = 400, kItems = 1000, kMore = 100000 };
    using Group=notice_card::Group;

    void Load() override;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    bool PlainTint() const override { return true; }
    bool RingFromTop() const override { return true; }
    void Content(ID2D1DeviceContext* context) override;
    D2D1_RECT_F quickBox{};
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        box = quickBox;
        corner = (box.bottom - box.top) / 2;
        return true;
    }
    void Pressed(int id) override;
    void Wheel(int delta) override;
    input::TouchScroll TouchScrolling() const override { return seeking ? input::TouchScroll::None : input::TouchScroll::Swipe; }
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    bool Enabled(int id) const override;
    bool Plain(int id) const override { return id == kSeek; }
    bool Pointer(UINT message, float x, float y) override;

    std::vector<Group> Groups() const;
    // The Fluid UI: a card arrives as an empty outline that a bright front fills, after the ones above it.
    void ArriveCard(ID2D1DeviceContext* context, const D2D1_RECT_F& card, float radius, int index, const std::function<void()>& body);
    float DrawCapsule(ID2D1DeviceContext* context, const Group& group, int index, float top, bool draw);
    float DrawExpanded(ID2D1DeviceContext* context, const Group& group, int index, float top, bool draw);
    // One notification as a card of an unfolded group, or alone with its text whole: its height, and its drawing with
    // the 32 icon, the time (alone: "App · time"), the title and the body; a whole one has no height limit.
    float EntryHeight(ID2D1DeviceContext* context, const NotificationFeed::Item& item, bool grouped);
    void DrawEntry(ID2D1DeviceContext* context, const NotificationFeed::Item& item, const D2D1_RECT_F& row, bool grouped);
    // DetailToggle: the chevron (27) that shows or folds the whole text.
    void DrawMore(ID2D1DeviceContext* context, int item, const D2D1_RECT_F& box);
    std::set<UINT32> full;
    ID2D1Bitmap* Logo(ID2D1DeviceContext* context, const NotificationFeed::Item& item, bool own);
    // The notification's own uncropped picture, drawn in its unfolded view; its height for a row `width` wide (0: none).
    ID2D1Bitmap* Hero(ID2D1DeviceContext* context, const NotificationFeed::Item& item);
    void OpenItem(const NotificationFeed::Item& item);
    void Menu(int id);
    // Title and body of these notifications, one per paragraph, as "내용 복사" puts them on the clipboard.
    std::wstring TextOf(const std::vector<UINT32>& targets) const;
    // The notifications a card stands for (a folded group: all of the app's).
    std::vector<UINT32> Targets(int id);
    // NotificationSwipe (NoticeSwipe.cpp): a card dragged sideways leaves the list or springs back.
    bool SwipePointer(UINT message, float x, float y);
    void Settle(bool remove);
    // Draws a card where the swipe holds it.
    void Swiped(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& card, const std::function<void()>& body);
    struct Swipe {
        int id = 0;                      // the card taken; 0 when there is none
        std::vector<UINT32> targets;     // kept by notification: the list may change underneath
        D2D1_POINT_2F origin{};
        float offset = 0, width = 1, velocity = 0, lastOffset = 0;
        ULONGLONG lastAt = 0;
        bool dragging = false, settling = false, remove = false;
        float from = 0, to = 0;
        double elapsed = 0;
    } swipe;

    std::unique_ptr<NotificationFeed> feed;
    std::unique_ptr<DoNotDisturb> disturb;
    // What plays, as the card at the top of the list (NotificationWindow.mediaCard), and the output's name for it.
    std::unique_ptr<MediaSession> session;
    std::unique_ptr<AudioWatcher> audio;
    MediaSession::State media;
    MediaCard player{{kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek, 0, kArt}, 102};
    bool seeking = false;
    NotificationFeed::State notices;
    DoNotDisturb::State quiet;
    std::set<std::wstring> expanded;
    // NotificationStackView.Rebuild: a group that unfolds, folds or shows more morphs from the height it had (280 ms)
    // while its cards fade in from .65 (210 ms).
    struct Reshaping {
        float from = 0;
        Tween t;
    };
    std::map<std::wstring, Reshaping> reshaping;
    std::map<std::wstring, float> shownHeights;
    void Reshape(const std::wstring& key);
    float ShownHeight(const std::wstring& key, float target, float* fade = nullptr) const;
    std::map<IWICBitmapSource*, Com<ID2D1Bitmap>> logos;
    ID2D1DeviceContext* logoContext = nullptr;
    std::vector<std::pair<D2D1_RECT_F, int>> hits;  // card areas for the right-click menu
    float scroll = 0, listHeight = 0, viewHeight = 0;
    ScrollView viewer;
    int lastCount = -1, lastTotal = -1;
    // notifications already seen (the centre was opened, or their app came to the front): the badge counts
    // only the others. Kept in Native\notice-seen.txt.
    std::set<UINT32> seenIds;
    bool seenLoaded = false;
    HWINEVENTHOOK frontHook = nullptr;
    int Unseen();
    void SeeAll();
    void SeeApp(HWND window);
    void SaveSeen();
    static void CALLBACK FrontChanged(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD);
    static inline NoticePanel* watching = nullptr;
    bool probe = false;

    void DrawNoticeTime(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& left, float& right);
    void DrawNoticeGroups(ID2D1DeviceContext*& context, float& listTop, auto& groups, const D2D1_RECT_F& scrolledView);
    void DrawNoticeTone(ID2D1DeviceContext*& context, D2D1_RECT_F& box);
    void DrawWindowsList(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& left, float& right,
        bool& allowed, float& listTop, float& listBottom, auto& groups, float& mediaSpace);
    void DrawQuickAccess(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, bool& allowed,
        float& bottom, D2D1_RECT_F& quick);
    void DrawNoticeCount(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, int& count,
        float& rowTop);
    void ApplyFeedCommand(int& id);
    void SelectNoticeGroup(int& id, auto& groups);
    void RefreshNoticeCount();
    bool HandleNoticeBounds(LPARAM& lParam);
    bool UpdateSwipeDrag(UINT& message, float& dy, float& dx);
    std::optional<bool> HandleNotificationEvent(UINT& message, WPARAM& wParam);
    std::optional<bool> HandleNoticeSurface(UINT& message, WPARAM& wParam);
};

}  // namespace otb
