#include "dock/CompanionClock.h"
#include "dock/TopBar.h"
#include "dock/CompanionHomeContent.h"
#include "launcher/DetailPanel.h"
#include "dock/MediaDrop.h"
#include "desktop/FullscreenMedia.h"
#include "gfx/FrameClock.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "ui/MediaCard.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "PanelProbe.h"
#include "dock/CompanionCapture.h"
#include "dock/BarWidgets.h"
#include "gfx/ProbeScreen.h"
#include <dwmapi.h>
#include <algorithm>
namespace otb {
namespace {
void Settle(DWORD ms);

struct SavedPixels {
    Com<IWICFormatConverter> pixels;
    UINT width=0,height=0;
    explicit SavedPixels(const std::wstring& path) {
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        auto* wic=Graphics::Instance().Wic();
        if(!wic||FAILED(wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.Put()))||
           FAILED(decoder->GetFrame(0,frame.Put()))||FAILED(frame->GetSize(&width,&height))||
           FAILED(wic->CreateFormatConverter(pixels.Put()))||FAILED(pixels->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,
               WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeMedianCut)))pixels.Reset();
    }
    COLORREF At(int x,int y)const{
        BYTE bgra[4]{};
        const WICRect point{x,y,1,1};
        if(!pixels||x<0||y<0||UINT(x)>=width||UINT(y)>=height||FAILED(pixels->CopyPixels(&point,4,4,bgra)))return CLR_INVALID;
        return RGB(bgra[2],bgra[1],bgra[0]);
    }
};

// A composite of only this probe's own top-level surfaces over an opaque test wallpaper.
bool Scene(const std::vector<HWND>& windows,HWND central,int depth,const std::wstring& path,COLORREF* palette=nullptr,POINT sample={},COLORREF* glyph=nullptr,POINT glyphAt={}){
    RECT monitorArea{};MONITORINFO monitor{sizeof(monitor)};
    if(!GetMonitorInfoW(MonitorFromWindow(central,MONITOR_DEFAULTTONEAREST),&monitor))return false;
    monitorArea=monitor.rcMonitor;
    const int width=monitorArea.right-monitorArea.left,height=std::min(depth,int(monitorArea.bottom-monitorArea.top-123));
    if(height<=0)return false;
    constexpr int offset=104;
    Surface matte(L"One TaskBar - reference comparison",true,false);
    matte.Place(monitorArea.left,monitorArea.top+offset,width,height);
    matte.Draw([](ID2D1DeviceContext* dc){dc->Clear(D2D1::ColorF(0x494E51));});
    matte.Show();
    std::vector<std::pair<HWND,RECT>> placed;
    for(const auto window:windows){
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);RECT p{};
        if(pid!=GetCurrentProcessId()||!IsWindowVisible(window)||!GetWindowRect(window,&p))continue;
        placed.push_back({window,p});
        SetWindowPos(window,HWND_TOPMOST,p.left,p.top+offset,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    }
    // Windows.UI.Composition submits the resized visual on the queue, not just DwmFlush.
    const auto deadline=GetTickCount64()+180;
    do {
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_TIMER)continue;
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        DwmFlush();Sleep(8);
    }while(GetTickCount64()<deadline);
    HDC dc=probe_screen::Read();
    const COLORREF pixel=dc?GetPixel(dc,monitorArea.left+4,monitorArea.top+offset+height-4):CLR_INVALID;
    if(palette && dc)*palette=GetPixel(dc,sample.x,sample.y+offset);
    if(glyph && dc)*glyph=GetPixel(dc,glyphAt.x,glyphAt.y+offset);
    if(dc)ReleaseDC(nullptr,dc);
    // If the opaque fixture did not present, don't save a single pixel of the real desktop.
    const bool ok=pixel==RGB(0x49,0x4E,0x51) && (path.empty() || SaveProbePart(matte.Handle(),{0,0,width,height},path));
    for(const auto& [window,p]:placed)SetWindowPos(window,HWND_TOPMOST,p.left,p.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    matte.Hide();
    return ok;
}

void Settle(DWORD milliseconds) {
    const auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active())
            FrameClock::Instance().Tick();
        Sleep(8);
    }
}
}
void TopBar::CheckDockReference(std::string& report, auto& expect, auto& bar, auto& pieces, RECT& initial, HWND& center,
    COLORREF& closedColor) {
    // Compare both glass tints on the same neutral matte. DWM can retain the
    // real background of a moved HWND, so turn off live backdrop for this comparison only.
    Surface dockReference(L"One TaskBar - owned dock plate comparison", true, true);
    dockReference.UseMonitorDpi(MonitorFromWindow(center, MONITOR_DEFAULTTONEAREST));
    const float scale = dockReference.Scale();
    const int offset = int(std::lround(48 * scale));
    dockReference.Place(initial.left, initial.top + offset,
                        initial.right - initial.left, initial.bottom - initial.top);
    const D2D1_RECT_F face{0, 0, bar.glanceDrawWidth, 34};
    dock_look::ConfigureBackdrop(dockReference);
    dockReference.SetGlassShape(face, 17);
    dockReference.DrawPlate([&](ID2D1DeviceContext* dc) { material::DockPlate(dc, face, 17); });
    dockReference.SetBackdropHidden(true);
    bar.glance->SetBackdropHidden(true);
    bar.glance->Draw([](ID2D1DeviceContext*){}); // isolate the material from the animated foreground
    dockReference.Show();
    auto comparison = pieces;
    comparison.push_back(dockReference.Handle());
    POINT compactAt{(initial.left + initial.right) / 2, initial.top + int(std::lround(5 * scale))};
    POINT dockAt{compactAt.x, compactAt.y + offset};
    COLORREF dockColor = CLR_INVALID;
    const bool captured = Scene(comparison, center, int(90 * scale), L"", &closedColor, compactAt, &dockColor, dockAt);
    bar.DrawGlance(); // restore the dock's configured live backdrop
    report += "DARK compact/dock green: " + std::to_string(GetGValue(closedColor)) + " / " +
              std::to_string(GetGValue(dockColor)) + "\n";
    const auto difference = std::max({std::abs(int(GetRValue(closedColor)) - GetRValue(dockColor)),
                                       std::abs(int(GetGValue(closedColor)) - GetGValue(dockColor)),
                                       std::abs(int(GetBValue(closedColor)) - GetBValue(dockColor))});
    expect(captured && closedColor != CLR_INVALID && dockColor != CLR_INVALID && difference <= 16,
           "real pixels: idle circular Home and dock share the dark tint on the same matte");
}

void TopBar::CheckCompactControlSpacing(std::string& report, auto& expect, auto& bar, auto& capture, auto& wide,
    const float& old, auto& originalRows) {
    const auto round=capture();
    bar.glanceOldWidth=old;
    bar.glanceAccent.phase=.15;
    bar.DrawGlance();
    const auto mid=capture();
    const auto ordered=[](const auto& p) {
        return p.left.right<=p.clock.left && p.clock.right<=p.home.left &&
               p.home.right<=p.controls.left && p.controls.right<=p.right.left;
    };
    const auto width=[](const RECT& rect){return rect.right-rect.left;};
    const auto describe=[&](const auto& p) {
        return std::to_string(width(p.home))+"/"+std::to_string(p.left.right)+"/"+
               std::to_string(p.clock.right)+"/"+std::to_string(p.controls.left)+"/"+
               std::to_string(p.right.left);
    };
    report+="Compact packing (width / left wing / clock / controls / right wing): "+
            describe(wide)+" -> "+describe(mid)+" -> "+describe(round)+"\n";
    expect(ordered(wide)&&ordered(mid)&&ordered(round) &&
           width(wide.home)>width(mid.home) && width(mid.home)>width(round.home) &&
           std::abs(width(round.home)-std::lround(34*bar.glance->Scale()))<=1 &&
           wide.clock.right<mid.clock.right && mid.clock.right<round.clock.right &&
           wide.controls.left>mid.controls.left && mid.controls.left>round.controls.left &&
           wide.left.right<mid.left.right && mid.left.right<round.left.right &&
           wide.right.left>mid.right.left && mid.right.left>round.right.left,
           "actual clock, fixed controls and both widget wings follow intermediate compact Home spring bounds");
    const RECT bell=bar.CompanionControlBounds(true);
    expect(!IsRectEmpty(&bell) && bell.left>=mid.controls.left && bell.right<=mid.controls.right,
           "the relocated status clock keeps its Notifications hit bounds");
    bar.glanceAccent.phase=1;
    bar.glanceRows=originalRows;
    bar.glanceKey=L"@media";
    bar.DrawGlance();
    const auto returned=capture();
    expect(EqualRect(&wide.clock,&returned.clock)&&EqualRect(&wide.controls,&returned.controls)&&
           EqualRect(&wide.left,&returned.left)&&EqualRect(&wide.right,&returned.right),
           "the reverse compact transition restores the real wide positions exactly");
}

void TopBar::CheckThemeAction(auto& expect, auto& bar, HWND& center, auto& face, std::wstring& opened,
    int& bellNotices, auto& centerOf) {
    using namespace companion_home;
    LRESULT ignored{};
    std::vector<std::wstring> invoked;
    bar.invokeHomeQuickAction=[&](const std::wstring& key){invoked.push_back(key);};
    for(const auto id:{Id::Theme,Id::Mute}){
        auto point=centerOf(id);
        bar.ReferenceHomeMessage(WM_LBUTTONDOWN,0,point,ignored);
        bar.ReferenceHomeMessage(WM_LBUTTONUP,0,point,ignored);
    }
    expect(invoked==std::vector<std::wstring>{L"theme",L"mute"} && bar.referenceVolumePreview<0 &&
           bar.referenceBrightnessPreview<0,"separate dark-mode and mute Quick actions invoke once and never enter slider drag");
    bar.invokeHomeQuickAction={};
    const auto brightPoint=centerOf(Id::Brightness);
    bar.ReferenceHomeMessage(WM_LBUTTONDOWN,0,brightPoint,ignored);
    expect(bar.referenceBrightnessPreview>=49 && bar.referenceBrightnessPreview<=51 &&
           !bar.homeBrightness,"brightness uses its live slider geometry and never opens hardware in the fixture");
    bar.ReferenceHomeMessage(WM_LBUTTONUP,0,brightPoint,ignored);
    expect(bar.referenceBrightness==62 && bar.referenceBrightnessPreview<0,
           "fixture release clears brightness preview without changing the physical display");
    bar.ReferenceHomeMessage(WM_LBUTTONDOWN,0,centerOf(Id::Wifi),ignored);
    bar.ReferenceHomeMessage(WM_MOUSELEAVE,0,0,ignored);
    bar.ReferenceHomeMessage(WM_LBUTTONUP,0,centerOf(Id::Notices),ignored);
    expect(opened.empty()&&!bellNotices&&bar.HomeInMotion()&&GetCapture()!=center,
        "press, leave and release on a different row invokes neither destination");
    for(Id target:{Id::Wifi,Id::Bluetooth}){
        if(!bar.HomeInMotion())bar.ReturnToCompanionHome();
        const auto b=face.Area(target);
        const float scale=bar.glance->Scale();
        const auto point=MAKELPARAM(int(std::lround((14+Mid(b.left,b.right))*scale)),int(std::lround(Mid(b.top,b.bottom)*scale)));
        LRESULT result{};
        opened.clear();
        bar.ReferenceHomeMessage(WM_LBUTTONDOWN,0,point,result);
        bar.ReferenceHomeMessage(WM_LBUTTONUP,0,point,result);  // direct call on the fixture; never real input
        expect(!bar.HomeInMotion() && opened == Page(target) && !bellNotices,
            "home shortcut handles its drawn location and closes before navigating");
    }
}

