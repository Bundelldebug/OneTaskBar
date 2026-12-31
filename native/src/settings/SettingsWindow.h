#pragma once
#include <optional>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "settings/SettingsBlocks.h"
#include "settings/SettingsLayout.h"

namespace otb {
namespace access {
struct Part;
}

// Settings with the shared C# preference format: flat categories/search on the left and related control cards on
// the right. The Fluid appearance and motion follow the selected UI version.
class SettingsWindow {
public:
    SettingsWindow();
    ~SettingsWindow();
    void Open();
    // Reads settings.json again and redraws (something else changed a setting).
    void Reload();
    // Shows a line at the bottom of the window.
    void Say(const std::wstring& text) {
        status = text;
        Render();
    }
    // Runs `work` on the window's thread; safe to call from a worker.
    void Post(std::function<void()> work);
    // Returns a posting closure that remains safe to call after this window is destroyed.
    std::function<void(std::function<void()>)> Poster() const;
    // A setting was changed and saved (its name in settings.json).
    std::function<void(const std::string& key)> changed;
    // The app's side of the pages (see settings::Host).
    std::function<std::wstring(const std::string& name, int value)> action;
    std::function<bool(const std::string& name)> state;
    std::function<void(const std::wstring& place, std::function<void(const std::wstring&)> done)> place;
    std::function<void(bool betas, std::function<void(const std::wstring&)> done)> update;
    // `report`: a line to show, and whether it is the last one.
    std::function<void(std::function<void(const std::wstring&, bool done)> report)> install;
    // --panel-probe: shows a page scrolled to `scroll`, in the dark or light palette (-1 follows the setting).
    bool ProbePage(int index, float scroll);
    void ProbeChoose(int index) { Choose(index); }
    int ProbePages() const { return int(sections.size()); }
    Json ProbeControls();  // messages to this own fixture window only, isolated data required
    Json ProbeNavigation();
    static bool CheckWindow();
    // The window's visibility, minimized state, or restored state changed (for dock refresh).
    std::function<void()> visibilityChanged;
    HWND Handle() const { return surface.Handle(); }
    void Hide();
    void Minimize();

private:
    static bool CheckMotion();
    void Place();
    void LoadSavedSize();
    void SaveWindowSize();
    void ApplyWindowBounds(const RECT& bounds, bool isMaximized);
    void ToggleMaximize();
    int ResizeEdgeAt(float x, float y) const;
    void UpdateResize();
    float BodyBottom() const { return windowHeight - settings::layout::kBottomMargin; }
    float ListBottom() const { return windowHeight - settings::layout::kBottomMargin; }
    float ContentRight(bool hasScroll) const { return windowWidth - (hasScroll ? settings::layout::kContentRightScrolling : settings::layout::kContentRight); }
    float CornerRadius() const { return maximized ? 0.f : settings::layout::kWindowCorner; }
    // The window's own buttons, counted from the right edge.
    D2D1_RECT_F ChromeRect(int index) const {
        using namespace settings::layout;
        const float right = windowWidth - kChromeRight - float(index) * (kChromeSize + kChromeGap);
        return D2D1::RectF(right - kChromeSize, kChromeTop, right, kChromeTop + kChromeSize);
    }
    D2D1_RECT_F CloseRect() const { return ChromeRect(0); }
    D2D1_RECT_F MaximizeRect() const { return ChromeRect(1); }
    D2D1_RECT_F MinimizeRect() const { return ChromeRect(2); }
    void Render();
    void Left(ID2D1DeviceContext* context);
    void Right(ID2D1DeviceContext* context);
    // A page's title and card at `scroll`, into `spots`; returns the height of the whole page.
    float Page(ID2D1DeviceContext* context, int index, float scroll, std::vector<settings::Spot>& spots);
    void DropDown(ID2D1DeviceContext* context);
    void Edges(ID2D1DeviceContext* context, const D2D1_RECT_F& view, float offset, float extent);
    const std::vector<int>& Matches() const;
    void RebuildSearchIndex();
    void RefreshMatches();
    void RefreshAppearance();
    bool SectionShown(int index) const;
    bool SectionEmpty(int index) const;
    int SectionIndex(const std::wstring& name) const;
    void Choose(int index);
    void Navigate(int index);
    void Back();
    int RootOf(int index) const;
    std::wstring PathFor(int index, bool includeSelf) const;
    float Destinations(ID2D1DeviceContext* context, const settings::Section& section, float y, float right,
                       std::vector<settings::Spot>& into);
    float VersionPicker(ID2D1DeviceContext* context, float y, float right, std::vector<settings::Spot>& into);
    void FinishSearch();
    void Search();
    void Animate();
    void Dismiss();
    void PreparePlate();
    void ShowMotion();
    void Focus(TextField* field);
    bool FieldMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    const settings::Spot* HitTest(float x, float y) const;
    void Hover(const settings::Spot* spot);
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);

    // SettingsKeys.cpp
    void OfferAccess();
    std::vector<const settings::Spot*> Stops() const;
    static bool IsDropLine(const settings::Key& key);
    std::vector<access::Part> AccessParts();
    void PressKey(settings::Key key);
    bool ScrollPage(float by);
    void StepKeyed(int by);
    bool KeyedMessage(WPARAM key);
    void ForgetKeyed();
    void DrawKeyed(ID2D1DeviceContext* context);
    settings::Key keyed{nullptr, 0}, comboFrom{nullptr, 0};
    std::map<settings::Key, int> partIds;
    bool named = false;
    static void CheckKeys(auto& fixture, auto& record);

