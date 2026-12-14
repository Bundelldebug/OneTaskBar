#include "launcher/SearchPanel.h"
#include "dock/TopBar.h"

#include <algorithm>
#include <cmath>

#include "PanelProbe.h"
#include "activity/OrielActivities.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
void SearchPanel::CaptureSearchInk(const std::wstring& folder, auto& check, auto& pump, auto& panel,
    const float& dockHeight) {
    panel.field.SetText(L"18% of 240");
    pump(500);
    check(panel.command.type == search::Command::Sum && std::abs(panel.command.value - 43.2) < .001 &&
          panel.navigation.size() == 2 && !panel.fileCancel, "percentage yields the answer plus the real web fallback, without a file scan");
    RECT ink{};
    auto capture = [&](const wchar_t* name) {
        if (!panel.VisibleFootprint(ink)) return false;
        // Capture only our panel's inner footprint, not the overshoot guard or surrounding desktop.
        InflateRect(&ink, -int(std::ceil(17 * panel.surface.Scale())), -int(std::ceil(8 * panel.surface.Scale())));
        MapWindowPoints(HWND_DESKTOP, panel.Handle(), reinterpret_cast<POINT*>(&ink), 2);
        return SaveProbePart(panel.Handle(), ink, folder + name);
    };
    check(capture(L"\\native-companion-calculator.png"), "captures the settled calculator in the shared search panel");
    panel.field.SetText(L"timer 10 min");
    pump(420);
    const float content = panel.height;
    check(panel.command.type == search::Command::Timer && panel.navigation.size() == 2 &&
          content <= dockHeight && panel.fieldBox.top > content / 2, "ten-minute command keeps the standard search field layout");
    check(capture(L"\\native-companion-timer.png"), "captures the countdown action before handoff");
    LRESULT result{};
    panel.Extra(WM_KEYDOWN, VK_RETURN, 0, result);
    activity::Item item;
    check(activity::oriel::CurrentCountdown(item) && item.running && item.total == 600 && item.seconds > 595,
          "Enter starts the real ten-minute activity once, not just a visual label");
    pump(650);
}

void SearchPanel::PumpSearchFrames() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
    Sleep(4);
}

void SearchPanel::CheckSearchOrigin(auto& check, auto& pump, auto& panel, const LONG& half, const RECT& source,
    RECT& origin) {
    panel.HideNow();
    origin = source;
    panel.openWithoutFocus = true;
    panel.OpenWith(L"");
    RECT seed{};
    const bool seeded = panel.VisibleFootprint(seed);
    pump(700);
    RECT rest{};
    check(panel.FromCompanionHome() && panel.VisibleFootprint(rest) && std::abs(rest.top - source.top) < 3 &&
          std::abs(rest.left + rest.right - 2 * half) < 5,
          "Home search opens on the capsule seam");
    check(seeded && seed.right - seed.left < rest.right - rest.left && seed.bottom - seed.top < rest.bottom - rest.top,
          "the Home capsule expands into the search panel");
}

void SearchPanel::CheckSearchDrawing(auto& panel, auto& bar, int& invokes, int& handbacks, bool& held) {
    bar.openUpperFinder=[&](const RECT& source){
        ++invokes;panel.openWithoutFocus=true;panel.OpenFromUpperFinder(source);
    };
    panel.finderFootprint=[&](const RECT& drawn){
        if(held&&IsRectEmpty(&drawn))++handbacks;
        held=!IsRectEmpty(&drawn);bar.ReflowFromFinder(drawn);
    };
    panel.paintFinder=[&](auto*c,D2D1_RECT_F box,float a){bar.PaintFinderInk(c,box,a);};
}

void SearchPanel::CheckSearchSample(auto& check, auto& panel, auto& plateProbe) {
    plateProbe.Place(0,0,40,40);
    bool sampled=false,overridePlate=true;
    plateProbe.Draw([&](auto* dc){sampled=true;overridePlate=panel.TunedPlate(dc,{0,0,40,40},12);});
    D2D1_COLOR_F solid{};
    check(panel.IsOwnedStatusFace()&&sampled&&!overridePlate&&!panel.SolidPlate(solid)&&panel.Blurred()&&panel.BackdropBlur()==-1,
          "upper Finder uses Quick Settings panel gray and panel blur, independent of dock tint and icon-only mode");
}

void SearchPanel::CheckFinderOrigin(auto& pump, auto& panel, RECT& origin) {
    panel.companionBounds = [&origin] { return origin; };
    panel.openWithoutFocus = true;
    KeepOnDeactivate(true);
    panel.OpenWith(L"");
    pump(700);
}

void SearchPanel::CheckFinderReturn(std::string& report, auto& check, auto& panel, auto& bar, const RECT& upper,
    int& handbacks, bool& held, HWND& key) {
    RECT returned=bar.UpperFinderBounds();
    report+="Finder return: visible="+std::to_string(panel.Visible())+" held="+std::to_string(held)+
            " handbacks="+std::to_string(handbacks)+" keyVisible="+std::to_string(IsWindowVisible(key)!=FALSE)+
            " sourceX="+std::to_string(upper.left)+" returnedX="+std::to_string(returned.left)+"\n";
    check(!panel.Visible()&&!held&&handbacks==1&&IsWindowVisible(key)&&EqualRect(&upper,&returned),
          "Finder close hands the original compact surface back once");
}