bool TopBar::CheckDetailFootprint(auto& bar, auto& referenceWidgets, auto& rightWidgets, const RECT& footprint) {
    bar.ReflowFromHomeDetail(footprint);
    if(!EqualRect(&bar.homeDetailFootprint,&footprint))return false;
    if(IsRectEmpty(&footprint))return true;
    for(HWND piece:{bar.left->Handle(),bar.right->Handle(),referenceWidgets.Handle(),rightWidgets.Handle()}){
        RECT window{},overlap{};
        if(!IsWindowVisible(piece) || !GetWindowRect(piece,&window) ||
           !IntersectRect(&overlap,&window,&footprint))continue;
        // A constrained control can retire its native region even
        // while its backing HWND is kept alive for the return flight.
        HRGN mask=CreateRectRgn(0,0,0,0);
        if(!mask)return false;
        OffsetRect(&overlap,-window.left,-window.top);
        const bool painted=GetWindowRgn(piece,mask)==ERROR || RectInRegion(mask,&overlap);
        DeleteObject(mask);
        if(painted)return false;
    }
    RECT free{};
    if(bar.CompanionWidgetLane(free) && free.right>footprint.left)return false;
    if(bar.CompanionWorldLane(free) && free.left<footprint.right)return false;
    return true;
}

void TopBar::CheckExpandedNoticeItem(auto& expect, auto& bar, auto& notice, LRESULT& ignored) {
    using namespace companion_home;
    const auto point=[&](D2D1_RECT_F area,float dx,float dy){
        const float scale=bar.glance->Scale();
        return MAKELPARAM(int(std::lround((14+Mid(area.left,area.right)+dx)*scale)),
            int(std::lround((Mid(area.top,area.bottom)-bar.referenceScroll+dy)*scale)));
    };
    const auto drag=[&](D2D1_RECT_F area,float dx,float dy){
        bar.ReferenceHomeMessage(WM_LBUTTONDOWN,0,point(area,0,0),ignored);
        bar.ReferenceHomeMessage(WM_MOUSEMOVE,MK_LBUTTON,point(area,dx,dy),ignored);
        bar.ReferenceHomeMessage(WM_LBUTTONUP,0,point(area,dx,dy),ignored);
    };
    const auto item=std::find_if(bar.homeNoticeSpots.begin(),bar.homeNoticeSpots.end(),[](const auto& spot){
        return spot.targets&&*spot.targets==std::vector<UINT32>{2};
    });
    expect(item!=bar.homeNoticeSpots.end(),"expanded item owns a single notification swipe target");
    if(item!=bar.homeNoticeSpots.end()){
        const auto swipeBox=item->box;
        std::vector<UINT32> dismissed;
        bar.dismissHomeNotices=[&](const auto& ids){dismissed=ids;};
        drag(swipeBox,8,23);
        expect(dismissed.empty()&&bar.homeNoticeRows.size()==3,"vertical gesture cannot dismiss or collapse a notice");
        drag(swipeBox,-145,0);
        expect(dismissed==std::vector<UINT32>{2},"expanded horizontal swipe routes one synthetic notification ID");
        bar.SetNotices({notice});
        expect(bar.homeNoticeRows.size()==1&&bar.homeNoticeRows[0].card.layers==0&&bar.homeNoticeOpen.empty(),
               "snapshot after dismissal retires old stack, group heading, and count");
        bar.dismissHomeNotices={};
    }
}

void TopBar::CapturePausedMedia(auto& expect, auto& bar) {
    {
        bar.media.playing=false;
        bar.glanceKey=L"@media";
        bar.DrawGlance();
        RECT host{};GetClientRect(bar.glance->Handle(),&host);
        const float inset=(host.right/bar.glance->Scale()-bar.referenceChipWidth)*.5f;
        bool keys=bar.referenceCompactKeys.size()==3;
        for(const auto& [id,b]:bar.referenceCompactKeys){
            const float x=inset+(b.left+b.right)*.5f*bar.referenceChipWidth/bar.glanceDrawWidth;
            if(bar.CompactMediaKey(x,(b.top+b.bottom)*.5f)!=id)keys=false;
        }
        expect(keys,"paused media retains Previous, Play and Next in the real compact hit geometry");
        RECT paused{};bool got=bar.glance->VisibleFootprint(paused);
        MapWindowPoints(nullptr,bar.glance->Handle(),reinterpret_cast<POINT*>(&paused),2);
        expect(got&&companion_capture::Save(bar.glance->Handle(),paused,DataFolder()+L"\\companion-center-paused.png"),
               "capture the paused compact player with its transport row");
        bar.media.playing=true;
        bar.DrawGlance();
    }
}

void TopBar::CheckHomePose(std::string& report, auto& expect, auto& bar, RECT& moved, auto& referenceWidgets,
    auto& rightWidgets) {
    {
        struct Pose { RECT left,clock,home,controls,right; };
        const auto capture=[&]{
            Pose pose{};
            GetWindowRect(referenceWidgets.Handle(),&pose.left);
            GetWindowRect(bar.left->Handle(),&pose.clock);
            bar.glance->VisibleFootprint(pose.home);
            GetWindowRect(bar.right->Handle(),&pose.controls);
            if(!IsRectEmpty(&moved))UnionRect(&pose.controls,&pose.controls,&moved);
            GetWindowRect(rightWidgets.Handle(),&pose.right);
            return pose;
        };
        const auto wide=capture();
        const float old=bar.glanceDrawWidth;
        // The production feed adds @day only when the last active card goes
        // away. Seed that real idle row here so this manually stepped spring
        // has both valid endpoints, without losing the preview media fixture.
        const auto originalRows=bar.glanceRows;
        if (std::none_of(bar.glanceRows.begin(),bar.glanceRows.end(),
                         [](const auto& row){return row.key==L"@day";}))
            bar.glanceRows.push_back({L"@day",L"Home",L"","home"});
        bar.glanceKey=L"@day";
        bar.DrawGlance();
        CheckCompactControlSpacing(report, expect, bar, capture, wide, old, originalRows);
    }
}

void TopBar::CheckActiveMonitor(auto& expect, RECT& initial, HWND& center) {
    // Check owned scene PNGs rather than sampling a live desktop DC before the capture.
    MONITORINFO monitor{sizeof(monitor)};
    const bool known=GetMonitorInfoW(MonitorFromWindow(center,MONITOR_DEFAULTTONEAREST),&monitor);
    const SavedPixels compact(DataFolder()+L"\\reference-bar-idle.png"),expanded(DataFolder()+L"\\reference-bar-home.png");
    bool colors=false;
    if(known)for(const float part:{.15f,.62f,.73f}){
        const int x=(initial.left+initial.right)/2-monitor.rcMonitor.left;
        const int y=initial.top-monitor.rcMonitor.top+int(std::lround(part*(initial.bottom-initial.top)));
        const auto active=compact.At(x,y),rest=expanded.At(x,y);
        colors|=active!=CLR_INVALID&&rest!=CLR_INVALID&&int(GetRValue(active))>int(GetGValue(active))+35&&
                int(GetBValue(active))>int(GetGValue(active))+20&&int(GetRValue(rest))<int(GetRValue(active))-24;
    }
    expect(colors,"real pixels: playing artwork tints compact Home without changing the expanded Quick Settings matte");
}

bool TopBar::CheckNoticeGroups(auto& expect, auto& bar, auto& pieces, HWND& center, auto& notice, auto& newer,
    auto& other) {
    other.app=L"A different app";
    bar.SetNotices({notice,newer});
    expect(bar.homeNoticeCount==2 && bar.homeNoticeRows.size()==1 && bar.homeNoticeRows[0].card.layers==1 &&
           bar.homeNotices[bar.homeNoticeRows[0].item].title==newer.title,
           "Home uses the actual app-key grouping, newest first and exposed lower stack edges");
    const float groupedHeight=bar.referenceHeight;
    newer.title=L"Same-count change";
    bar.SetNotices({newer,notice});
    expect(!bar.homeNoticeRows.empty() && bar.homeNotices[bar.homeNoticeRows[0].item].title==newer.title && bar.referenceHeight==groupedHeight,
           "same-size content revisions repaint without resizing Home");
    const companion_home::Layout noticesFace(bar.referenceLimit,bar.referenceHasMedia,bar.referenceStash!=0,-1,bar.referenceBrightness>=0,bar.homeNoticeSpace.value,bar.homeStack.Space());
    const auto inlineBox=noticesFace.Area(companion_home::Id::Notices);
    expect(inlineBox.top>=noticesFace.mediaTop+139 && !bar.homeNoticeSpots.empty(),
           "shared cards appear and register their inline targets under the player");
    {
        if(bar.homeNoticeSpots.empty()){
            expect(false,"rendered app group is available as a native hit before issuing gestures");
            return true;
        }
        const auto box=bar.homeNoticeSpots[0].box;
        const float scale=bar.glance->Scale();
        const LPARAM p=MAKELPARAM(int(std::lround((14+companion_home::Mid(box.left,box.right))*scale)),int(std::lround(companion_home::Mid(box.top,box.bottom)*scale)));
        LRESULT ignored{};
        bar.ReferenceHomeMessage(WM_LBUTTONDOWN,0,p,ignored);bar.ReferenceHomeMessage(WM_LBUTTONUP,0,p,ignored);
        expect(bar.HomeInMotion()&&bar.homeNoticeRows.size()==3&&bar.referenceHeight>groupedHeight&&
               bar.homeNoticeRows[0].kind==TopBar::HomeNoticeRow::Group&&bar.homeNoticeRows[0].card.layers==0&&
               bar.homeNoticeRows[1].targets==std::vector<UINT32>{2}&&bar.homeNoticeRows[2].targets==std::vector<UINT32>{1},
               "expanded group replaces its collapsed stack with a heading and every item exactly once");
        expect(Scene(pieces,center,int(bar.referenceHeight*bar.glance->Scale())+38,DataFolder()+L"\\reference-bar-home-notices-expanded.png"),
               "capture the dedicated shared header and entries in the expanded group");
        CheckExpandedNoticeItem(expect, bar, notice, ignored);
        bar.homeNoticeOpen.clear();bar.homeNoticeLayoutWidth=-1;bar.DrawReferenceHome();
    }
    bar.SetNotices({newer,notice,other});
    expect(Scene(pieces,center,int(bar.referenceHeight*bar.glance->Scale())+38,DataFolder()+L"\\reference-bar-home-notices.png"),
           "capture the shared visual card with a two-notification stack and a different app below media");
    return false;
}

