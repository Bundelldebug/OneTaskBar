#include "dock/BarWidgets.h"
#include "dock/WidgetPlacement.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

#include <algorithm>
#include <cmath>

namespace otb {
bool BarWidgets::CheckPlacement(std::string& report) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool ok = true;
    auto check = [&](bool pass, const char* why) {
        report += std::string(pass ? "PASS " : "FAIL ") + why + "\n";
        ok &= pass;
    };
    using IDs = std::vector<std::wstring>;
    auto migrated = WidgetPlacement::Parse(L"SYSTEM, Focus, world, plugin_v2, WORLD");
    check(migrated.Lane(false)==IDs{L"system",L"focus",L"plugin_v2"} && migrated.Lane(true)==IDs{L"world"},
          "legacy System appears once; the world side and unknown widget order survive");
    auto split = WidgetPlacement::Parse(L"focus,MEMORY,world,System,uptime",L"world,system");
    check(split.Lane(false)==IDs{L"focus",L"uptime"} && split.Lane(true)==IDs{L"world",L"system"},
          "when both existed, System keeps its right slot and other widgets do not move");
    auto ramOnly = WidgetPlacement::Parse(L"focus,MEMORY,world,uptime",L"memory,world");
    check(ramOnly.Lane(false)==IDs{L"focus",L"uptime"} && ramOnly.Lane(true)==IDs{L"system",L"world"},
          "Memory-only keeps the exact right-side slot as System");
    auto staleSide = WidgetPlacement::Parse(L"focus,MEMORY,world,uptime",L"system,world");
    check(staleSide.Lane(false)==IDs{L"focus",L"system",L"uptime"} && staleSide.Lane(true)==IDs{L"world"},
          "a stale System-side setting does not override Memory's actual left slot");
    auto off = WidgetPlacement::Parse(L"focus,world");
    check(!off.Enabled(L"system"), "neither widget selected never adds System");
    migrated.SetEnabled(L"studio",true,true);
    migrated.SetEnabled(L"memory",true,false);
    Json written=Json::Object(); written.Set("BarWidgets",Json::Of(std::wstring(L"stay")));
    migrated.Save(written);
    auto back=WidgetPlacement::Read(written);
    check(back.Lane(true)==IDs{L"world",L"studio"} && !back.Enabled(L"memory") && back.Enabled(L"plugin_v2") &&
          written["BarWidgets"].String()==L"stay","retired Memory cannot be reenabled; serialization leaves dock and other widgets untouched");
    check(!back.Move(L"studio",true,L"focus") && !back.Move(L"studio",true,L"studio") && !back.Move(L"world",true,L"studio"),
          "stale and duplicate-position drops do not change the layout");