void SearchPanel::CheckUpperFinder(std::string& report, auto& check, auto& pump, auto& fixture, auto& panel,
    auto& bar) {
    // The fixed-position round trip must not inherit media or a Home activity
    // from the installed desktop (those legitimately resize and repack Home).
    bar.probe=true;bar.media={};bar.activities.clear();bar.Layout();pump(500);
    const auto upper=bar.UpperFinderBounds(), home=bar.CompanionSlotBounds();
    check(!IsRectEmpty(&upper)&&upper.right<home.left, "real Finder widget is on the left of Home");
    int invokes=0,handbacks=0;bool held=false;
    CheckSearchDrawing(panel, bar, invokes, handbacks, held);
    // Use this fixture's exact source surface, never send input to the real desktop.
    HWND key=bar.UpperFinderWindowForCheck();
    auto click=[&]{if(key){RECT local{};GetClientRect(key,&local);auto at=MAKELPARAM(local.right/2,local.bottom/2);
        SendMessageW(key,WM_LBUTTONDOWN,MK_LBUTTON,at);SendMessageW(key,WM_LBUTTONUP,0,at);}};
    click();RECT from{};bool seen=panel.VisibleFootprint(from);
    check(invokes==1&&held&&seen&&std::abs(from.left-upper.left)<=2&&std::abs(from.right-upper.right)<=2&&
          std::abs(from.top-upper.top)<=2&&std::abs(from.bottom-upper.bottom)<=2&&!IsWindowVisible(key),
          "owned upper Finder click morphs from the pressed physical face without duplicate icon");
    pump(650);
    // Ask the actual presentation route which plate and blur it will draw. A dock override
    // can turn gray panels transparent in Icons Only mode; Quick uses the normal panel pass.
    Surface plateProbe(L"One TaskBar upper Finder material check",true,false);
    CheckSearchSample(check, panel, plateProbe);
    panel.field.SetText(L"2+2");pump(650);
    check(panel.field.Focused()&&panel.command.type==search::Command::Sum&&panel.command.value==4,
          "moved upper shortcut uses the actual editable native search and calculator");
    panel.Close();pump(30);panel.OpenFromUpperFinder(upper);pump(650);
    check(held&&handbacks==0&&panel.field.Focused()&&panel.field.Shown()==L"2+2",
          "reversing a live Finder close keeps the query and reacquires typing focus without handing back twice");
    panel.Close();pump(700);
    CheckFinderReturn(report, check, panel, bar, upper, handbacks, held, key);
    fixture.Set("Animations",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();
    click();RECT snap{};
    check(held&&panel.VisibleFootprint(snap)&&snap.right-snap.left>upper.right-upper.left&&!IsWindowVisible(key),
          "reduced-motion Finder takes ownership immediately");
    panel.Close();
    check(!held&&handbacks==2&&IsWindowVisible(key)&&!panel.Visible(),"reduced-motion Finder restores its key synchronously");
    panel.finderFootprint={};panel.paintFinder={};bar.openUpperFinder={};
    KeepOnDeactivate(false);
}

bool SearchPanel::ExerciseCompanionSearch(std::string& report, const std::wstring& folder, bool& passed, auto& check,
    auto& pump) {
    Json saved;
    if (!data::Load(L"settings.json", saved)) return false;
    Json fixture = saved;
    fixture.Set("CompanionTopBar", Json::Of(true));
    fixture.Set("Animations", Json::Of(true));
    if (!data::Save(L"settings.json", fixture)) return false;
    style::Reload();
    {
        SearchPanel panel;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(style::DockMonitor(), &info);
        const LONG half = (info.rcMonitor.left + info.rcMonitor.right) / 2;
        const RECT source{half - 84, info.rcMonitor.top + 7, half + 84, info.rcMonitor.top + 33};
        RECT origin{};
        CheckFinderOrigin(pump, panel, origin);
        const auto dockField = panel.fieldBox;
        const auto dockWidth = panel.width;
        const auto dockHeight = panel.height;
        const auto dockItems = panel.items.size();
        check(!panel.FromCompanionHome() && panel.field.Focused() && dockField.top > dockHeight / 2,
              "ordinary search keeps the standard field and text focus");
        CheckSearchOrigin(check, pump, panel, half, source, origin);
        check(panel.width == dockWidth && panel.height == dockHeight && panel.items.size() == dockItems &&
              panel.fieldBox.left == dockField.left && panel.fieldBox.top == dockField.top && panel.field.Focused(),
              "the same search layout and seeded focus are used from Home and dock");
        CaptureSearchInk(folder, check, pump, panel, dockHeight);
        check(!IsWindowVisible(panel.Handle()) && !FrameClock::Instance().Running(&panel.heightMotion),
              "timer handoff returns the search surface to the bar and retires the resize clock");
        activity::oriel::StopCountdown();
        panel.HideNow();
        TopBar bar(false);
        CheckUpperFinder(report, check, pump, fixture, panel, bar);
    }
    data::Save(L"settings.json", saved.IsNull() ? Json::Object() : saved);
    style::Reload();
    return passed;
}

bool SearchPanel::CheckCompanionPalette(std::string& report, const std::wstring& folder) {
    // Isolated native fixture only. Never open windows or write history/settings in a regular session.
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool ok = true;
    auto check = [&](bool pass, const char* name) {
        report += std::string(pass ? "PASS " : "FAIL ") + name + "\n";
        ok = ok && pass;
    };
    auto pump = [](int ms) {
        const auto end = GetTickCount64() + ms;
        do {
            PumpSearchFrames();
        } while (GetTickCount64() < end);
    };
    return ExerciseCompanionSearch(report, folder, ok, check, pump);
}
}  // namespace otb