void TopBar::CheckDetailOrientation(std::string& report, auto& expect, auto& bar, auto& referenceWidgets,
    auto& rightWidgets, RECT& home, auto& detailCollision) {
    style::Reload();
    RECT landscape=home;
    MONITORINFO detailMonitor{sizeof(detailMonitor)};
    if(GetMonitorInfoW(MonitorFromRect(&home,MONITOR_DEFAULTTONEAREST),&detailMonitor)){
        const LONG mid=(home.left+home.right)/2;
        const LONG maxHalf=std::min(mid-detailMonitor.rcMonitor.left,detailMonitor.rcMonitor.right-mid)/2;
        const LONG half=std::min(maxHalf,LONG(std::lround(336.f*bar.glance->Scale())));
        if(half>(home.right-home.left)/2){landscape.left=mid-half;landscape.right=mid+half;}
    }
    expect(DetailPanel::CheckHomeGeometry(landscape,L"bluetooth",report,
               [&](bool own){bar.HoldCompactForDetail(own);},detailCollision),
           "animated landscape Bluetooth reserves both real shelf lanes for every frame and releases only after return");
    if(detailMonitor.rcMonitor.right>detailMonitor.rcMonitor.left){
        const auto mon=detailMonitor.rcMonitor;
        const bool leftWasVisible=IsWindowVisible(referenceWidgets.Handle())!=FALSE;
        const bool rightWasVisible=IsWindowVisible(rightWidgets.Handle())!=FALSE;
        const RECT exhausted{mon.left+4,landscape.top,mon.right-4,landscape.bottom};
        expect(detailCollision(exhausted) && bar.companionClockClipped && bar.companionControlsClipped &&
               !IsWindowVisible(referenceWidgets.Handle()) && !IsWindowVisible(rightWidgets.Handle()),
               "no-room detail drops the clock/control regions and both widget strips instead of overlapping");
        expect(detailCollision({}) && !bar.companionClockClipped && !bar.companionControlsClipped &&
               (IsWindowVisible(referenceWidgets.Handle())!=FALSE)==leftWasVisible &&
               (IsWindowVisible(rightWidgets.Handle())!=FALSE)==rightWasVisible,
               "releasing the constrained footprint restores the original available shelf and widget HWNDs");
    }
    bar.ShowReferenceHome(true);
}

void TopBar::CheckControlDrag(auto& expect, auto& bar, HWND& center) {
    const auto seek=std::find_if(bar.referenceMediaSpots.begin(),bar.referenceMediaSpots.end(),[](const auto& e){return e.first==int(companion_home::Id::Seek);});
    if(seek!=bar.referenceMediaSpots.end()){
        const auto area=seek->second;const float dpi=bar.glance->Scale();
        const auto point=[&](float fraction){return MAKELPARAM(int(std::lround((14+area.left+(area.right-area.left)*fraction)*dpi)),
            int(std::lround((area.top+area.bottom)*.5f*dpi)));};
        LRESULT ignored=0;bar.ReferenceHomeMessage(WM_LBUTTONDOWN,MK_LBUTTON,point(.2f),ignored);
        expect(bar.referencePlayer.Seeking(),"pressing the drawn timeline starts a real MediaCard seek");
        bar.ReferenceHomeMessage(WM_MOUSEMOVE,MK_LBUTTON,point(.7f),ignored);
        bar.ReferenceHomeMessage(WM_LBUTTONUP,0,point(.7f),ignored);
        expect(!bar.referencePlayer.Seeking()&&GetCapture()!=center,"seek release clears capture without sending a hardware media command in this fixture");
    }
}

void TopBar::CheckLiveBackdrop(auto& expect, auto& bar, auto& span, auto& getMatteSpan) {
    // At this coordinate a card can cover the backdrop. Sample the real glass on its own,
    // and allow DWM to refresh the background after moving the window between matte scenes.
    bar.glance->Draw([](ID2D1DeviceContext*){});
    bool responds=false;
    for(int attempt=0;attempt<3&&!responds;++attempt){
        const auto name=DataFolder()+L"\\one-ui-backdrop-response.png";
        if(attempt)DeleteFileW(name.c_str());
        responds=getMatteSpan(L"one-ui-backdrop-response.png")&&GetRValue(span[1])-GetRValue(span[0])>10;
    }
    bar.DrawReferenceHome();
    expect(responds,
           "live Home displays the difference between the two sides of one owned backdrop");
}

void TopBar::SendHomePointer(auto& expect, auto& bar) {
    // Deliver the dock sampler's result to only this owned bar. Test independent colors
    // and hysteresis without moving the pointer or capturing the user's desktop.
    LRESULT result = 0;
    bar.Message(false, WM_APP + 150, 2, 1000, result);
    bar.Message(false, WM_APP + 150, 3, 9000, result);
    bar.Message(false, WM_APP + 150, 4, 1000, result);
    expect(bar.CompactDockInk(0).r == 1.f && bar.CompactDockInk(1).r == D2D1::ColorF(0x19221E).r &&
           bar.CompactDockInk(2).r == 1.f, "each compact capsule uses its own sample and the dock's exact monochrome colors");
    const double tint = style::DockDark() ? .1 : .9;
    const auto deadband = LPARAM((.55 * .7 + .3 * tint) * 10000);
    bar.Message(false, WM_APP + 150, 2, deadband, result);
    bar.Message(false, WM_APP + 150, 3, deadband, result);
    expect(!bar.compactDarkInk[0] && bar.compactDarkInk[1], "compact ink holds the dock's two thresholds through the deadband");
    for (auto& known : bar.compactInkKnown) known = false;
    bar.Layout();
}

bool TopBar::SampleFrameSpan(std::string& report, auto& bar, HWND& center, auto& span, const wchar_t*& name) {
    RECT crop=bar.referenceHomeBounds;
    MapWindowPoints(nullptr,center,reinterpret_cast<POINT*>(&crop),2);
    const auto path=DataFolder()+L"\\"+name;
    COLORREF ignored[2]{};
    const bool saved=companion_capture::Save(center,crop,path,0x15181D,nullptr,false,68,ignored);
    const SavedPixels frame(path);
    const int y=int(frame.height*.84f); // empty space between the sliders and notice text
    span[0]=frame.At(int(frame.width/4),y);
    span[1]=frame.At(int(frame.width*3/4),y);
    report+="MATTE red channels: "+std::to_string(GetRValue(span[0]))+" / "+std::to_string(GetRValue(span[1]))+"\n";
    return saved && span[0]!=CLR_INVALID && span[1]!=CLR_INVALID;
}

void TopBar::CheckCompanionCalendar(auto& expect, auto& bar) {
    {
        const auto widths=[&]{return bar.referenceLeftBase.right-bar.referenceLeftBase.left;};
        const auto originalBattery=bar.batteryLevel;
        SYSTEMTIME now{};GetLocalTime(&now);
        MONITORINFO monitor{sizeof(monitor)};
        const bool known=GetMonitorInfoW(MonitorFromWindow(bar.left->Handle(),MONITOR_DEFAULTTONEAREST),&monitor);
        if(known){
            bar.batteryLevel=-1;bar.LayoutReference(monitor.rcMonitor,now);
            const auto ac=widths();
            bar.batteryLevel=17;bar.LayoutReference(monitor.rcMonitor,now);
            expect(ac==widths() && ac>0 && bar.leftParts.size()==1,"companion calendar never reserves duplicate battery space");
            bar.batteryLevel=originalBattery;bar.LayoutReference(monitor.rcMonitor,now);
        } else expect(false,"fixture locates the companion calendar's screen");
    }
}

