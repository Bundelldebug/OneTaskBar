#pragma once
#include "shell/AppWindows.h"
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
    std::function<void()> opened;
    void AppsChanged();
    void RedrawIfVisible() { if (surface.Visible()) Render(); }
    std::function<RECT()> sourceBounds;
    // Actual compact slot in screen pixels. Empty when the optional companion band is hidden.
    std::function<RECT()> companionBounds;
    // The checks: these instead of the PC's own windows.
    void ProbeWindows(std::vector<AppWindow> sample) {
        open = std::move(sample);
        Rebuild();
    }
    void ProbeFiles(std::vector<FoundFile> sample) {
        KillTimer(surface.Handle(), 78);  // the file search must not replace them
        if (fileCancel) *fileCancel = true;
        ++fileGeneration;
        files = std::move(sample);
        filesReady = layoutDirty = true;
        Render();
        ResizeToResults();
    }
    size_t FoundWindows() const { return windows.size(); }
    static bool CheckCompanionPalette(std::string& report, const std::wstring& folder);

private:
    std::vector<uint8_t> qr;  // the answer's code, a byte for each cell; empty for another answer
    int qrSide = 0;
    void DrawQr(ID2D1DeviceContext* context, const D2D1_RECT_F& box) const;
    const wchar_t* AnswerTitle() const;
    const wchar_t* AnswerHint() const;
    enum Kind { kTitle, kApp, kSetting, kRecent, kRecentRemove, kWeb, kFile, kWindow, kPicture, kText, kSeparator, kCard, kClearRecent, kAnswer, kTry };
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
    friend struct FeatureChecks;
    void Content(ID2D1DeviceContext* context) override;
    D2D1_RECT_F fieldBox{};
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        box = fieldBox;
        corner = (box.bottom - box.top) / 2;
        return true;
    }
    void DrawSharedBar(ID2D1DeviceContext* context, const D2D1_RECT_F& box) override;
    bool SharedSearchBar(D2D1_RECT_F& box) const override {
        if (width > 120 && height > 80) {
            const bool reference = ReferenceSearch();
            const float fh = reference ? 38.f : 44.f;
            const float sw = reference ? std::min(284.f, width - 48.f) : std::max(220.f, std::min(620.f, width - 76.f));
            const float top = height - (reference ? 8.f : 16.f) - fh;
            box = D2D1::RectF((width - sw) * .5f, top, (width + sw) * .5f, top + fh);
            return true;
        }
        if (fieldBox.right > fieldBox.left && fieldBox.bottom > fieldBox.top) {
            box = fieldBox;
            return true;
        }
        return false;
    }
    bool Back() override;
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
    std::vector<AppWindow> open, windows;  // every window when the panel opened, and those the question matches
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
    LauncherPanel* openedFrom = nullptr;
    std::shared_ptr<std::atomic<bool>> fileCancel;
    unsigned fileGeneration = 0;

    void LayoutCardRows(float& width, const float& padding, const float& titleGap, float& titleHeight, auto& card);
    float PlaceCardLabels(float& width, const float& padding, auto& ordinary, float& top);
    void PlaceCardPictures(float& width, const float& padding, auto& card);
    void FitCardColumns(float& width, const bool& reference, const float& padding, const float& titleGap,
        const float& rowHeight, float& inner, float& y, float& titleHeight, auto& card);
    void DrawCloseAction(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, float& right);
    void DrawThumbnailMark(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, auto& item, D2D1_RECT_F& bounds,
        bool& chosen, bool& over, const bool& lightRef);
    void DrawResultMark(ID2D1DeviceContext*& context, D2D1_RECT_F& bounds, bool& chosen, bool& over, const bool& lightRef,
        float& radius);
    void DrawSearchField(ID2D1DeviceContext*& context, const bool& reference, const D2D1_COLOR_F& ink,
        D2D1_COLOR_F& soft, const float& fieldHeight, float& fieldTop, D2D1_RECT_F& box, auto& brush);
    void MarkMatch(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& line, const D2D1_COLOR_F& ink) const;
    void DrawOpenWindow(ID2D1DeviceContext* context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& soft, float scale, const Item& item, const D2D1_RECT_F& bounds);
    // The right-click menu of a found file or window.
    void FileMenu(const FoundFile& file);
    void WindowMenu(const AppWindow& window);
    void DrawWindowItem(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& scale,
        auto& item, D2D1_RECT_F& bounds, auto& highlight);
    void DrawReferenceEdge(ID2D1DeviceContext*& context, const bool& reference, const D2D1_COLOR_F& ink, float& scale,
        auto& item, D2D1_RECT_F& bounds, auto& highlight);
    void DrawEditChip(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft,
        const D2D1_COLOR_F& inactive, auto& item, D2D1_RECT_F& bounds, auto& highlight);
    void ApplyResultInset(ID2D1DeviceContext*& context, const bool& reference, const D2D1_COLOR_F& ink);
    void DrawSearchChip(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& inactive,
        D2D1_RECT_F& bounds, auto& highlight);
    void DrawImageChip(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& inactive,
        auto& item, D2D1_RECT_F& bounds, auto& highlight);
    void DrawChipBackground(ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& inactive,
        auto& item, D2D1_RECT_F& bounds, auto& highlight, auto& chip);
    void MoveSearchSelection(WPARAM& key, auto& rectOf);
    bool ActivateSelectedResult(WPARAM& wParam);
    static void CaptureSearchInk(const std::wstring& folder, auto& check, auto& pump, auto& panel,
        const float& dockHeight);
    static void PumpSearchFrames();
    static void CheckSearchOrigin(auto& check, auto& pump, auto& panel, const LONG& half, const RECT& source,
        RECT& origin);
    static void CheckSearchDrawing(auto& panel, auto& bar, int& invokes, int& handbacks, bool& held);
    static void CheckSearchSample(auto& check, auto& panel, auto& plateProbe);
    static void CheckFinderOrigin(auto& pump, auto& panel, RECT& origin);
    static void CheckFinderReturn(std::string& report, auto& check, auto& panel, auto& bar,
        const RECT& upper, int& handbacks, bool& held, HWND& key);
    bool DrawCardRows(auto& item, ID2D1DeviceContext*& context, const bool& reference, const bool& upperFinder,
        const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& brush, float& scale, D2D1_RECT_F& bounds, auto& highlight);
    bool DrawRecentRows(auto& item, ID2D1DeviceContext*& context, const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft,
        const D2D1_COLOR_F& inactive, D2D1_RECT_F& bounds, auto& highlight);
    void DrawSearchItem(ID2D1DeviceContext*& context, const bool& reference, const bool& upperFinder,
        const D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, const D2D1_COLOR_F& inactive, auto& brush, float& top,
        float& bottom, float& left, float& scale);
    static void CheckUpperFinder(std::string& report, auto& check, auto& pump, auto& fixture, auto& panel,
        auto& bar);
    static bool ExerciseCompanionSearch(std::string& report, const std::wstring& folder, bool& passed, auto& check,
        auto& pump);
};

}  // namespace otb
