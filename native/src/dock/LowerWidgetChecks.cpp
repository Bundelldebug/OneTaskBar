#include "dock/BarWidgets.h"
#include "dock/Dock.h"
#include "dock/LowerWidgetLane.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

#include <set>

namespace otb {
bool BarWidgets::CheckLower(std::string& out) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool ok = true;
    auto expect = [&](bool value, const char* description) {
        out += std::string(value ? "PASS " : "FAIL ") + description + "\n";
        ok &= value;
    };
    RECT lane{}, intersection{};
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

    Json original;
    data::Load(L"settings.json", original);
    auto settings = original;
    settings.Set("DexDesktop",Json::Of(false));
    settings.Set("DockAlignLeft",Json::Of(true));
    settings.Set("DockEdge",Json::Of(3.));
    data::Save(L"settings.json",settings);
    style::Reload();
    {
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
    data::Save(L"settings.json", original);
    style::Reload();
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
    return ok;
}
} // namespace otb