void TopBar::CheckRetiredControls(auto& expect, auto& migratedStatus, const HWND& statusHost, auto& bar) {
    expect(bar.parts.size()==1&&bar.parts[0].id==kCompanionClipboard,
        "obsolete standalone upper bell and speaker do not retain any hit targets");
    int tray=0,quick=0,notices=0,clipboard=0;
    migratedStatus.SetTrayAction([&]{++tray;});
    migratedStatus.SetQuickAction([&]{++quick;});
    migratedStatus.SetNoticeAction([&]{++notices;});
    bar.openCompanionClipboard=[&](const RECT& box){if(!IsRectEmpty(&box))++clipboard;};
    const auto click=[&](RECT bounds){
        POINT p{(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2};
        if(IsRectEmpty(&bounds)||!bar.Contains(p))return false;
        ScreenToClient(statusHost,&p);
        const LPARAM at=MAKELPARAM(p.x,p.y);
        SendMessageW(statusHost,WM_LBUTTONDOWN,MK_LBUTTON,at);
        SendMessageW(statusHost,WM_LBUTTONUP,0,at);
        return true;
    };
    expect(click(migratedStatus.TrayChevron())&&click(bar.CompanionControlBounds(false))&&click(bar.CompanionControlBounds(true))&&
           tray==1&&quick==1&&notices==1,"relocated native tray arrow, Quick and clock route their original actions exactly once");
    bar.Press(kCompanionClipboard);
    expect(clipboard==1,"existing upper clipboard still opens from its own actual bounds");
}

void TopBar::CheckWeekdayClock(auto& expect, SYSTEMTIME& first, SYSTEMTIME& second) {
    wchar_t weekday[64]{};
    GetDateFormatEx(loc::Locale(),0,&first,L"ddd",weekday,64,nullptr);
    const auto rightDate=companion_clock::Date(first);
    const auto leftTime=companion_clock::Time(first);
    expect(leftTime==L"23:58:07"&&companion_clock::Time(second)==L"23:58:58",
           "the left clock has seconds and no weekday");
    expect(!rightDate.empty()&&weekday[0]&&rightDate.find(weekday)!=std::wstring::npos&&
           rightDate.find(L':')==std::wstring::npos&&rightDate==companion_clock::Date(second),
           "the right tray date has its localized weekday but no time");
    bool fits=true;
    for(WORD day=1;day<=7;++day) {
        auto sample=first;sample.wDay=day;
        fits &= draw::TextWidth(companion_clock::Date(sample),companion_clock::kDateSize,DWRITE_FONT_WEIGHT_SEMI_BOLD)
                <=companion_clock::DateWidth();
    }
    expect(fits&&draw::TextWidth(leftTime,companion_clock::kTimeSize,DWRITE_FONT_WEIGHT_SEMI_BOLD)<=companion_clock::TimeWidth(),
           "weekly date strings and ticking numbers fit fixed status columns");
}

void TopBar::CheckIdleDock(auto& expect, auto& migratedStatus, const HWND& statusHost, auto& bar, RECT& moved) {
    {
        RECT l{},r{};
        bar.left->VisibleFootprint(l);bar.right->VisibleFootprint(r);
        const RECT board=bar.CompanionButtonBounds(kCompanionClipboard);
        SYSTEMTIME first{};
        first.wYear=2026;first.wMonth=12;first.wDay=10;first.wHour=23;first.wMinute=58;first.wSecond=7;
        auto second=first;second.wSecond=58;
        CheckWeekdayClock(expect, first, second);
        RECT home{};bar.glance->VisibleFootprint(home);
        expect(!IsRectEmpty(&board)&&!IsRectEmpty(&moved)&&migratedStatus.StatusWindow()==statusHost&&
               moved.left>=home.right && moved.right<=r.left && abs(moved.top-home.top)<=4*bar.glance->Scale(),
            "the actual Dock status HWND moves beside Home and the independent upper clipboard");
        CheckRetiredControls(expect, migratedStatus, statusHost, bar);
        migratedStatus.SetTrayAction({});migratedStatus.SetQuickAction({});migratedStatus.SetNoticeAction({});bar.openCompanionClipboard={};
        const auto priorRows=bar.glanceRows;
        const auto priorKey=bar.glanceKey;
        bar.glanceRows={{L"@day",L"",L"","home"}};
        bar.glanceKey=L"@day";bar.DrawGlance();
        RECT idle{};bar.glance->VisibleFootprint(idle);
        expect(std::abs((idle.right-idle.left)-(idle.bottom-idle.top))<=1 && bar.referenceCompactKeys.empty(),
            "without an activity Home is one round centered glyph with no transport actions");
        bar.glanceRows=priorRows;bar.glanceKey=priorKey;bar.DrawGlance();
    }
}

void TopBar::CheckHomeClick(std::string& report, auto& expect, auto& bar, RECT& initial, HWND& center, RECT& home,
    const LONG& designedBottom) {
    const auto previous=bar.referenceHome;
    const RECT source=bar.CompanionSlotBounds();
    POINT local{(source.left+source.right)/2,(source.top+source.bottom)/2};
    ScreenToClient(center,&local);
    SendMessageW(center,WM_LBUTTONUP,0,MAKELPARAM(local.x,local.y));
    expect(bar.referenceHome.goal==1 && bar.referenceHome.value==previous.value &&
           bar.referenceHome.velocity==previous.velocity && bar.referenceHome.Ink()==previous.Ink(),
           "clicking the returning seam reverses in place without executing a card action");
    expect(bar.glance->Handle()==center && bar.referenceHome.moving && bar.referenceHomeBounds.top==initial.top &&
        bar.referenceHomeBounds.bottom>initial.bottom && bar.referenceHomeBounds.bottom<home.bottom,
        "animated native home actually grows from the capsule before settling");
    const auto settleDeadline=GetTickCount64()+1800;
    while(bar.referenceHome.moving && GetTickCount64()<settleDeadline)Settle(16);
    report+="Home settle: moving="+std::to_string(bar.referenceHome.moving)+" expected-bottom="+std::to_string(designedBottom)+" actual-bottom="+std::to_string(bar.referenceHomeBounds.bottom)+"\n";
    expect(!bar.referenceHome.moving && std::abs(bar.referenceHomeBounds.bottom-designedBottom)<=1,
        "real frame clock settles the home at its designed height");
    bar.ShowReferenceHome(false);
    const auto closeDeadline = GetTickCount64() + 1800;
    while (bar.HomeInMotion() && GetTickCount64() < closeDeadline) Settle(16);
    expect(!bar.HomeInMotion() && bar.referenceShift==0,"animated close restores all capsule lanes");
    bar.ShowReferenceHome(true);
}

void TopBar::CheckFixtureRegion(auto& expect, auto& sample) {
    const auto seek=std::find_if(sample.referenceMediaSpots.begin(),sample.referenceMediaSpots.end(),
        [](const auto& target){return target.first==int(companion_home::Id::Seek);});
    if(seek!=sample.referenceMediaSpots.end()){
        const auto& region=seek->second;const float dpi=sample.glance->Scale();
        const LPARAM press=MAKELPARAM(int((14+(region.left+region.right)*.5f)*dpi),int((region.top+region.bottom)*.5f*dpi));
        LRESULT ignored{};
        sample.ReferenceHomeMessage(WM_LBUTTONDOWN,MK_LBUTTON,press,ignored);
        const bool dragging=sample.referencePlayer.Seeking();
        sample.media.appId=L"Different fixture";sample.SyncHomeStack(false);
        expect(dragging&&!sample.referencePlayer.Seeking()&&GetCapture()!=sample.glance->Handle(),
            "a different session arriving during seek cancels capture instead of seeking the new application");
    } else expect(false,"fixture media timeline present for source-handoff test");
}

void TopBar::CheckUpperPacing(auto& expect) {
    using namespace companion_motion;
    companion_motion::Spring upper;
    upper.Target(true, true, true);
    upper.Step(UpperDelta(.39));
    const bool longerOpen = upper.moving;
    upper.Step(UpperDelta(.09));
    expect(longerOpen && !upper.moving && upper.value == 1, "upper spring takes about 22 percent longer at the same speed setting");
    expect(std::abs(UpperDelta(.12, .7) - UpperDelta(.12) * .7) < .000001,
           "upper pacing multiplies rather than replacing the saved speed");
    upper.Target(false, false);
    expect(!upper.moving && upper.value == 0, "upper pacing never delays reduced motion");
}

void TopBar::CheckOpeningSpring(auto& expect) {
    {
        using namespace companion_motion;
        companion_motion::Spring spring;spring.Target(true,true,true);spring.Step(.060);expect(spring.value>.26 && spring.Ink()<.02,
            "opening surface leaves seam before its content appears");
        spring.Step(.100);expect(spring.value>1.025 && spring.Ink()>.65,"visible opening overshoot is followed by delayed content");
        spring.Step(.240);expect(spring.value==1 && !spring.moving,"opening stops scheduling frames within 400 ms");
        spring.Target(false,true);spring.Step(.075);expect(spring.Ink()<.1 && spring.value>.15,"closing content recedes ahead of the shape");
        double p=spring.value,v=spring.velocity,ink=spring.Ink();spring.Target(true,true);
        expect(spring.value==p && spring.velocity==v && std::abs(spring.Ink()-ink)<.001,"rapid reopen preserves position, velocity and text opacity");
        spring.Step(.41);spring.Target(false,true);spring.Step(.27);expect(!spring.moving&&spring.value==0,"retract finishes inside 270 ms");
        companion_motion::Spring fast,slow;fast.Target(true,true,true);slow.Target(true,true,true);for(int i=0;i<24;++i)fast.Step(1./120);for(int i=0;i<6;++i)slow.Step(1./30);
        expect(std::abs(fast.value-slow.value)<.000001,"30 and 120 Hz trace the same trajectory");
        spring.Target(true,false);expect(!spring.moving&&spring.value==1&&spring.Ink()==1,"reduced motion shows full ink and geometry immediately");
        CheckUpperPacing(expect);
        double minInk=1;
        companion_motion::Spring blend;blend.Target(true,true);
        for(int i=0;i<150;++i){
            if(i==32 || i==72)blend.Target(false,true);
            if(i==45)blend.Target(true,true);
            blend.Step(1./120);
            const float incoming=float(blend.Ink());
            minInk=std::min(minInk,double(CompactInk(float(blend.value),incoming)+incoming));
        }
        expect(minInk>.62,"source and destination never both fade away during an interrupted handoff");
        Accent a;a.Kick(true);a.Step(.05);float before=a.x;a.Step(.07);expect(before<1 && a.x>1 && a.y<1,"compact face anticipates then widens with reciprocal squash");
        a.Step(.3);expect(a.x==1 && a.y==1,"compact face comes to rest without an idle timer");
        auto early=Panel(.4f,95,102,23,292,176),late=Panel(1.06f,95,102,23,292,176);
        expect(early.y==0 && late.y==0 && late.h>176 && early.h<176,"overshoot expands downward from the same top edge");
    }
}

void TopBar::CheckExpandedColors(std::string& report, auto& expect, auto& bar, HWND& center, RECT& hr, auto& quickPlate,
    const float& scale, const int& dx, const int& dy) {
    quickPlate.Show();
    bar.glance->SetBackdropHidden(true);
    bar.glance->Draw([](ID2D1DeviceContext*){});
    // Use the same verified matte on each HWND in isolation. Compositing
    // both at once with a moved top tray can leave a stale neutral sample.
    COLORREF h=CLR_INVALID,q=CLR_INVALID;
    RECT crop=hr;
    MapWindowPoints(nullptr,center,reinterpret_cast<POINT*>(&crop),2);
    constexpr UINT32 neutral=0x494E51;
    const auto homePath=DataFolder()+L"\\home-neutral-palette.png";
    const auto quickPath=DataFolder()+L"\\quick-neutral-palette.png";
    const bool homePainted=companion_capture::Save(center,crop,homePath,neutral);
    const bool quickPainted=companion_capture::Save(quickPlate.Handle(),{0,0,dx,dy},quickPath,neutral);
    const SavedPixels homeFrame(homePath),quickFrame(quickPath);
    const int sampleY=int(std::lround(37*scale));
    h=homeFrame.At(int(homeFrame.width/2),sampleY);
    q=quickFrame.At(int(quickFrame.width/2),sampleY);
    const bool ok=homePainted&&quickPainted&&h!=RGB(0x49,0x4E,0x51)&&q!=RGB(0x49,0x4E,0x51);
    int diff=std::max({std::abs(int(GetRValue(h))-int(GetRValue(q))),std::abs(int(GetGValue(h))-int(GetGValue(q))),std::abs(int(GetBValue(h))-int(GetBValue(q)))});
    report+="Home/Quick matched matte RGB max delta: "+std::to_string(diff)+"\n";
    expect(ok && h!=CLR_INVALID && q!=CLR_INVALID && diff<=10,"expanded Home and Quick have the same material over the same wallpaper");
    bar.DrawReferenceHome();
}

void TopBar::ConnectReferenceWidgets(auto& bar, auto& referenceWidgets, auto& rightWidgets) {
    referenceWidgets.PairWith(rightWidgets);
    referenceWidgets.Reload();
    rightWidgets.Reload();
    Settle(2250);
    bar.glanceKey=L"@media";
    bar.glanceReturnAt=0;
    bar.DrawGlance();
    bar.companionLaneGeometry=[&](const RECT& clockBox,const RECT& controlBox,const RECT& detail) {
        referenceWidgets.FollowCompanionLane(clockBox,detail);
        rightWidgets.FollowCompanionLane(controlBox,detail);
    };
}

void TopBar::CheckSampleNotices(auto& expect, auto& bar, auto& notice) {
    using namespace companion_home;
    std::vector<NotificationFeed::Item> many;
    for(UINT32 i=1;i<=25;++i){auto sample=notice;sample.id=i;sample.app=L"sample-"+std::to_wstring(i);many.push_back(std::move(sample));}
    bar.SetNotices(many);
    expect(bar.homeNoticeCount==25 && bar.homeNoticeGroups.size()==companion_home::kNoticeLimit && bar.referenceOverflow>0,
           "many independent app groups are capped and scroll inside the viewport");
    LRESULT scrolled{};
    bar.ReferenceHomeMessage(WM_MOUSEWHEEL,MAKEWPARAM(0,short(-WHEEL_DELTA*100)),0,scrolled);
    expect(bar.referenceScroll>0 && bar.referenceScroll<=bar.referenceOverflow,"notification wheel scrolling is bounded");
    bar.SetNotices({});
    expect(!bar.homeNoticeCount && bar.homeNotices.empty() && bar.referenceScroll<=bar.referenceOverflow,
           "empty feed removes Home cards and clamps scrolling");
}

void TopBar::CheckHomeTargets(auto& bar) {
    using namespace companion_home;
    // Keep this scenario independent of the preceding detail/capture focus handoff.
    if(bar.referenceHome.goal==0)bar.ReturnToCompanionHome(true);
    // Exercise notice height below an uncapped single-player Home. The
    // previous fixture already covered two simultaneous activity cards.
    bar.activities.clear();
    bar.Layout();
    bar.DrawReferenceHome();
}

void TopBar::CheckNarrowDisplay(auto& expect, auto& sample) {
    const auto landscape=companion_home::Layout(sample.referenceLimit,true,false,-1,sample.referenceBrightness>=0,24,sample.homeStack.Space());
    const auto wifi=landscape.Area(companion_home::Id::Wifi),inbox=landscape.Area(companion_home::Id::Notices);
    expect(sample.referenceLimit>=610 && wifi.top==landscape.mediaTop && wifi.left>=landscape.pad+companion_home::PlayerWidth(landscape.w)+10 &&
        inbox.left==wifi.left && inbox.top>=landscape.actions && landscape.height<525 && landscape.height>=landscape.stackBottom &&
        landscape.Hit(wifi.left+20,wifi.top+20)==companion_home::Id::Wifi,
        "landscape Home: poster at left, controls and inbox at right with distinct hits");
    sample.homeQuickSnapshot={};
    expect(companion_home::HomeWidth(396,1080,true)==396 && companion_home::HomeWidth(396,1150,true)==654 && companion_home::HomeWidth(396,1920,false)==396,
        "narrow monitor and no-poster keep compact single-column Home width");
}

void TopBar::CheckExpandedMedia(auto& expect, auto& bar) {
    if(bar.drop){RECT visual{};bool got=bar.drop->VisibleFootprint(visual);
        RECT settled{},seam{};GetWindowRect(bar.glance->Handle(),&settled);bar.glance->VisibleFootprint(seam);
        expect(got && abs(visual.top-seam.top)<=int(5*bar.glance->Scale()),"expanded media and compact face share the live top seam");
        MapWindowPoints(nullptr,bar.drop->Handle(),reinterpret_cast<POINT*>(&visual),2);
        expect(got&&companion_capture::Save(bar.drop->Handle(),visual,DataFolder()+L"\\companion-top-player.png"),"capture the new top player");}
}

void TopBar::SetUpHomeSample(auto& expect, auto& sample) {
    sample.probe=true;
    sample.Layout();
    sample.activities.clear();
    sample.media={};
    sample.glanceRows={{L"@day",L"Home",L"","home"}};
    sample.ShowReferenceHome(true,true);
    expect(sample.homeStack.cards.empty()&&sample.homeStack.Space()==0&&sample.referenceMediaSpots.empty(),
        "empty Home has no player, activity card, hit area or reserved gap");
}

void TopBar::CreateFixtureNotices(auto& notice) {
    using namespace companion_home;
    notice.app=L"Fixture";
    notice.id=1;
    notice.title=L"First sample alert";
    notice.body=L"Native card under the media player";
    notice.logo=MediaCard::Sample().cover;
}

void TopBar::CheckCompactParts(auto& expect, auto& bar, HWND& center) {
    bar.referenceBrightness=62; // Exercise the shared slider without calling physical display controls.
    bar.ShowReferenceHome(true);
    expect(bar.glance->Handle()==center && bar.HomeInMotion(),"home and compact are the same native surface");
    expect(std::none_of(bar.parts.begin(),bar.parts.end(),[](const auto& part){return part.id==6;}),
        "the secondary bar does not duplicate the dock tray or launcher");
}

void TopBar::CheckHomeMount(auto& expect, auto& bar, HWND& center) {
    expect(bar.referencePlayer.Cover()!=nullptr,"Home mounts the real album-backed MediaCard");
    for(const auto id:{companion_home::Id::Previous,companion_home::Id::Play,companion_home::Id::Next,companion_home::Id::Shuffle,companion_home::Id::Repeat,companion_home::Id::Seek})
        expect(std::any_of(bar.referenceMediaSpots.begin(),bar.referenceMediaSpots.end(),[=](const auto& e){return e.first==int(id)&&e.second.right>e.second.left;}),
               "enabled native player action has its actual layout hit area");
    {
        CheckControlDrag(expect, bar, center);
    }
}

void TopBar::CheckPlayerSample(auto& expect, auto& sample) {
    sample.SyncHomeStack(false);
    sample.DrawReferenceHome();
    const bool player=sample.homeStack.cards.size()==1&&sample.homeStack.cards.front().media&&!sample.referenceMediaSpots.empty();
    expect(player&&sample.referencePlayerTop==80,
        "the real player's controls are registered in the first slot immediately below the Home header");
}

void TopBar::CheckOpeningPosition(auto& expect, auto& bar, auto& pieces, HWND& center) {
    const double shown=bar.referenceHome.value;
    expect(shown>0 && companion_motion::CompactInk(float(shown),float(bar.referenceHome.Ink()))>.15f,
        "opening carries the outgoing compact face before expanded text becomes visible");
    expect(Scene(pieces,center,int(bar.referenceHeight*bar.glance->Scale())+38,DataFolder()+L"\\reference-bar-opening.png"),
        "capture the compact glyph and art partially revealed on the expanding face");
    bar.ShowReferenceHome(false);
}

void TopBar::CheckMigratedStatus(auto& expect, auto& migratedStatus, auto& bar, RECT& moved) {
    bar.placeCompanionDockStatus=[&](const RECT& lane){return moved=migratedStatus.PlaceCompanionStatus(lane);};
    bar.companionDockControl=[&](bool notices){return migratedStatus.CompanionStatusControl(notices);};
    bar.companionDockStatusHit=[&](POINT point){return migratedStatus.CompanionStatusHit(point);};
    bar.Layout();
    expect(bar.glance->Visible()&&bar.glanceRows.size()>=2,"center surface contains media and an independent activity");
}

void TopBar::CheckRoundedRegion(auto& expect, HWND& center, auto& region, RECT& relative) {
    MapWindowPoints(nullptr,center,reinterpret_cast<POINT*>(&relative),2);
    expect(GetWindowRgn(center,region)!=ERROR && !PtInRegion(region,relative.left+1,relative.top+1) &&
           PtInRegion(region,(relative.left+relative.right)/2,relative.top+3),
           "rounded transparent corners pass through but the open seam still receives input");
    DeleteObject(region);
}

void TopBar::CheckLiveMaterial(std::string& report, auto& expect, auto& bar, auto& span, auto& getMatteSpan,
    const bool& hasLive) {
    if (hasLive) {
        CheckLiveBackdrop(expect, bar, span, getMatteSpan);
    } else {
        report+="SKIP live backdrop compositor not available for this fixture\n";
    }
}

void TopBar::CheckClockStack(auto& expect, auto& sample, auto& clock, const RECT& before,
    const float& originalSpace) {
    sample.SyncHomeStack(true);
    sample.DrawReferenceHome();
    expect(sample.homeStack.Moving()&&sample.homeStack.cards.front().row.key==clock.key&&
        sample.homeStack.Space()==originalSpace&&EqualRect(&before,&sample.referenceHomeBounds),
        "new clock takes the newest slot without jumping the previous Home footprint");
}

void TopBar::CheckHomeClose(auto& expect, auto& fixture, auto& bar, HWND& center, RECT& home) {
    bar.DismissReferenceHome(false,true,{home.right+20,home.top+60});
    expect(!bar.HomeInMotion()&&bar.referenceShift==0&&bar.glance->Handle()==center,
        "closing returns the same capsule and neighboring lanes to their initial position");
    fixture.Set("Animations",Json::Of(true));
    data::Save(L"settings.json",fixture);
}

void TopBar::CheckLargePlayer(auto& expect, auto& sample, auto& artSize, const float& small, auto& savePlayer,
    const float& large) {
    sample.homeQuickSnapshot=[]{
        return companion_home::QuickSnapshot{L"Fixture Bluetooth / 2 devices"};
    };
    sample.DrawReferenceHome();
    expect(sample.homeLargeCover && large>small+100 && artSize()>=120 && sample.referencePlayer.Cover() &&
        savePlayer(L"home-nowbar-large.png"),"large preference draws a genuine poster with a square artwork action and reflows Home");
}

void TopBar::CaptureDarkHome(auto& expect, auto& bar, auto& pieces, HWND& center, COLORREF& openColor,
    auto& samplePlate) {
    bar.ShowReferenceHome(true);
    expect(Scene(pieces,center,int(bar.referenceHeight*bar.glance->Scale())+38,DataFolder()+L"\\reference-bar-dark-home.png"),
           "capture dark expanded board");
    expect(samplePlate(bar.referenceHomeBounds, openColor) && openColor != CLR_INVALID &&
           GetGValue(openColor) < 120,
           "the expanded dark Home retains its own contrast on the isolated matte");
}

void TopBar::CheckExpandedBounds(auto& expect, auto& bar, auto& pieces, RECT& initial, HWND& center,
    COLORREF& openColor, const POINT& sample, auto& captureHome, RECT& home, RECT& status) {
    expect(home.top==initial.top && home.right<=status.left && home.bottom-initial.bottom>200,
        "home expands from the fixed top edge without clipping the status controls");
    Settle(130);
    const companion_home::Layout quickLayout(bar.referenceLimit,bar.referenceHasMedia,bar.referenceStash!=0,-1,bar.referenceBrightness>=0,bar.homeNoticeSpace.value,bar.homeStack.Space());
    expect(Scene(pieces,center,int(bar.referenceHeight*bar.glance->Scale())+38,DataFolder()+L"\\reference-bar-home.png",
                 &openColor,sample),"capture the entire open board with the neighboring capsules");
    expect(captureHome(L"one-ui-home-light.png"),"isolated light Home face over an owned synthetic colored matte");
    {
        CheckActiveMonitor(expect, initial, center);
    }
}

void TopBar::CheckIntermediateNotice(auto& expect, auto& bar, HWND& center, const RECT& first, const float& small,
    RECT& hostMid, RECT& hostAtStart) {
    using namespace companion_home;
    GetWindowRect(center,&hostMid);
    expect(EqualRect(&hostAtStart,&hostMid),"intermediate notification resize moves the clip without reallocating the native backing");
    expect(bar.referenceHeight>small&&bar.homeNoticeSpace.value<bar.homeNoticeContentHeight&&
           bar.referenceHomeBounds.top==first.top&&bar.referenceHomeBounds.left==first.left,
           "first arrival frame grows only the bottom and does not move the player or seam");
}

void TopBar::CheckHomeStackMotion(auto& expect, auto& fixture, auto& hidden, auto& sample, const RECT& empty,
    const float& emptyHeight, auto& track, auto& clock) {
    sample.glanceRows={track,clock};
    fixture.Set("Animations",Json::Of(true));data::Save(L"settings.json",fixture);style::Reload();
    const auto before=sample.referenceHomeBounds;
    const float originalSpace=sample.homeStack.Space();
    CheckClockStack(expect, sample, clock, before, originalSpace);
    FrameClock::Instance().Stop(&sample.homeStack);
    sample.homeStack.Step(.07);
    sample.DrawReferenceHome();
    expect(sample.homeStack.Space()>originalSpace&&sample.homeStack.Space()<sample.homeStack.Space(true)&&
        sample.referenceHomeBounds.top==before.top,"activity arrival shows an intermediate expanded height below the fixed seam");
    sample.homeStack.Step(.4);sample.DrawReferenceHome();
    const float two=sample.homeStack.Space();
    expect(!sample.homeActivitySpots.empty()&&!sample.referenceMediaSpots.empty()&&sample.referencePlayerTop>80,
        "clock actions and the independent native media transport coexist at different positions");
    sample.glanceRows={clock,track};sample.SyncHomeStack(true);
    expect(sample.homeStack.cards.front().row.key==clock.key&&!sample.homeStack.Moving(),
        "provider enumeration order or a repeated clock tick cannot reorder settled cards");
    auto code=hidden;code.detail=L"Fixture secret";
    sample.activities.push_back(code);
    auto rows=companion::Rows(sample.activities,nullptr);
    rows.push_back(track);sample.glanceRows=rows;sample.SyncHomeStack(false);sample.DrawReferenceHome();
    const auto& first=sample.homeStack.cards.front();
    expect(!first.source&&first.row.title!=code.title&&first.row.detail!=code.detail,
        "private code entry contains only sanitized presentation, not its source or payload");
    sample.glanceRows={track,clock};sample.SyncHomeStack(false);
    sample.glanceRows={track};sample.SyncHomeStack(true);sample.DrawReferenceHome();
    FrameClock::Instance().Stop(&sample.homeStack);sample.homeStack.Step(.06);sample.DrawReferenceHome();
    expect(sample.homeStack.Space()<two&&sample.homeStack.Space()>originalSpace&&sample.homeActivitySpots.empty(),
        "removal shrinks from the on-screen size and immediately disables the outgoing clock's actions");
    sample.media={};sample.activities.clear();sample.glanceRows.clear();sample.SyncHomeStack(true);
    FrameClock::Instance().Stop(&sample.homeStack);sample.homeStack.Step(.4);sample.DrawReferenceHome();
    expect(sample.homeStack.cards.empty()&&sample.homeStack.Space()==0&&sample.referenceHeight==emptyHeight&&
           sample.referenceHomeBounds.top==empty.top&&sample.referenceMediaSpots.empty(),
        "last activity and session disappear back into the original empty Home");
    sample.ShowReferenceHome(false,true);
    fixture.Set("Animations",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();
}

void TopBar::CheckQuickPlate(std::string& report, auto& expect, auto& fixture, auto& bar, HWND& center,
    auto& captureHome) {
    {
        // Compare the Quick panel plate and Home against the very same stand-in wallpaper,
        // including identical no-live-blur capture conditions; no unrelated HWND pixels.
        RECT hr=bar.referenceHomeBounds;
        Surface quickPlate(L"One TaskBar - Quick/Home material probe",true,true);
        quickPlate.UseMonitorDpi(MonitorFromWindow(center,MONITOR_DEFAULTTONEAREST));
        const float scale=quickPlate.Scale();
        const int dx=int(68*scale),dy=int(74*scale);
        quickPlate.Place(hr.right+8,hr.top,dx,dy);
        D2D1_RECT_F box{0,0,float(dx)/scale,float(dy)/scale};
        quickPlate.SetGlassShape(box,16);quickPlate.SetBackdropHidden(true);
        quickPlate.DrawPlate([&](ID2D1DeviceContext* c){material::GlassPlate(c,box,16,true,bar.homeLegibility);});
        CheckExpandedColors(report, expect, bar, center, hr, quickPlate, scale, dx, dy);
    }
    expect(captureHome(L"one-ui-home-dark.png"),"isolated dark Home face over an owned synthetic colored matte");
    COLORREF span[2]{CLR_INVALID,CLR_INVALID};
    const auto getMatteSpan=[&](const wchar_t* name) {
        return SampleFrameSpan(report, bar, center, span, name);
    };
    const bool hasLive=bar.glance->HasBackdrop() && style::PanelBackdrop();
    CheckLiveMaterial(report, expect, bar, span, getMatteSpan, hasLive);
    fixture.Set("Blur",Json::Of(false));
    data::Save(L"settings.json",fixture);style::Reload();bar.DrawReferenceHome();
    expect(!style::PanelBackdrop() && getMatteSpan(L"one-ui-backdrop-off.png") &&
           std::abs(int(GetRValue(span[1]))-int(GetRValue(span[0])))<=1,
           "blur disabled uses a readable solid fallback independent of the background");
    bar.ShowReferenceHome(false);
}

void TopBar::CheckNoticeSpacing(auto& expect, auto& fixture, auto& bar, HWND& center, auto& face, std::wstring& opened,
    auto& notice, auto& other) {
    bar.SetNotices({});
    fixture.Set("Animations",Json::Of(true));data::Save(L"settings.json",fixture);style::Reload();
    const auto first=bar.referenceHomeBounds;
    const float small=bar.referenceHeight;
    bar.SetNotices({notice,other});
    expect(bar.homeNoticeSpace.Moving()&&bar.referenceHomeBounds.bottom==first.bottom&&bar.referenceHomeBounds.top==first.top,
           "arrival begins at the previous height instead of jumping to the larger end state");
    RECT hostAtStart{},hostMid{};
    GetWindowRect(center,&hostAtStart);
    FrameClock::Instance().Stop(&bar.homeNoticeSpace);
    bar.homeNoticeSpace.Step(.05);bar.DrawReferenceHome();
    CheckIntermediateNotice(expect, bar, center, first, small, hostMid, hostAtStart);
    bar.homeNoticeSpace.Step(.4);bar.DrawReferenceHome();
    const float tall=bar.referenceHeight;
    bar.SetNotices({});
    expect(bar.homeNoticeSpace.Moving()&&bar.referenceHeight==tall,"removing a group starts from the current drawn height");
    FrameClock::Instance().Stop(&bar.homeNoticeSpace);
    bar.homeNoticeSpace.Step(.05);bar.DrawReferenceHome();
    expect(bar.referenceHeight<tall&&bar.referenceHeight>small,"removal has a genuinely intermediate shrinking frame");
    bar.homeNoticeSpace.Step(.4);bar.DrawReferenceHome();
    expect(bar.referenceHeight==small&&bar.referenceHomeBounds.top==first.top,"removal settles exactly at the original bottom with the top anchored");
    fixture.Set("Animations",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();bar.DrawReferenceHome();
    CheckSampleNotices(expect, bar, notice);
    int bellNotices = 0;
    bar.openHomeDetail=[&](const std::wstring& page){opened=page;};
    bar.openNotices = [&] { ++bellNotices; };
    using namespace companion_home;
    const auto centerOf=[&](Id target){
        const auto b=face.Area(target);const auto scale=bar.glance->Scale();
        return MAKELPARAM(int(std::lround((14+Mid(b.left,b.right))*scale)),int(std::lround(Mid(b.top,b.bottom)*scale)));
    };
    CheckThemeAction(expect, bar, center, face, opened, bellNotices, centerOf);
    bar.openHomeDetail = {}; bar.openNotices = {};
    expect(DetailPanel::CheckHomeReturn(),"native Detail Back/Escape returns to Home only once");
    bar.ReturnToCompanionHome();
}

void TopBar::CheckCapsuleDrop(auto& expect, auto& bar) {
    SendHomePointer(expect, bar);
    RECT ctr{},left{},right{},lane{};bar.glance->VisibleFootprint(ctr);GetWindowRect(bar.left->Handle(),&left);GetWindowRect(bar.right->Handle(),&right);
    expect(left.right<=ctr.left&&ctr.right<=right.left,"foreground app, centered activity and status do not overlap");
    expect(bar.CompanionWidgetLane(lane)&&lane.right<=left.left,"metric capsules sit to the left of date and system status");
    bar.glanceKey=L"@media";bar.PickGlance(1);expect(bar.glanceKey!=L"@media"&&bar.glanceAmount==1,"cycle and reduced-motion rendering");
    CapturePausedMedia(expect, bar);
    bar.glanceKey=L"@media";bar.OpenGlance();Settle(280);
    expect(bar.drop&&bar.drop->Visible()&&bar.drop->companion,"central media opens the new companion player");
    CheckExpandedMedia(expect, bar);
    RECT chip{};bar.glance->VisibleFootprint(chip);MapWindowPoints(nullptr,bar.glance->Handle(),reinterpret_cast<POINT*>(&chip),2);
    expect(companion_capture::Save(bar.glance->Handle(),chip,DataFolder()+L"\\companion-center.png"),"capture the centered pill");
    if(bar.drop)bar.drop->HideNow();
    bar.Layout();
}

void TopBar::CheckCompanionTheme(std::string& report, bool& passed, auto& expect, auto& fixture) {
    // Reproduce the original failure: light dock face, intentionally dark panel preference.
    fixture.Set("UITheme",Json::Of(2.));fixture.Set("SeparateDockTheme",Json::Of(true));fixture.Set("DockTheme",Json::Of(1.));data::Save(L"settings.json",fixture);style::Reload();
    expect(style::companionBar && !style::dexStyle && style::dockEdge==3,"companion forces only the effective bottom edge, not the saved edge");
    passed = CheckFullscreenScene(report) && passed;
    SYSTEM_POWER_STATUS power{};power.ACLineStatus=0;power.BatteryFlag=2;power.BatteryLifePercent=17;power.SystemStatusFlag=1;
    auto rows=companion::Rows({},&power);expect(rows.size()==2 && rows[0].key==L"power:low"&&rows[1].key==L"power:saver","low battery and energy saver are independent live states");
    power.ACLineStatus=1;expect(companion::Rows({},&power).empty(),"charging removes battery-only advisories");
    power.ACLineStatus=0;power.BatteryFlag=128;expect(companion::Rows({},&power).empty(),"desktop without battery shows no fabricated advisory");
    const auto mark=GetTickCount64();
    expect(!companion::OutputChanged(L"",L"Fixture headset",mark)&&companion::OutputChanged(L"Fixture speaker",L"Fixture headset",mark)
        && companion::HasOutput(mark+9999)&&!companion::HasOutput(mark+10000),"audio-route activity ignores initial state and expires after ten seconds");
    companion::changedOutput.clear();companion::outputUntil=0;
}

bool TopBar::CheckNoticeChanges(auto& expect, auto& fixture, auto& bar, auto& pieces, HWND& center) {
    {
        using namespace companion_home;
        CheckHomeTargets(bar);
        const companion_home::Layout face(bar.referenceLimit,bar.referenceHasMedia,bar.referenceStash!=0,-1,bar.referenceBrightness>=0,bar.homeNoticeSpace.value,bar.homeStack.Space());
        std::wstring opened;
        NotificationFeed::Item notice;
        CreateFixtureNotices(notice);
        auto newer=notice;
        newer.id=2;
        newer.title=L"Changed sample alert";
        auto other=notice;
        other.id=3;
        if (CheckNoticeGroups(expect, bar, pieces, center, notice, newer, other)) return true;
        CheckNoticeSpacing(expect, fixture, bar, center, face, opened, notice, other);
    }
    return false;
}

void TopBar::CheckCompanionConcealment(std::string& report, auto& expect, auto& fixture, auto& migratedStatus,
    const HWND& statusHost, auto& bar, RECT& moved, auto& referenceWidgets, auto& rightWidgets, auto& pieces, RECT& initial,
    HWND& center, COLORREF& closedColor, COLORREF& openColor, RECT& home) {
    // Earlier checks removed their test notices and timer. Capture this opening's own endpoint.
    const LONG designedBottom=bar.referenceY+LONG(std::ceil(bar.referenceHeight*bar.glance->Scale()));
    // Fix a frame of the real HWND (do not inject input into the desktop).
    bar.referenceHome.Step(.040);bar.DrawReferenceHome();
    CheckOpeningPosition(expect, bar, pieces, center);
    bar.referenceHome.Step(.018);bar.DrawReferenceHome();
    CheckHomeClick(report, expect, bar, initial, center, home, designedBottom);
    bar.Conceal(true);expect(!bar.glance->Visible()&&!bar.HomeInMotion()&&bar.referenceShift==0,
        "concealing during expansion cancels the spring and its input footprint");
    bar.Conceal(false);bar.ShowReferenceHome(true);
    fixture.Set("CompanionTopBar",Json::Of(false));fixture.Set("DexDesktop",Json::Of(false));fixture.Set("DockEdge",Json::Of(3.0));data::Save(L"settings.json",fixture);style::Reload();bar.Layout();migratedStatus.ApplySettings();
    RECT restoredStatus{};GetWindowRect(statusHost,&restoredStatus);
    expect(restoredStatus.top>moved.top&&migratedStatus.StatusWindow()==statusHost,"ordinary mode restores the same status HWND to the saved lower edge");
    expect(!bar.HomeInMotion()&&!bar.glance->Visible(),"switching off companion mode mid-flight clears the timer and spring");
    fixture.Set("CompanionTopBar",Json::Of(true));fixture.Set("DexDesktop",Json::Of(true));fixture.Set("DockEdge",Json::Of(1.0));fixture.Set("DockTheme",Json::Of(2.));
    fixture.Set("Animations",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();bar.Layout();
    referenceWidgets.Reload();rightWidgets.Reload();
    expect(!bar.HomeInMotion()&&bar.glance->Visible(),"re-enabling starts at the compact face, not a ghost panel");
    // Compare the plain dock plate, not the artwork wave rendered above it during playback.
    const auto darkSampleMedia=bar.media;bar.media={};bar.glanceHover=false;bar.Layout();
    bar.glance->VisibleFootprint(initial);
    expect(Scene(pieces,center,85,DataFolder()+L"\\reference-bar-dark-idle.png"),"capture dark compact face");
    auto samplePlate=[&](RECT crop,COLORREF& color){
        MapWindowPoints(nullptr,center,reinterpret_cast<POINT*>(&crop),2);
        return companion_capture::Save(center,crop,L"",0x494E51,&color,false,5);
    };
    {
        CheckDockReference(report, expect, bar, pieces, initial, center, closedColor);
    }
    bar.media=darkSampleMedia;bar.Layout();
    CaptureDarkHome(expect, bar, pieces, center, openColor, samplePlate);
}

bool TopBar::CaptureMediaFixture(auto& bar, HWND& center, const wchar_t*& name, auto& savedMedia) {
    bar.media.title=L"샘플 트랙";bar.media.artist=L"One TaskBar";
    bar.DrawReferenceHome();Settle(45);
    RECT crop=bar.referenceHomeBounds;
    MapWindowPoints(nullptr,center,reinterpret_cast<POINT*>(&crop),2);
    const bool captured=companion_capture::Save(center,crop,DataFolder()+L"\\"+name,0x15181D,nullptr,true);
    bar.media=savedMedia;bar.DrawReferenceHome();return captured;
}

void TopBar::CheckPlayerContraction(auto& expect, auto& fixture, auto& sample, auto& artSize, const float& small,
    const float& large) {
    const auto midSize=sample.homeStack.cards.front().body;
    expect(sample.homeStack.Moving() && midSize>small && midSize<large && sample.referenceMediaSpots.empty(),
        "large to small transition interpolates reserved body without executing displaced controls");
    sample.homeStack.Step(.4);sample.DrawReferenceHome();
    expect(!sample.homeStack.Moving() && std::abs(sample.homeStack.cards.front().body-small)<1 && artSize()<40,
        "resized Home restores small layout and actual transport hit geometry");
    fixture.Set("Animations",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();
    CheckFixtureRegion(expect, sample);
    activity::Item timer;timer.kind=activity::Kind::Timer;timer.label=L"Fixture timer";timer.seconds=31;timer.total=90;
    sample.activities={timer};
}

void TopBar::CheckNetworkFixture(auto& expect, auto& fixture, auto& sample, auto& artSize, const float& small,
    auto& savePlayer, const float& large) {
    sample.network.present=sample.network.connected=true;sample.network.network=L"Fixture Wi-Fi";
    CheckLargePlayer(expect, sample, artSize, small, savePlayer, large);
    CheckNarrowDisplay(expect, sample);
    const auto savedArt=sample.media.cover;sample.media.cover.Reset();
    sample.SyncHomeStack(false);sample.DrawReferenceHome();
    expect(sample.homeLargeCover && std::abs(sample.homeStack.cards.front().body-small)<1 && !sample.referencePlayer.Cover() &&
           now_player::Poster(true,true,168,700)==0,"missing art and insufficient space fall back to normal Now Bar without changing large preference");
    sample.media.cover=savedArt;sample.SyncHomeStack(false);sample.DrawReferenceHome();
    fixture.Set("Animations",Json::Of(true));fixture.Set("NowBarLargeCover",Json::Of(false));
    data::Save(L"settings.json",fixture);style::Reload();sample.ReloadHomePlayerMode();
}

void TopBar::CheckShiftedWidgets(auto& expect, auto& bar, auto& referenceWidgets, auto& pieces, RECT& initial,
    HWND& center, COLORREF& openColor, const POINT& sample, auto& captureHome, RECT& home, RECT& status,
    RECT& shiftedWidget, RECT& shiftedClock) {
    GetWindowRect(referenceWidgets.Handle(),&shiftedWidget);GetWindowRect(bar.left->Handle(),&shiftedClock);
    expect(shiftedWidget.right<=shiftedClock.left,"metric capsules move with the date group without overlapping");
    CheckExpandedBounds(expect, bar, pieces, initial, center, openColor, sample, captureHome, home, status);
    HRGN region=CreateRectRgn(0,0,0,0);RECT relative=home;
    CheckRoundedRegion(expect, center, region, relative);
}

bool TopBar::CheckHomeDetails(auto& report, auto& expect, auto& bar, auto& referenceWidgets, auto& rightWidgets,
    auto& pieces, auto& initial, auto& center, auto& openColor, auto& sample, auto& captureHome, auto& home, auto& status,
    auto& fixture) {
    RECT shiftedWidget{},shiftedClock{};
    bool suppressed=false,restored=false;
    const auto ownDetail=[&](bool own){
        bar.HoldCompactForDetail(own);
        if(own){bar.ShowReferenceHome(false,true);bar.Layout();suppressed=!IsWindowVisible(center);}
        else{bar.Layout();restored=IsWindowVisible(center);bar.ReturnToCompanionHome(true);}
    };
    const auto detailCollision=[&](const RECT& footprint){
        return CheckDetailFootprint(bar, referenceWidgets, rightWidgets, footprint);
    };
    expect(DetailPanel::CheckHomeGeometry(home,L"wifi",report,ownDetail,detailCollision)&&suppressed&&restored,
           "reduced-motion Wi-Fi reserves the real full Home outline in both shelf lanes; Back returns once");
    CheckShiftedWidgets(
        expect, bar, referenceWidgets, pieces, initial, center, openColor, sample, captureHome, home, status, shiftedWidget, shiftedClock);
    if (CheckNoticeChanges(expect, fixture, bar, pieces, center)) return false;
    CheckHomeClose(expect, fixture, bar, center, home);
    CheckDetailOrientation(report, expect, bar, referenceWidgets, rightWidgets, home, detailCollision);
    return true;
}

bool TopBar::CheckCompanionScene(auto& report, auto& expect, auto& fixture, auto& migratedStatus, auto& statusHost,
    auto& bar, auto& moved, auto& referenceWidgets, auto& rightWidgets, auto& pieces) {
    RECT initial{};bar.glance->VisibleFootprint(initial);
    auto center=bar.glance->Handle();
    COLORREF closedColor=CLR_INVALID,openColor=CLR_INVALID;
    const POINT sample{(initial.left+initial.right)/2,initial.top+LONG(std::lround(5*bar.glance->Scale()))};
    expect(Scene(pieces,center,85,DataFolder()+L"\\reference-bar-idle.png",&closedColor,sample),"capture the entire collapsed band and its groups");
    CheckCompactParts(expect, bar, center);
    // Provide a local, deterministic endpoint for shareable screenshots; never use a private device name.
    bar.companionOutput=L"Desktop audio";bar.volume=54;bar.muted=false;bar.DrawReferenceHome();
    const auto captureHome=[&](const wchar_t* name){
        const auto savedMedia=bar.media;
        return CaptureMediaFixture(bar, center, name, savedMedia);
    };
    CheckHomeMount(expect, bar, center);
    RECT home=bar.referenceHomeBounds, status{};GetWindowRect(bar.right->Handle(),&status);
    if (!CheckHomeDetails(report, expect, bar, referenceWidgets, rightWidgets, pieces, initial, center, openColor, sample, captureHome, home, status, fixture)) return false;
    CheckCompanionConcealment(
        report, expect, fixture, migratedStatus, statusHost, bar, moved, referenceWidgets, rightWidgets, pieces, initial, center, closedColor, openColor, home);
    CheckQuickPlate(report, expect, fixture, bar, center, captureHome);
    return true;
}

bool TopBar::CheckCompanionHosts(auto& report, auto& expect, auto& fixture) {
    Dock migratedStatus(false);
    const HWND statusHost=migratedStatus.StatusWindow();
    TopBar bar(false);bar.probe=true;bar.media=MediaCard::Sample();bar.activities={};activity::Item timer;timer.kind=activity::Kind::Timer;timer.seconds=42;timer.total=100;bar.activities.push_back(timer);
    RECT moved{};
    CheckMigratedStatus(expect, migratedStatus, bar, moved);
    CheckCompanionCalendar(expect, bar);
    CheckIdleDock(expect, migratedStatus, statusHost, bar, moved);
    CheckCapsuleDrop(expect, bar);
    BarWidgets referenceWidgets(true,[&bar](RECT& free){return bar.CompanionWidgetLane(free);},BarWidgets::Slot::Left);
    referenceWidgets.readMedia=[&bar]()->const MediaSession::State&{return bar.media;};
    BarWidgets rightWidgets(true,[&bar](RECT& free){return bar.CompanionWorldLane(free);},BarWidgets::Slot::Right);
    ConnectReferenceWidgets(bar, referenceWidgets, rightWidgets);
    const std::vector<HWND> pieces={referenceWidgets.Handle(),bar.left->Handle(),bar.right->Handle(),statusHost,rightWidgets.Handle(),bar.glance->Handle()};
    CheckHomePose(report, expect, bar, moved, referenceWidgets, rightWidgets);
    expect(IsWindowVisible(rightWidgets.Handle()),"the curated CPU and memory widget actually renders in the right lane");
    return CheckCompanionScene(report, expect, fixture, migratedStatus, statusHost, bar, moved, referenceWidgets, rightWidgets, pieces);
}

void TopBar::CheckExpandedHome(auto& expect, auto& fixture, auto& hidden) {
    TopBar sample(false);
    SetUpHomeSample(expect, sample);
    const RECT empty=sample.referenceHomeBounds;
    const float emptyHeight=sample.referenceHeight;
    sample.media=MediaCard::Sample();
    const companion::Row track{L"@media",L"Local fixture",L"","play"};
    sample.glanceRows={track};
    CheckPlayerSample(expect, sample);
    sample.media.appId=L"One TaskBar Fixture";sample.media.title=L"샘플 트랙";sample.media.artist=L"One TaskBar";
    sample.SyncHomeStack(false);sample.DrawReferenceHome();
    const auto artSize=[&]{
        for(const auto& hit:sample.referenceMediaSpots)if(hit.first==int(companion_home::Id::Art))return hit.second.bottom-hit.second.top;
        return 0.f;
    };
    const float small=sample.homeStack.cards.front().body,smallHit=artSize();
    auto savePlayer=[&](const wchar_t* name){
        RECT crop=sample.referenceHomeBounds;const HWND win=sample.glance->Handle();
        MapWindowPoints(nullptr,win,reinterpret_cast<POINT*>(&crop),2);
        return companion_capture::Save(win,crop,DataFolder()+L"\\"+name,0x17191F,nullptr,true);
    };
    expect(!sample.homeLargeCover && small<=131 && smallHit>0 && smallHit<40 && savePlayer(L"home-nowbar-default.png"),
        "default preference paints real 130-DIP Now Bar player with title artwork action");
    fixture.Set("NowBarLargeCover",Json::Of(true));data::Save(L"settings.json",fixture);sample.ReloadHomePlayerMode();
    const float large=sample.homeStack.cards.front().body;
    CheckNetworkFixture(expect, fixture, sample, artSize, small, savePlayer, large);
    FrameClock::Instance().Stop(&sample.homeStack);sample.homeStack.Step(.075);sample.DrawReferenceHome();
    CheckPlayerContraction(expect, fixture, sample, artSize, small, large);
    const auto clock=companion::Rows(sample.activities,nullptr).front();
    CheckHomeStackMotion(expect, fixture, hidden, sample, empty, emptyHeight, track, clock);
}

bool TopBar::CheckCompanion(std::string& report){
    bool ok=true;auto expect=[&](bool value,const char* label){report+=(value?"PASS ":"FAIL ")+std::string(label)+"\n";ok=value&&ok;};
    CheckOpeningSpring(expect);
    Json original; if(!data::Load(L"settings.json",original)) return false;
    Json fixture=original;fixture.Set("CompanionTopBar",Json::Of(true));fixture.Set("DockEdge",Json::Of(1.));fixture.Set("DexDesktop",Json::Of(true));
    fixture.Set("NowBarLargeCover",Json::Of(false));fixture.Set("Animations",Json::Of(false));fixture.Set("UIVersion",Json::Of(95.));
    fixture.Set("Blur",Json::Of(true));fixture.Set("LightEffects",Json::Of(false));
    CheckCompanionTheme(report, ok, expect, fixture);
    activity::Item hidden;hidden.kind=activity::Kind::LoginCode;hidden.title=L"654321";
    const auto privateRows=companion::Rows({hidden},nullptr);expect(!privateRows.empty()&&privateRows[0].title.find(L"654321")==std::wstring::npos,"private notice contents are not replicated on the board");
    // The expanded Home fixture drives only this process's HWND and synthetic rows.
    // No media/clock commands, app launches, notifications or global input.
    CheckExpandedHome(expect, fixture, hidden);
    LauncherPanel::KeepOnDeactivate(true);
    if (!CheckCompanionHosts(report, expect, fixture)) return false;
    LauncherPanel::KeepOnDeactivate(false);
    fixture.Set("CompanionTopBar",Json::Of(false));fixture.Set("DexDesktop",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();
    expect(!style::companionBar&&style::dockEdge==1,"turning the mode off restores the saved dock edge");
    expect(data::Save(L"settings.json",original),"isolated settings restored");style::Reload();return ok;
}
bool FullscreenMedia::CheckActivityHub(std::string& report){
    bool ok=true;auto expect=[&](bool value,const char* label){report+=(value?"PASS ":"FAIL ")+std::string(label)+"\n";ok=value&&ok;};
    FullscreenMedia f;f.surface=std::make_unique<Surface>(L"One TaskBar · 활동 보드 검증",false);
    f.surface->Place(100,85,920,520);f.hubEnabled=true;f.Probe(false);f.ProbeViewport(920,520);f.surface->Show();f.Paint();Settle(100);
    expect(std::abs((f.pillBounds.left + f.pillBounds.right) / 2 - 460) < 1, "open player stays in the middle without a side board");
    expect(SaveProbeWindow(f.surface->Handle(),DataFolder()+L"\\companion-fullscreen-wide.png"),"capture the wide full-player layout");
    f.surface->OnMessage([&](UINT m, WPARAM w, LPARAM l, LRESULT& result) {
        return m == WM_TIMER && w == 92 && f.Message(m, w, l, result);
    });
    {
        // The open player is a card of the same stack: a swipe on its cover shows the timer in its place.
        const float cx = 460, cy = f.pillBounds.top + 60;
        f.PillInput(WM_LBUTTONDOWN, cx, cy);
        f.PillInput(WM_MOUSEMOVE, cx - 120, cy);
        Settle(40);
        SaveProbeWindow(f.surface->Handle(), DataFolder() + L"\\stack-open-drag.png");
        f.PillInput(WM_LBUTTONUP, cx - 120, cy);
        Settle(380);
        expect(f.pillKey == L"fixture:timer" && f.target == 1 && f.open > .99, "swipe on the open player shows the timer there");
        expect(SaveProbeWindow(f.surface->Handle(), DataFolder() + L"\\stack-open-timer.png"), "capture the timer in the player's place");
        f.TurnPill(-1);
        Settle(380);
        expect(f.pillKey.empty() && f.target == 1, "swiping back returns to the open player");
    }
    f.Probe(true);
    f.ProbeViewport(800, 510);
    Settle(120);
    const float x = 400, y = 444;
    expect(SaveProbeWindow(f.surface->Handle(), DataFolder()+L"\\stack-media.png"), "stacked media pill");
    f.PillInput(WM_LBUTTONDOWN, x, y);
    f.PillInput(WM_MOUSEMOVE, x-78, y);
    f.PillInput(WM_LBUTTONUP, x-78, y);
    Settle(370);
    expect(f.pillKey == L"fixture:timer" && !f.pillHeld, "swipe reveals timer");
    f.PillInput(WM_LBUTTONDOWN, x, y);
    f.PillInput(WM_LBUTTONUP, x, y);
    Settle(90);
    SaveProbeWindow(f.surface->Handle(), DataFolder()+L"\\stack-expanding.png");
    Settle(320);
    expect(f.pillExpand == 1 && f.pillBounds.bottom == 486 && f.pillBounds.top < 350, "activity grows from bottom");
    SaveProbeWindow(f.surface->Handle(), DataFolder()+L"\\stack-timer.png");
    f.TurnPill(-1);
    Settle(350);
    expect(f.pillKey.empty() && !f.pillOpen, "reverse returns to media");
    f.Probe(false);
    f.hubEnabled=false;f.Paint();expect(f.pillBounds.right==0,"the setting turned off leaves the player alone");
    f.Close();return ok;
}
} // namespace otb
