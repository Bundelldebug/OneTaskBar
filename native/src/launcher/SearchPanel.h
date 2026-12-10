#pragma once
#include "search/SearchCommand.h"
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "search/SearchData.h"
#include "search/SettingsCatalog.h"
#include "ui/ScrollView.h"
#include "ui/TextField.h"

namespace otb {

// The native search (the C# SearchWindow, non-Dex): "검색" with "앱 화면" and close at the top, the question field at
// the bottom, and between them cards: with no question the recommended apps, recent searches and topic settings; with
// one the matching apps, settings, files and pictures, and the web. Arrow keys move between results and Enter opens.
class SearchPanel : public LauncherPanel {
public:
    SearchPanel();
    static bool CheckRecentUI();
    ~SearchPanel() override;
    // Opens with this question already typed (from Start or all apps), or empty.
    void OpenWith(const std::wstring& query, LauncherPanel* from = nullptr);
    void OpenFromUpperFinder(const RECT& source);
    std::function<void(const RECT&)> finderFootprint;
    std::function<void(ID2D1DeviceContext*,D2D1_RECT_F,float)> paintFinder;
    void SetAppScreen(std::function<void()> action) { appScreen = std::move(action); }
    std::function<RECT()> sourceBounds;
    // Actual compact slot in screen pixels. Empty when the optional companion band is hidden.
    std::function<RECT()> companionBounds;
    static bool CheckCompanionPalette(std::string& report, const std::wstring& folder);

private:
    enum Kind { kTitle, kApp, kSetting, kRecent, kRecentRemove, kWeb, kFile, kPicture, kText, kSeparator, kCard, kClearRecent, kAnswer };
    struct Item {
        Kind kind;
        int id;  // hit-test id; 0 for decoration
        D2D1_RECT_F rect;  // in content coordinates (before scrolling)
        std::wstring text, detail;
        int index = -1;  // into the lists below
    };
    enum Hot : int { kAppScreen = 10, kClose = 11, kField = 12, kClearHistory = 14, kBase = 1000 };

    void CompanionResumed()override;
    bool EndsAtStatusRight()const override{return true;}
    bool OwnsStatusFace()const override{return true;}
    bool TunedPlate(ID2D1DeviceContext*,const D2D1_RECT_F&,float)const override;
    bool Blurred()const override;
    float BackdropBlur()const override;
    void PaintBorrowedStatusInk(ID2D1DeviceContext*,const D2D1_RECT_F&,float,float)const override;
    void StatusFaceVisible(const RECT&,const RECT& drawn)override{if(finderFootprint)finderFootprint(drawn);}
    void Load() override;
    void Leaving() override;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float w, float h, float sw, float sh, const D2D1_RECT_F& work) override;
    bool SolidPlate(D2D1_COLOR_F& color) const override;
    bool ReferenceSearch() const;
    bool FromCompanionHome() const;
    float CompanionAnchorWidth() const override;
    RECT companionSlot{};
    float ViewHeight() const;
    friend struct ReferenceUiChecks;
    void Content(ID2D1DeviceContext* context) override;
    D2D1_RECT_F fieldBox{};
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        box = fieldBox;
        corner = (box.bottom - box.top) / 2;
        return true;
    }
    void Pressed(int id) override;
    void Context(int id) override;
    bool Plain(int id) const override { return id == kField; }
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;

    void Rebuild();
    void LayoutCards(float width);
    void OpenResult(int id);
    void Launch(const std::function<void()>& action, const std::wstring& fallback);
    void Navigate(WPARAM key);
    void StartFileSearch();
    void ScrollTo(float target);

    TextField field;
    std::vector<CatalogApp> catalog;
    SearchHistory history;
    std::vector<const CatalogApp*> apps;
    std::vector<const SearchSetting*> settings;
    std::vector<FoundFile> files;
    bool filesReady = false, filesFailed = false;
    std::wstring query;
    search::Command command;  // a sum, timer or focus session the question asks for
    std::vector<Item> items;
    bool layoutDirty = true;
    float layoutWidth = -1;
    std::vector<int> navigation;  // ids in reading order
    int selected = -1;
    float contentHeight = 0, scroll = 0, scrollTarget = 0;
    Tween offset;
    // Oriel's search (its video): the panel takes the height of what it found, easing to it as the results change.
    Tween heightMotion;
    float shownHeight = 0;  // 0: the full height
    float FitHeight();
    void ResizeToResults();
    ScrollView viewer{17};  // the C# viewer's bar keeps the system width
    bool Pointer(UINT message, float x, float y) override;
    std::function<void()> appScreen;
    std::shared_ptr<std::atomic<bool>> fileCancel;
    unsigned fileGeneration = 0;
};

}  // namespace otb
