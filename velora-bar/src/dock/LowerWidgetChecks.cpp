#include "dock/BarWidgets.h"
#include "dock/Dock.h"
#include "dock/LowerWidgetLane.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

#include <set>

namespace otb {
void BarWidgets::CheckLowerDock(auto& expect, RECT& intersection) {
    Dock dock(false);
    dock.SetAutoHide(false);
    BarWidgets bar(false,[&](RECT& free) { return dock.LowerWidgetLane(free); });
    bar.probe = true;
    bar.kinds = {"system","weather","world","uptime","focus","storage"};
    dock.lowerLaneChanged = [&]{ bar.LowerLaneChanged(); };
    dock.ReserveLowerWidgets(bar.MinimumLane());
    bar.Place();
    RECT first{};
    GetWindowRect(dock.StatusWindow(),&first);
    dock.SetMediaInside(250);
    RECT changed{}, strip{};
    GetWindowRect(dock.StatusWindow(),&changed);
    GetWindowRect(bar.Handle(),&strip);
    expect(changed.left<first.left && bar.strip.Visible() && !IntersectRect(&intersection,&strip,&changed),
        "actual status HWND widens without overlapping the visible widget HWND in the same dispatch");
    bar.Open(0);
    RECT card{};
    GetWindowRect(bar.card.Handle(),&card);
    expect(bar.card.Visible() && card.right<=changed.left && !IntersectRect(&intersection,&card,&changed), "expanded lower card stops before the physical tray");
    dock.SetMediaInside(10);
    GetWindowRect(dock.StatusWindow(),&changed);
    GetWindowRect(bar.Handle(),&strip);
    expect(bar.strip.Visible() && !IntersectRect(&intersection,&strip,&changed), "after releasing tray space, lower pins are still visible");
    bar.Hide();
    dock.lowerLaneChanged = nullptr;
}

void BarWidgets::CheckLowerLane(auto& expect, RECT& lane, RECT& intersection) {
    bool within = true;
    int samples = 0;
    for (int dpi : {96,120,144,192,240}) for (LONG width : {640L,1024L,1280L,1920L,2560L,3840L}) {
        for (LONG statusWidth : {160L, 335L, width-45}) for (bool top : {false,true}) {
            const LONG x = -width, bottom = 900, h = MulDiv(44,dpi,96), gap = MulDiv(12,dpi,96);
            const RECT screen{x,0,0,bottom};
            LONG y = top ? gap : bottom-gap-h;
            const RECT status{-statusWidth,y,-gap,y+h}, expanding{std::max(x,-statusWidth-130),y,-gap,y+h};
            RECT apps{x+48,y,x+width/2,y+h}, bigger=apps;
            bigger.right+=75;
            const bool valid = lower_widgets::Resolve(screen, apps, status, bigger, expanding, apps, true, top, dpi, lane);
            within &= valid && lane.left >= screen.left && lane.right <= screen.right && lane.right > lane.left;
            within &= !IntersectRect(&intersection,&lane,&status) && !IntersectRect(&intersection,&lane,&expanding)
                   && !IntersectRect(&intersection,&lane,&apps) && !IntersectRect(&intersection,&lane,&bigger);
            if (lane.top == y) within &= lane.right <= expanding.left-gap && lane.left >= bigger.right+gap;
            ++samples;
        }
    }
    expect(within && samples == 180, "180 widths/DPI/negative-origin/expanded-tray/top+bottom cases: zero intersections");
    // Use the geometry sampled from the owner's actual 2560px workspace. Covers fractional scales above, too.
    const RECT screen{0,0,2560,1440}, apps{739,1384,1821,1428}, status{2252,1384,2548,1428};
    expect(lower_widgets::Resolve(screen,apps,status,apps,status,apps,false,false,96,lane) &&
        lane.left == 1833 && lane.right == 2240 && lane.top == status.top, "2560px desktop measurement preserves a 12px margin at each end");
}

bool BarWidgets::SendWidgetPointer(auto& lower, auto& location, const HWND& widget, auto& send, const char*& kind,
    POINT& target, UINT& cancel) {
    POINT start{};
    if(!location(kind,.5f,start)) return false;
    send(WM_LBUTTONDOWN,start,MK_LBUTTON);
    send(WM_MOUSEMOVE,target,MK_LBUTTON);
    const bool started=lower.dragging;
    if(cancel) SendMessageW(widget,cancel,0,0);
    send(WM_LBUTTONUP,target);
    return started;
}

bool BarWidgets::CheckOverflowPage(bool& passed, auto& expect, RECT& controlsLane, auto& lower, auto& saved,
    auto& upperUnchanged, auto& location, const HWND& widget, auto& send, int& edits, const int& afterReorder) {
    // DPI-scaled narrow band plus physical messages to the +N capsule.
    controlsLane.left=controlsLane.right-LONG(134*lower.strip.Scale());
    lower.Place();
    POINT more{};
    const auto page=lower.pageOffset;
    const bool moreFound=location("more",.5f,more);
    if(moreFound){
        send(WM_LBUTTONDOWN,more,MK_LBUTTON);
        send(WM_LBUTTONUP,more);
    }
    expect(moreFound&&lower.pageOffset!=page&&!lower.dragging&&GetCapture()!=widget&&!lower.card.Visible()&&
        saved()["BarWidgets"].String()==L"world,focus,uptime,future_widget"&&upperUnchanged(saved())&&edits==afterReorder,
        "a physical +N click pages the narrow strip instead of starting a drag or editing settings");
    lower.Hide();
    return passed;
}

void BarWidgets::SetLowerFixture(auto& controls) {
    controls.Remove("ShowLowerBarWidgets");
    controls.Set("Animations",Json::Of(false));
    controls.Set("BarWidgets",Json::Of(std::wstring(L"focus,world,uptime,future_widget")));
    controls.Set("TopBarWidgets",Json::Of(std::wstring(L"storage,system")));
    controls.Set("TopBarWidgetsLeft",Json::Of(std::wstring(L"storage")));
    controls.Set("TopBarWidgetsRight",Json::Of(std::wstring(L"system")));
}

void BarWidgets::CheckClickThreshold(auto& expect, auto& lower, auto& saved, auto& upperUnchanged, auto& changeMaster,
    auto& send, POINT& focus) {
    send(WM_LBUTTONDOWN,focus,MK_LBUTTON);
    send(WM_MOUSEMOVE,{focus.x+1,focus.y},MK_LBUTTON);
    expect(!lower.dragging,"one-pixel wobble stays a click");
    send(WM_LBUTTONUP,{focus.x+1,focus.y});
    expect(lower.opened>=0&&lower.card.Visible()&&saved()["BarWidgets"].String()==L"focus,world,uptime,future_widget",
        "a short click opens its widget card without changing saved order");
    expect(changeMaster(false)&&!lower.strip.Visible()&&!lower.card.Visible()&&lower.MinimumLane()==0&&
        saved()["BarWidgets"].String()==L"focus,world,uptime,future_widget"&&upperUnchanged(saved()),
        "explicit off hides the strip and open card, reserves zero lane, and preserves both saved layouts");
}

void BarWidgets::CheckWorldReorder(auto& expect, auto& lower, auto& saved, auto& upperUnchanged, const HWND& widget,
    POINT& focus, auto& drag) {
    using IDs = std::vector<std::string>;
    expect(drag("world",focus)&&saved()["BarWidgets"].String()==L"world,focus,uptime,future_widget"&&upperUnchanged(saved())&&
        lower.kinds==IDs{"world","focus","uptime"}&&!lower.dragging&&GetCapture()!=widget&&!lower.card.Visible()&&
        (!lower.guide||!lower.guide->Visible())&&(!lower.dragGhost||!lower.dragGhost->Visible()),
        "a real captured drag drops before the neighbor, updates only the lower order and clears drag visuals");
    lower.Reload();
    expect(lower.kinds==IDs{"world","focus","uptime"},"lower reorder survives settings reload");
}

bool BarWidgets::CheckMasterSwitch(auto& expect, auto& lower, auto& saved, auto& upperUnchanged, auto& changeMaster,
    const HWND& widget, auto& send, POINT& focus, POINT& world) {
    send(WM_LBUTTONDOWN,focus,MK_LBUTTON);
    send(WM_MOUSEMOVE,world,MK_LBUTTON);
    const bool wasDragging=lower.dragging;
    expect(changeMaster(false),"master change is saved while lower HWND has capture");
    send(WM_LBUTTONUP,world);
    expect(wasDragging&&!lower.dragging&&GetCapture()!=widget&&!lower.strip.Visible()&&lower.MinimumLane()==0&&
        saved()["BarWidgets"].String()==L"world,focus,uptime,future_widget"&&upperUnchanged(saved()),
        "disabling mid-drag invalidates stale button-up and does not write new order");
    if(!changeMaster(true)) return true;
    return false;
}

bool BarWidgets::CheckWorldAndUptime(auto& expect, RECT& controlsLane, auto& lower, auto& saved, auto& upperUnchanged,
    auto& location, const HWND& widget, POINT& world, auto& drag, int& edits, const int& afterReorder) {
    if(!location("world",.15f,world)) return true;
    expect(drag("uptime",world,WM_CANCELMODE)&&drag("uptime",{world.x,controlsLane.top-55})&&
        saved()["BarWidgets"].String()==L"world,focus,uptime,future_widget"&&upperUnchanged(saved())&&
        edits==afterReorder&&!lower.card.Visible()&&!lower.dragging&&GetCapture()!=widget,
        "cancel or release outside the lower band leaves order untouched and opens no card");
    return false;
}

bool BarWidgets::ExerciseLowerWidgets(bool& passed, auto& expect, auto& lowerKey, RECT& controlsLane, auto& lower,
    auto& originalOrder, auto& saved, auto& upperUnchanged, auto& changeMaster) {
    auto location=[&](const char* kind,float fraction,POINT& result) {
        for (const auto& p:lower.pills) if(p.kind==kind) {
            result={lower.placed.left+LONG((p.left+p.width*fraction)*lower.strip.Scale()),(lower.placed.top+lower.placed.bottom)/2};
            return true;
        }
        return false;
    };
    const HWND widget=lower.Handle();
    DWORD owner=0;
    GetWindowThreadProcessId(widget,&owner);
    if (!widget || owner!=GetCurrentProcessId()) return false;
    auto send=[&](UINT msg,POINT p,WPARAM key=0) {
        ScreenToClient(widget,&p);
        SendMessageW(widget,msg,key,MAKELPARAM(p.x,p.y));
    };
    expect(!saved().Has(lowerKey)&&lower.strip.Visible()&&lower.MinimumLane()>0&&lower.kinds==originalOrder,
        "absent master defaults to on and displays the configured lower widgets");
    POINT focus{},world{};
    if(!location("focus",.5f,focus)||!location("world",.15f,world)) return false;
    CheckClickThreshold(expect, lower, saved, upperUnchanged, changeMaster, send, focus);
    expect(changeMaster(true)&&lower.strip.Visible()&&lower.MinimumLane()>0&&lower.kinds==originalOrder,
        "re-enabling restores the configured lower order");
    auto drag=[&](const char* kind,POINT target,UINT cancel=0) {
        return SendWidgetPointer(lower, location, widget, send, kind, target, cancel);
    };
    if(!location("focus",.15f,focus)||!location("world",.5f,world)) return false;
    int edits=0; lower.layoutEdited=[&]{++edits;};
    CheckWorldReorder(expect, lower, saved, upperUnchanged, widget, focus, drag);
    const int afterReorder=edits;
    if (CheckWorldAndUptime(expect, controlsLane, lower, saved, upperUnchanged, location, widget, world, drag, edits, afterReorder)) return false;
    if(!location("uptime",.5f,focus)) return false;
    if (CheckMasterSwitch(expect, lower, saved, upperUnchanged, changeMaster, widget, send, focus, world)) return false;
    return CheckOverflowPage(passed, expect, controlsLane, lower, saved, upperUnchanged, location, widget, send, edits, afterReorder);
}

bool BarWidgets::CheckLowerControls(bool& ok, auto& expect, Json& original) {
    // Exercise the actual lower widget HWND, not direct calls to Open/EndDrag.
    auto controls = original.IsNull() ? Json::Object() : original;
    SetLowerFixture(controls);
    constexpr auto lowerKey="ShowLowerBarWidgets";
    if (!data::Save(L"settings.json",controls)) return false;
    style::Reload();
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(style::DockMonitor(),&monitor)) return false;
    const RECT host=monitor.rcMonitor;
    RECT controlsLane{host.left+30,host.bottom-120,host.right-30,host.bottom-70};
    BarWidgets lower(false,[&](RECT& free){free=controlsLane;return true;});
    lower.probe=true;
    lower.Reload();
    using IDs = std::vector<std::string>;
    const IDs originalOrder{"focus","world","uptime"};
    auto saved=[] {
        Json value; data::Load(L"settings.json",value); return value;
    };
    auto upperUnchanged=[&](const Json& state) {
        return state["TopBarWidgets"].String() == controls["TopBarWidgets"].String() &&
               state["TopBarWidgetsLeft"].String() == controls["TopBarWidgetsLeft"].String() &&
               state["TopBarWidgetsRight"].String() == controls["TopBarWidgetsRight"].String();
    };
    auto changeMaster=[&](bool enabled) {
        auto state=saved(); state.Set(lowerKey,Json::Of(enabled));
        if (!data::Save(L"settings.json",state)) return false;
        style::Reload(); lower.Reload(); return true;
    };
    return ExerciseLowerWidgets(ok, expect, lowerKey, controlsLane, lower, originalOrder, saved, upperUnchanged, changeMaster);
}