    Surface surface;
    struct PostGate {
        std::mutex mutex;
        HWND handle = nullptr;
    };
    std::shared_ptr<PostGate> postGate = std::make_shared<PostGate>();
    settings::Prefs prefs;
    settings::Host host;
    std::vector<settings::Section> sections;
    settings::ViewState view;
    settings::Palette palette{};
    settings::PaintCache paintCache;
    bool paintCacheEnabled = true;  // disabled only by the isolated paired benchmark
    std::vector<settings::Spot> spots;
    TextField search;
    TextField* focused = nullptr;
    std::wstring status, query;
    struct SearchEntry {
        std::wstring title, canonicalTitle, keywords, words, initials;
    };
    std::vector<SearchEntry> searchIndex;
    std::vector<int> matching;
    // Single settings for the search list: the block to show (an expander's child shows its expander opened).
    struct SettingHit {
        int section;
        const settings::Block* block;
        const settings::Block* expander;
        std::wstring title, place, folded, foldedPlace, initials;
    };
    std::vector<SettingHit> settingIndex;
    std::vector<int> settingMatches;
    bool locating = false;
    int locateTries = 0;
    void Jump(const SettingHit& hit);
    bool versionPreview = false;

    int page = 0, previous = -1;
    std::vector<float> sectionScroll;
    double turning = 0;      // seconds into the page change
    float previousScroll = 0;
    bool forward = true;
    Tween pageScroll, listScroll;
    float pageExtent = 0, listExtent = 0;

    settings::Key hover{nullptr, 0}, down{nullptr, 0};
    std::function<void(float, bool)> dragging;
    bool tracking = false, running = false, preparing = false;
    bool plateDirty = true;
    double opening = 1, closing = -1;
    float shownOpacity = -1, closeFrom = 1;
    float windowWidth = settings::layout::kWidth, windowHeight = settings::layout::kHeight;
    bool maximized = false;
    RECT restoreRect{};
    float restoreWidth = settings::layout::kWidth, restoreHeight = settings::layout::kHeight;
    int resizeEdge = 0;
    POINT resizeAnchor{};
    RECT resizeStart{};

    static void CheckMotionSpeed(auto& fixture, bool& passed, auto& frames, auto& record, auto& window, bool& fluid,
        auto& capture);
    static void CheckSearchTransition(auto& fixture, auto& record, auto& window, bool& fluid, auto& capture);
    static void SaveSettingsFrame(bool& passed, auto& frames, auto& window, const wchar_t*& name);
    static bool RestoreMotionFixture(auto& original, bool& passed, auto& checks, auto& frames, auto& record);
    static void CheckFluidArrival(auto& record, bool& fluid, auto& capture, auto& rightTargets);
    static void CheckPageTransition(auto& record, auto& capture, auto& rightTargets);
    void DrawNavigationRow(ID2D1DeviceContext*& context, float& right, auto& painter, float& y);
    void DrawPaletteSearch(ID2D1DeviceContext*& context);
    void DrawDestinationRow(ID2D1DeviceContext*& context, auto& section, float& y, const float& rowHeight,
        auto& visible, const D2D1_RECT_F& box, auto& painter);
    void MatchSearchTerm(auto& variants);
    void AddSearchHit(auto& variants);
    void CheckVersionPreview(auto& record, auto& click, auto& find);
    void CheckSearchReturn(auto& record, auto& click, int layout);
    Json CheckRemovedService(auto& checks, auto& original, auto& record, auto& click, auto& find,
        const int& launcher);
    bool FindControlBounds(auto& key);
    void CheckListedPage(auto& record, auto& click);
    void PumpNavigation();
    void HandleFluidPointer();
    void CheckMultiwordSearch(auto& record, auto& click, auto& find, const int& widgets);
    Json ProbeSearchSuggestions(auto& checks, auto& record);
    void ProbeTouchSlider(auto& record, auto& savedOpacity, auto& slider);
    void ProbeVersionSwitch(auto& record, auto& click, auto& block);
    void ProbeTextInput(auto& record, auto& block);
    bool MapControlBox(auto& key);
    settings::Block* FindSectionBlock(auto& kind, const wchar_t*& title, float& scroll);
    bool AnimatePageMotion(double& seconds, bool& moving);
    void DrawWindowChrome(ID2D1DeviceContext*& context);
    void HandleComboView();
    bool ActivateSettingsSpot(float& x, float& y);
    bool ApplyScrollStep(WPARAM& wParam, LPARAM& lParam, float& scale);
    bool FocusSettingsField(float& x, float& y);
    bool TrackSettingsPointer(float& x, float& y);
    bool HandleHeaderPress(LPARAM& lParam, LRESULT& result, float& scale);
    bool RouteControlInput(LPARAM& lParam, LRESULT& result, float& scale);
    void RestorePageScroll();
    static void CaptureSettingsScene(bool& passed, auto& scenes, auto& window, int& page);
    static void CheckRetainedLayout(bool& passed, auto& scenes, bool& cacheBounded, bool& hiddenReleased);
    static bool CheckSeparateWindow(auto& check);
    static void CheckSettledTargets(auto& fixture, bool& passed, auto& frames, auto& record);
    std::optional<bool> HandleWindowPointer(UINT& message, LPARAM& lParam, LRESULT& result, float& scale, float& x, float& y);
    std::optional<bool> HandleWindowActions(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale, float& x,
        float& y);
    std::optional<bool> HandleTextAndDisplay(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result);
};

}  // namespace otb