    Json original;
    if (!data::Load(L"settings.json",original)) return false;
    Json fixture=original;
    auto model=WidgetPlacement::Parse(L"focus,world,uptime",L"");
    model.Save(fixture);
    fixture.Set("CompanionTopBar",Json::Of(true));
    fixture.Set("Animations",Json::Of(false));
    if (!data::Save(L"settings.json",fixture)) return false;
    style::Reload();
    MONITORINFO display{sizeof(display)};
    GetMonitorInfoW(style::DockMonitor(),&display);
    const LONG center=(display.rcMonitor.left+display.rcMonitor.right)/2;
    const LONG top=display.rcMonitor.top+64;
    RECT l{display.rcMonitor.left+18,top,center-40,top+42},r{center+40,top,display.rcMonitor.right-18,top+42};
    {
        BarWidgets left(true,[&](RECT& v){v=l;return true;},Slot::Left);
        BarWidgets right(true,[&](RECT& v){v=r;return true;},Slot::Right);
        left.PairWith(right);
        left.probe=right.probe=true;
        left.Reload(); right.Reload();
        check(left.strip.Visible() && !right.strip.Visible(),"empty destination is absent at rest, without a placeholder HWND");
        int saves=0;
        left.layoutEdited=right.layoutEdited=[&]{++saves;};
        auto point=[](const BarWidgets& bar,const std::string& kind,double fraction) {
            for (const auto& p:bar.pills) if (p.kind==kind)
                return POINT{bar.placed.left+LONG((p.left+p.width*fraction)*bar.strip.Scale()),(bar.placed.top+bar.placed.bottom)/2};
            return POINT{-32000,-32000};
        };
        auto send=[](BarWidgets& source,UINT m,POINT at,WPARAM w=0) {
            ScreenToClient(source.Handle(),&at);
            SendMessageW(source.Handle(),m,w,MAKELPARAM(at.x,at.y));
        };
        auto current=[](bool rightSide) {
            Json j;data::Load(L"settings.json",j);return WidgetPlacement::Read(j).Lane(rightSide);
        };
        const POINT from=point(left,"focus",.5);
        const POINT vacant{r.left+40,(r.top+r.bottom)/2};
        send(left,WM_LBUTTONDOWN,from,MK_LBUTTON);
        send(left,WM_MOUSEMOVE,{from.x+1,from.y},MK_LBUTTON);
        check(!left.dragging && GetCapture()==left.Handle(),"normal press captures its own HWND but click jitter cannot start a drag");
        send(left,WM_MOUSEMOVE,vacant,MK_LBUTTON);
        check(left.dragging && right.guide && right.guide->Visible() && right.guideMark>=0 && left.dragGhost && left.dragGhost->Visible(),
              "crossing real Win32 drag slop shows a pointer ghost and a real insertion guide on the vacant side");
        send(left,WM_LBUTTONUP,vacant);
        check(current(true)==IDs{L"focus"} && current(false)==IDs{L"world",L"uptime"} && saves==1 && !left.card.Visible() &&
              left.dragGhost && !left.dragGhost->Visible() && right.guide && !right.guide->Visible() && GetCapture()!=left.Handle(),
              "drop into a formerly empty right side persists once and opens no actions");
        auto move=[&](BarWidgets& source,const std::string& id,POINT destination, bool cancel=false) {
            const POINT start=point(source,id,.5);send(source,WM_LBUTTONDOWN,start,MK_LBUTTON);
            send(source,WM_MOUSEMOVE,destination,MK_LBUTTON);
            if (cancel) SendMessageW(source.Handle(),WM_CANCELMODE,0,0);
            send(source,WM_LBUTTONUP,destination);
        };
        move(left,"world",point(right,"focus",.1));
        check(current(true)==IDs{L"world",L"focus"} && saves==2,"drop before another right-hand capsule uses its left half");
        move(right,"world",point(right,"focus",.9));
        check(current(true)==IDs{L"focus",L"world"} && saves==3,"same-side drag swaps order without changing the left lane");
        move(right,"world",point(left,"uptime",.1),true);
        move(right,"world",{center,top+100});
        check(current(true)==IDs{L"focus",L"world"} && saves==3 && !right.card.Visible(),
              "cancel, capture loss or release outside both bands never writes or opens");
        move(right,"focus",point(left,"uptime",.1));
        check(current(false)==IDs{L"focus",L"uptime"} && current(true)==IDs{L"world"} && saves==4,
              "right-to-left reorder can target a partially occupied left lane");
        const auto origin=point(right,"world",.5);
        send(right,WM_LBUTTONDOWN,origin,MK_LBUTTON);
        send(right,WM_MOUSEMOVE,point(left,"focus",.1),MK_LBUTTON);
        SetCapture(left.Handle());  // causes WM_CAPTURECHANGED on the originating HWND
        if (GetCapture() == left.Handle()) ReleaseCapture();
        send(right,WM_LBUTTONUP,point(left,"focus",.1));
        check(right.pressedId.empty() && !right.dragging && current(true)==IDs{L"world"} && saves==4,
              "capture transfer aborts the gesture; a stale button-up cannot commit it");
        for (float zoom : {1.f,1.5f}) {
            left.strip.SetZoom(zoom);
            left.Place();
            const auto a=std::find_if(left.pills.begin(),left.pills.end(),[](const Pill& pill){return pill.kind=="focus";});
            const auto b=std::find_if(left.pills.begin(),left.pills.end(),[](const Pill& pill){return pill.kind=="uptime";});
            if (a==left.pills.end() || b==left.pills.end()) {
                check(false,"DPI fixture has two neighboring physical capsules"); continue;
            }
            const LONG x=left.placed.left+LONG((a->left+a->width+b->left)*.5f*left.strip.Scale());
            std::wstring before;int mark=0;
            check(left.DropPosition({x,(l.top+l.bottom)/2},before,mark) && before==L"uptime" && std::abs(mark-x)<=4*left.strip.Scale() &&
                  !left.DropPosition({center,(l.top+l.bottom)/2},before,mark),
                  zoom==1? "100%: a gap inserts between capsules; center controls are not a target" :
                           "150%: physical drop gap and preview caret stay aligned, no overlap with center controls");
        }
        left.strip.SetZoom(1);left.Place();
        auto click=point(left,"focus",.5);
        send(left,WM_LBUTTONDOWN,click,MK_LBUTTON);send(left,WM_LBUTTONUP,{click.x+1,click.y});
        check(left.opened>=0 && left.card.Visible() && saves==4,"a stationary release still opens its widget card, never reorders it");
        BarWidgets recreated(true,[&](RECT& v){v=r;return true;},Slot::Right);
        check(recreated.kinds==std::vector<std::string>{"world"}, "a newly created right strip loads the saved side, not a transient drag model");
        left.Fold();
        left.kinds={"focus","uptime"};
        left.Place();
        if (left.pills.size()==2 && left.pills[1].kind=="uptime") {
            // Normal left lanes are right-aligned: their last capsule has no
            // outward space on the right. Give this synthetic bilateral test
            // enough genuine width on each side, distinct from the constrained
            // World probe below, which checks using every feasible free span.
            const LONG inset=48;
            check(left.compactPlaced.left-left.studioLane.left>=inset,
                  "bilateral fixture has room to move on both sides of the obstacle");
            OffsetRect(&left.compactPlaced,-inset,0);
            left.ApplyStudioReflow();
            const RECT base=left.compactPlaced;
            const RECT first=left.CompactInkArea(left.pills[0]);
            const RECT last=left.CompactInkArea(left.pills[1]);
            auto x=[&](size_t i){ return left.CompactInkArea(left.pills[i]).left; };
            const LONG seam=(first.right+last.left)/2;
            RECT thin{seam,first.top,seam+1,first.bottom};
            InflateRect(&thin, 14, 0);
            left.ReflowFromTopPanel(thin);
            const LONG fromLeft=x(0), fromRight=x(1);
            RECT wide=thin;
            InflateRect(&wide, 14, 0);
            left.ReflowFromTopPanel(wide);
            const RECT movedLeft=left.CompactInkArea(left.pills.front());
            const RECT movedRight=left.CompactInkArea(left.pills.back());
            report+="Bilateral packing: "+std::to_string(first.left)+","+std::to_string(last.left)+" -> "+
                    std::to_string(fromLeft)+","+std::to_string(fromRight)+" -> "+
                    std::to_string(x(0))+","+std::to_string(x(1))+"\n";
            check(fromLeft<first.left && fromRight>last.left && x(0)<fromLeft && x(1)>fromRight &&
                  left.pills.front().visible && left.pills.back().visible &&
                   movedLeft.right<=wide.left && movedRight.left>=wide.right,
                  "external footprint moves actual left and right neighbours farther as it grows");
            left.ReflowFromTopPanel(thin);
            check(x(0)==fromLeft && x(1)==fromRight,
                  "a reversing footprint follows the same geometry without snapping");
            left.ReflowFromTopPanel({});
            check(EqualRect(&base,&left.placed) && x(0)==first.left && x(1)==last.left &&
                  current(false)==IDs{L"focus",L"uptime"} && saves==4,
                  "clear restores exact visible offsets and writes no widget order");
            if(first.left-left.studioLane.left>=32){
                left.studioRetargetFrom["focus"]=float(first.left-30);
                left.studioRetargetProgress=0;
                left.ApplyStudioReflow();
                const LONG held=x(0);
                left.studioRetargetProgress=.5;
                left.ApplyStudioReflow();
                const RECT mid=left.CompactInkArea(left.pills.front());
                POINT hit{(mid.left+mid.right)/2,(mid.top+mid.bottom)/2};
                ScreenToClient(left.Handle(),&hit);
                HRGN region=CreateRectRgn(0,0,0,0);
                const bool hits=region && GetWindowRgn(left.Handle(),region)!=ERROR && PtInRegion(region,hit.x,hit.y);
                if(region)DeleteObject(region);
                left.studioRetargetFrom.clear();
                left.studioRetargetProgress=1;
                left.ApplyStudioReflow();
                check(held==first.left-30 && mid.left>held && mid.left<first.left &&
                      x(0)==first.left && x(1)==last.left && mid.right<=last.left && hits,
                      "native retargeting holds then eases a real displaced neighbour without moving the other hit region");
            }
        } else check(false, "reflow fixture includes two adjacent widget capsules");
        left.Hide();right.Hide();recreated.Hide();

        // Recreate the laptop's 500-DIP right lane at 150%, independent of the
        // main user's real panels and fixed placements.
        fixture.Set("Animations",Json::Of(true));
        if(data::Save(L"settings.json",fixture))style::Reload();
        const LONG width=std::min(LONG(750),display.rcMonitor.right-display.rcMonitor.left-20);
        RECT tight{display.rcMonitor.right-width-12,top,
                   display.rcMonitor.right-12,top+51};
        BarWidgets world(true,[&](RECT& lane){lane=tight;return true;},Slot::Right);
        world.probe=true;
        const float zoom=1.5f*96.f/GetDpiForWindow(world.Handle());
        world.strip.SetZoom(zoom);
        world.card.SetZoom(zoom);
        world.kinds={"world","uptime","storage","focus"};
        world.Place();
        check(world.pills.size()==4 && world.pills.front().kind=="world",
              "150 percent World Time fixture starts with three right-wing neighbours");
        if(world.pills.size()==4){
            const auto base=world.compactPlaced;
            const LONG rest=world.CompactInkArea(world.pills[1]).left;
            world.Open(0);
            FrameClock::Instance().Stop(&world);
            const double pace=std::max(.01,style::Pace());
            world.Step(.152/pace);
            world.Step(.25/pace);
            const auto footprint=world.studioFootprint;
            auto neighbours=[&]{
                for(size_t i=1;i<world.pills.size();++i){
                    const auto& pill=world.pills[i];
                    const RECT box=world.CompactInkArea(pill);
                    RECT overlap{};
                    if(!pill.visible || IntersectRect(&overlap,&box,&world.studioFootprint) ||
                       world.HitWidget({(box.left+box.right)/2,(box.top+box.bottom)/2})!=int(i))return false;
                }
                return true;
            };
            check(!IsRectEmpty(&footprint) && world.CompactInkArea(world.pills[1]).left>rest && neighbours(),
                  "150 percent World popover moves every neighbour, preserving all three real hit targets");
            world.Fold();
            FrameClock::Instance().Stop(&world);
            world.Step(.068/pace);
            const auto reversing=world.studioFootprint;
            world.Open(0);
            FrameClock::Instance().Stop(&world);
            check(EqualRect(&reversing,&world.studioFootprint)&&neighbours(),
                  "reversing World close keeps the exact spring footprint and neighbouring hits");
            world.Step(.42/pace);
            world.Fold();
            FrameClock::Instance().Stop(&world);
            world.Step(.35/pace);
            check(!world.card.Visible() && IsRectEmpty(&world.studioFootprint) &&
                  EqualRect(&base,&world.placed) && world.CompactInkArea(world.pills[1]).left==rest,
                  "finished World close restores the exact right-lane capsule positions");
        }
        world.Hide();

        // NT960 configuration: World and Weather on the left, CPU/RAM on the right.
        const auto nt=WidgetPlacement::Parse(L"world,weather,system",L"system");
        nt.Save(fixture);
        if(data::Save(L"settings.json",fixture))style::Reload();
        left.kinds={"world","weather"};
        right.kinds={"system"};
        left.Place();
        right.Place();
        if(left.pills.size()==2 && right.pills.size()==1){
            const double pace=std::max(.01,style::Pace());
            const auto stableWeather=left.RestAnchor(left.pills[1]);
            const auto stableSystem=right.CompactInkArea(right.pills[0]);
            const auto click=[&](BarWidgets& strip,const RECT& box){
                const POINT p{(box.left+box.right)/2,(box.top+box.bottom)/2};
                send(strip,WM_LBUTTONDOWN,p,MK_LBUTTON);
                send(strip,WM_LBUTTONUP,p);
                FrameClock::Instance().Stop(&strip);
            };
            click(left,left.CompactInkArea(left.pills[0]));
            left.Step(.42/pace);
            check(left.studioKind=="world" && left.card.Visible() && left.pills[1].visible,
                  "NT layout: expanded World leaves the next Weather capsule directly clickable");

            // Simulate a live displacement retained between two spring frames.
            // The click arrives at the real shifted HWND point, then the callback
            // settles the strip before B prepares its backing and endpoint.
            left.pills[1].left-=10.f/left.strip.Scale();
            left.DrawStudioPlate();
            left.Render();
            const auto shifted=left.CompactInkArea(left.pills[1]);
            const POINT down{(shifted.left+shifted.right)/2,(shifted.top+shifted.bottom)/2};
            send(left,WM_LBUTTONDOWN,down,MK_LBUTTON);
            left.ApplyStudioReflow();
            send(left,WM_LBUTTONUP,down);
            FrameClock::Instance().Stop(&left);
            const auto entered=left.studioFootprint;
            check(left.studioKind=="weather" && EqualRect(&left.studioAnchor,&shifted) &&
                  EqualRect(&left.studioRestAnchor,&stableWeather) &&
                  std::abs(entered.left-shifted.left)<=1 && std::abs(entered.right-shifted.right)<=1,
                  "rapid native switch starts at the clicked visible Weather seam but stores its canonical endpoint");
            left.Step(.42/pace);
            const RECT settled=left.studioFootprint;
            const RECT leftWorld=left.CompactInkArea(left.pills[0]);
            const auto stillSystem=right.CompactInkArea(right.pills[0]);
            check(settled.right<=left.studioLane.right && leftWorld.right<=settled.left &&
                  EqualRect(&stableSystem,&stillSystem),
                  "settled Weather stays in its left wing and does not move or cover right System");

            click(right,stableSystem);
            FrameClock::Instance().Stop(&left);
            right.Step(.15/pace);
            const RECT systemOpening=right.studioFootprint;
            left.Step(.35/pace);
            check(right.studioKind=="system" && right.card.Visible() &&
                  !IsRectEmpty(&systemOpening) && EqualRect(&systemOpening,&left.peerFootprint) &&
                  IsRectEmpty(&right.peerFootprint),
                  "retiring Weather releases only its own reservation while System opens");
            right.Fold();
            FrameClock::Instance().Stop(&right);
            right.Step(.45/pace);
            const auto resetWeather=left.CompactInkArea(left.pills[1]);
            click(left,resetWeather);
            left.Step(.42/pace);
            check(EqualRect(&settled,&left.studioFootprint),
                  "Weather clicked from rest and from a displaced World neighbour settles on the exact same screen pixels");
            left.Fold();
            FrameClock::Instance().Stop(&left);
            left.Step(.45/pace);
            check(EqualRect(&stableWeather,&resetWeather) && current(false)==IDs{L"world",L"weather"} &&
                  current(true)==IDs{L"system"},
                  "rapid switches end at the exact saved positions without altering side or order");
        }else check(false,"NT rapid-switch fixture exposes both left and right widgets");
        left.Hide();
        right.Hide();
    }
    data::Save(L"settings.json",original.IsNull()?Json::Object():original);
    style::Reload();
    return ok;
}
} // namespace otb