bool BarWidgets::CheckLowerPager(bool& ok, auto& expect, RECT& intersection, Json& original) {
    data::Load(L"settings.json", original);
    struct Restore {
        Json original;
        ~Restore() { data::Save(L"settings.json",original);style::Reload(); }
    } restore{original.IsNull()?Json::Object():original};
    auto settings = original;
    settings.Set("ShowLowerBarWidgets",Json::Of(true));
    settings.Set("DexDesktop",Json::Of(false));
    settings.Set("DockAlignLeft",Json::Of(true));
    settings.Set("DockEdge",Json::Of(3.));
    data::Save(L"settings.json",settings);
    style::Reload();
    {
        CheckLowerDock(expect, intersection);
    }
    RECT fixed{200,350,334,388};
    BarWidgets pager(false,[&](RECT& free){free=fixed;return true;});
    pager.probe = true;
    pager.kinds = {"system","weather","world","uptime","focus","storage"};
    pager.Place();
    std::set<std::string> reached;
    bool bounded = true;
    for (size_t k=0;k<pager.kinds.size();++k) {
        RECT r{};
        GetWindowRect(pager.Handle(), &r);
        bounded &= pager.strip.Visible() && r.left >= fixed.left && r.right <= fixed.right;
        for (const auto& item:pager.pills) if (item.kind!="more") reached.insert(item.kind);
        if(pager.pills.size()<2 || pager.pills.back().kind!="more") break;
        pager.Open(pager.pills.size()-1);
    }
    expect(bounded && reached.size()==pager.kinds.size(), "every configured lower widget is reachable from the narrow strip without widening it");
    pager.Hide();
    return CheckLowerControls(ok, expect, original);
}

bool BarWidgets::CheckLower(std::string& out) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool ok = true;
    auto expect = [&](bool value, const char* description) {
        out += std::string(value ? "PASS " : "FAIL ") + description + "\n";
        ok &= value;
    };
    Json original;
    RECT lane{}, intersection{};
    CheckLowerLane(expect, lane, intersection);
    return CheckLowerPager(ok, expect, intersection, original);
}
} // namespace otb
