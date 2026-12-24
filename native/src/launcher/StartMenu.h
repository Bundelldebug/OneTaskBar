#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "launcher/FolderName.h"
#include "launcher/LauncherField.h"
#include "launcher/AdaptiveLauncher.h"
#include "ui/DockLook.h"
#include "ui/MediaCard.h"
#include "system/AudioWatcher.h"
#include "launcher/TileDrag.h"
#include "shell/PhoneCompanion.h"
#include "shell/StartData.h"
#include "shell/RecentDocuments.h"

namespace otb {

// The native Start menu (the C# StartWindow): a 940-wide glass panel above the dock with the search field, the pinned
// apps (six columns, eighteen to a page, folders), the recent documents, a footer (user folder, documents, phone,
// settings, power) and on the right the Phone Link pane.
class StartMenu : public AdaptiveLauncher {
public:
    StartMenu();
    ~StartMenu() override;
    std::function<void()> openOutput;
    // Comes back in the place of a page that had taken its outline over, on the pin page or folder it was left at.
    void ReturnFrom(LauncherPanel& page);
    // "모든 앱  ›" and the search field hand over to these.
    void SetAllApps(std::function<void()> action) { allApps = std::move(action); }
    void SetSettings(std::function<void()> action) { settings = std::move(action); }
    // The search field: an empty press opens the search window, typed text is handed over to it.
    void SetSearch(std::function<void(const std::wstring&)> action) { search = std::move(action); }
    // Decodes the icons it will show on a background thread, so the first open does not wait for them.
    void Warm();
    void AppsChanged();
    void RedrawIfVisible() { if (surface.Visible()) Render(); }
    // --panel-probe: the first folder opened with its name being edited, then the tile menu of the shown tile `index`
    // (modal until the probe cancels it). False when there is no folder.
    bool ProbeFolder(bool edit);
    static bool CheckPhoneSetting();
    void ProbeMenu(int index) { Context(kTiles + index); }
    // --panel-probe: a tile held over another, without input.
    void ProbeDrag(size_t from, size_t to, bool combine) { drag.Probe(from, to, combine); }
    void ProbeDragEnd() { drag.Cancel(); }
    // --panel-probe: the "더 보기" page of recent items.
    void ProbeRecent() {
        ShowRecent(true);
    }

private:
    enum Hot : int {
        kSearch = 1,
        kAllApps = 2,
        kFolderBack = 3,
        kRecentMore = 4,
        kFolderName = 5,
        kUser = 10,
        kTools = 11,  // 11..14: documents, phone, settings, power
        kPhoneReload = 20,
        kPhoneShortcut = 21,  // 21..24: messages, calling, photos, file transfer
        kPhoneScreen = 25,
        kPhoneOpen = 26,
        kTiles = 100,
        kRecent = 300,
    };

