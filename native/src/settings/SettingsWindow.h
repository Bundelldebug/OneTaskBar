#pragma once
#include <functional>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "settings/SettingsBlocks.h"

namespace otb {

// The C# settings window (WelcomeWindow with SettingsPages): "설정", the UI version card and the category list with
// the search pill on the left, the chosen page on the right. It writes the C# settings.json.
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
    int ProbePages() const { return int(sections.size()); }
    Json ProbeControls();  // messages to this own fixture window only, isolated data required
    static bool CheckWindow();
    HWND Handle() const { return surface.Handle(); }
    void Hide();

private:
    void Place();
    void Render();
    void Left(ID2D1DeviceContext* context);
    void Right(ID2D1DeviceContext* context);
    // A page's title and card at `scroll`, into `spots`; returns the height of the whole page.
    float Page(ID2D1DeviceContext* context, int index, float scroll, std::vector<settings::Spot>& spots);
    void DropDown(ID2D1DeviceContext* context);
    void Edges(ID2D1DeviceContext* context, const D2D1_RECT_F& view, float offset, float extent);
    std::vector<int> Matches() const;
    bool SectionShown(int index) const;
    void Choose(int index);
    void Search();
    void Animate();
    void Focus(TextField* field);
    bool FieldMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    const settings::Spot* HitTest(float x, float y) const;
    void Hover(const settings::Spot* spot);
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);

    Surface surface;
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

    int page = 0, previous = -1;
    double turning = 0;      // seconds into the page change
    float previousScroll = 0;
    bool forward = true;
    Tween pageScroll, listScroll;
    float pageExtent = 0, listExtent = 0;

    settings::Key hover{nullptr, 0}, down{nullptr, 0};
    std::function<void(float, bool)> dragging;
    bool tracking = false, running = false, preparing = false;
};

}  // namespace otb