    void Load() override;
    void LoadHome();
    D2D1_SIZE_F NaturalSize() override;
    bool TunedPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, float radius) const override {
        return dock_look::PaintStart(context, shape, radius);
    }
    bool Blurred() const override { return dock_look::StartBlurred(); }
    float BackdropBlur() const override { return dock_look::StartBlur(); }
    void Content(ID2D1DeviceContext* context) override;
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        box = searchField.drawn;
        corner = (box.bottom - box.top) / 2;
        return true;
    }
    void DrawSharedBar(ID2D1DeviceContext* context, const D2D1_RECT_F& box) override {
        const auto own = searchField.drawn;
        searchField.Draw(context, box);
        searchField.drawn = own;
    }
    bool SharedSearchBar(D2D1_RECT_F& box) const override {
        if (searchField.drawn.right > searchField.drawn.left && searchField.drawn.bottom > searchField.drawn.top) {
            box = searchField.drawn;
            return true;
        }
        if (width > 60) {
            const float inset = std::max(0.f, width - mainWidth);
            const bool wide = phoneEnabled && width - inset >= (mediaColumn ? 740.f : 830.f);
            box = D2D1::RectF(24 + inset, 23, width - (wide ? sideWidth + 24.f : 24.f), 67);
            return true;
        }
        return false;
    }
    void Pressed(int id) override;
    // StartWindow.PinMenu: the app menu and the folder entries (launcher/FolderMenu).
    void Context(int id) override;
    bool Enabled(int id) const override;
    bool Plain(int id) const override { return id == kSearch || id == kFolderName; }
    bool Back() override;
    void Leaving() override {
        EndLayout();
        drag.Cancel();
        CommitName();
    }
    bool Pointer(UINT message, float x, float y) override;
    void StartPlayback();
    void StopPlayback();
    static constexpr float sideWidth = 278, sideMargin = 18, sideRadius = 27;
    void FitPlayback(float baseWidth);
    D2D1_RECT_F SidePane(bool left) const;
    void DrawPlayback(ID2D1DeviceContext* context, const D2D1_RECT_F& card);
    bool PlaybackMessage(UINT message, WPARAM timer);
    bool PlaybackCommand(int id);
    enum { Output = 80, Shuffle, Previous, Play, Next, Seek, Fold, Art };
    std::unique_ptr<MediaSession> playback;
    std::unique_ptr<AudioWatcher> audio;
    MediaSession::State track;
    MediaCard player{{Output, Shuffle, Previous, Play, Next, Seek, Fold, Art}, 89};
    bool folded = false, resuming = false;
    float mainLeft = 24, mainWidth = 662;
    float mediaColumn = 0;
    void Wheel(int delta) override;
    input::TouchScroll TouchScrolling() const override { return input::TouchScroll::Pages; }
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;

    // Opens a folder (empty: back to the top) and puts its name in the heading field.
    void OpenFolder(const std::wstring& key);
    // The folder name gives the keyboard back, renaming when changed.
    void CommitName();
    void EditName();

    void DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& button);
    void DrawRecent(ID2D1DeviceContext* context, const RecentItem& item, const D2D1_RECT_F& button);
    void DrawPhone(ID2D1DeviceContext* context, const D2D1_RECT_F& pane);
    void PowerMenu();
    // ShowRecentPage: up to 24 recent items in place of the pins; "‹ 뒤로" or Escape returns.
    void ShowRecent(bool value);
    void DrawRecentPage(ID2D1DeviceContext* context, float top, float right);
    bool moreRecent = false;
    int recentRow = 0, recentRows = 0;  // the first row shown on that page, and how many fit
    const std::vector<StartTile>& Current() const;
    const std::wstring& NameOf(const StartTile& tile) const;

    std::vector<StartTile> tiles;
    std::vector<RecentItem> recent;
    RecentDocuments documents;
    std::map<std::wstring, std::wstring> names;  // shell display names by key
    std::wstring openFolder;
    int page = 0;
    float homeHeight = 620;
    PhoneSnapshot phone;
    bool phoneEnabled = true;
    Com<ID2D1Bitmap> phoneImage;
    std::function<void()> allApps;
    std::function<void()> settings;
    std::function<void(const std::wstring&)> search;
    LauncherField searchField;
    FolderName folderName;
    TileDrag drag;
    // The pins read again after a change; the open folder stays while it still exists.
    void ReloadTiles();

    void DrawStartHeader(ID2D1DeviceContext*& context, bool& wide, float& right, float& y);
    void DrawFolderBack(ID2D1DeviceContext*& context, float& right, float& y);
    void DrawUserFooter(ID2D1DeviceContext*& context, float& right);
    void DrawStartPage(ID2D1DeviceContext*& context, float& right, float& y, auto& list);
    void DrawPhoneBody(ID2D1DeviceContext*& context, D2D1_RECT_F& inner, float& width);
    void DrawPhoneStatus(ID2D1DeviceContext*& context, D2D1_RECT_F& inner, float& centerX, float& y);
    void DrawPhoneFrame(ID2D1DeviceContext*& context, float& centerX, float& y);
    bool SelectStartTile(int& id);
    void FindPhoneRoute(int& id);
    void ActivatePhoneScreen(int& id);
    static void CheckPhoneRow(bool& passed, auto& cases, auto& start, float& fullWidth, float& compactWidth,
        size_t& fullSpots, size_t& compactSpots, int& step);
    static Json PhoneRow(StartMenu& start, int step, ULONGLONG openMs, bool valid);
    static void CheckMediaPane(StartMenu& start, int step, bool& passed, Json& row);
    bool HandleStartNavigation(int& id);
};

}  // namespace otb
