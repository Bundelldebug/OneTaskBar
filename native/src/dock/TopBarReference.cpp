#include "dock/CompanionClock.h"
#include "gfx/Colours.h"
#include "dock/TopBar.h"
#include "system/Brightness.h"
#include "core/RustFeatures.h"
#include "ui/QuickLook.h"
#include "ui/Readability.h"
#include "dock/CompanionHomeContent.h"
#include "system/AudioWatcher.h"
#include "dock/CompanionAppearance.h"

#include "activity/OrielActivities.h"
#include "dock/BarWidgets.h"
#include "dock/MediaDrop.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/LiveActivityView.h"
#include "ui/Style.h"

#include <algorithm>
#include <cmath>
#include <windowsx.h>

namespace otb {
namespace {
constexpr float kTop = 8, kHeight = 34;
constexpr int kReferenceClock = 1;
constexpr UINT_PTR kHomeLeave = 83;

void Round(ID2D1DeviceContext* c, D2D1_RECT_F r, float radius, D2D1_COLOR_F ink) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    Com<ID2D1SolidColorBrush> b;
    if (SUCCEEDED(c->CreateSolidColorBrush(ink,b.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),b.Get());
}

std::wstring Time(const SYSTEMTIME& now, bool suffix = false) {
    wchar_t result[64]{};
    GetTimeFormatEx(loc::Locale(),TIME_NOSECONDS,&now,nullptr,result,64);
    (void)suffix;
    return result;
}

}

void TopBar::ArrangeReferenceSlots(const RECT& monitor, const float& scale, auto& slots, auto& place) {
    const auto physical=[&](float x){return monitor.left+LONG(std::lround(x*scale));};
    const auto band=[&](float x,float end) {
        return RECT{physical(x),referenceY,physical(end),referenceY+LONG(std::lround(kHeight*scale))};
    };
    referenceLeftBase=band(slots.clockX,slots.clockX+slots.status);
    const float clipboardWidth=slots.quickWidth>0?38.f:0.f;
    referenceRightBase=band(slots.quickX,slots.quickX+std::max(1.f,clipboardWidth));
    if(!HomeInMotion()) referenceShift=0;
    place(*left,slots.clockX-referenceShift/scale,slots.status);
    left->SetInputArea({0,0,slots.status,kHeight},kHeight/2);
    referenceShowQuick=clipboardWidth>0;
    parts.clear();
    if(referenceShowQuick)parts={{kCompanionClipboard,0,clipboardWidth}};
    place(*right,slots.quickX+referenceShift/scale,std::max(1.f,clipboardWidth));
    right->SetInputArea({0,0,clipboardWidth,kHeight},kHeight/2);
    compactMaterial = true;
    const auto paintPlate = [](Surface& surface, float width) {
        const D2D1_RECT_F shape{0, 0, width, kHeight};
        dock_look::ConfigureBackdrop(surface);
        surface.SetGlassShape(shape, kHeight / 2);
        surface.DrawPlate([&](ID2D1DeviceContext* c) {
            if (width > 0) material::DockPlate(c, shape, kHeight / 2);
        });
    };
    paintPlate(*left, slots.status);
    paintPlate(*right, clipboardWidth);

    DrawReferenceStatus();
    LayoutGlance(monitor);
    DrawReferenceRight();
    UpdateCompanionOffsets();
}

void TopBar::LayoutReference(const RECT& monitor,const SYSTEMTIME& now) {
    const HMONITOR display=MonitorFromRect(&monitor,MONITOR_DEFAULTTOPRIMARY);
    for (auto* item : {left.get(), right.get(), glance.get()}) {
        item->SetSmoothViewport(true);
        item->UseMonitorDpi(display);
    }
    const float scale=right->Scale();
    const float available=(monitor.right-monitor.left)/scale;
    referenceCenter=(monitor.left+monitor.right)/2;
    referenceY=monitor.top+int(std::lround(kTop*scale));
    referenceTime=companion_clock::Time(now);
    WeatherReport weather;
    referenceWeather=Weather::Instance().Current(weather) ?
        std::to_wstring(int(std::lround(weather.temperature)))+L"°" : L"";
    const float status=24+companion_clock::TimeWidth()+
        (referenceWeather.empty()?0:10+draw::TextWidth(referenceWeather,13,DWRITE_FONT_WEIGHT_NORMAL));
    const auto slots=companion_look::Arrange(available,status);
    referenceNormalWidth=slots.home; referenceMonitorWidth=available;
    referenceLimit=companion_home::HomeWidth(slots.home,available,homeLargeCover&&media.active&&bool(media.cover));
    referenceCompact=slots.compact;
    leftParts={{kReferenceClock,0,slots.status}};
    const auto place=[&](Surface& item,float x,float width){
        RECT desired{monitor.left+LONG(std::lround(x*scale)),referenceY,0,referenceY+LONG(std::lround(kHeight*scale))},old{};
        desired.right=desired.left+LONG(std::lround(width*scale));
        if (!GetWindowRect(item.Handle(),&old) || old.top!=desired.top ||
            old.right-old.left!=desired.right-desired.left || old.bottom-old.top!=desired.bottom-desired.top)
            item.Place(desired.left,desired.top,desired.right-desired.left,desired.bottom-desired.top);
    };
    ArrangeReferenceSlots(monitor, scale, slots, place);
}

void TopBar::DrawReferenceStatus() {
    if(concealed || leftParts.empty()) return;
    if(calendarSourceHidden)return;
    const float width=leftParts.front().width;
    left->Draw([&](ID2D1DeviceContext* c){PaintCalendarSource(c,width);});
}

void TopBar::SetCalendarSourceHidden(bool hidden) {
    if(!left || calendarSourceHidden==hidden)return;
    calendarSourceHidden=hidden;
    // A source that is covered must have no native input region (including after a z-order refresh).
    if(!hidden && style::companionBar && !concealed)DrawReferenceStatus();
    left->SetPresentation(hidden?0.f:1.f,!hidden);
}

void TopBar::PaintCalendarSource(ID2D1DeviceContext* c,float width) const {
        const float mid=kHeight/2;
        if (hover == kReferenceClock) Round(c, {0, 0, width, kHeight}, mid, CompactDockInk(0, .065f));
        float x=12;
        const auto text=[&](const std::wstring& value,float size,DWRITE_FONT_WEIGHT weight,float opacity){
            const float length=draw::TextWidth(value,size,weight);
            if(x+length>width-8)return false;
            draw::Label(c,value,size,weight,Align::Leading,{x,0,x+length+1,kHeight},CompactDockInk(0, opacity),false);
            x+=length+8;
            return true;
        };
        // The time is never elided in favor of a secondary metric.
        text(referenceTime,companion_clock::kTimeSize,DWRITE_FONT_WEIGHT_SEMI_BOLD,1);
        if(!referenceWeather.empty()) text(referenceWeather,13,DWRITE_FONT_WEIGHT_NORMAL,.78f);
}

void TopBar::ReloadReferenceOptions() {
    ReloadHomePlayerMode();
    // Widget ownership, per-side placement and the world zone are read by the widget settings owner.
}
void TopBar::DrawReferenceRight() {
    if(concealed || !referenceShowQuick) return;
    if(fixedSourceSuppressed){for(size_t i=0;i<3;i++)if(fixedWings[i]&&fixedWings[i]->Visible())DrawFixedWing(i);return;}
    right->Draw([&](ID2D1DeviceContext* c){
        for(const auto& part:parts) {
            const float x=part.left, end=x+part.width;
            const bool hot=hover==part.id;
            if(hot)Round(c,{x+2,2,end-2,kHeight-2},15,CompactDockInk(1,.10f));
            if(x>0)Round(c,{x-.5f,9,x+.5f,kHeight-9},.5f,CompactDockInk(1,.16f));
            PaintFixedInk(c,part.id,{x,0,end,kHeight},1,hot);
        }
    });
}

bool TopBar::CompanionWorldLane(RECT& lane) const {
    if(!style::companionBar || concealed || IsRectEmpty(&referenceWorldLane))return false;
    lane=referenceWorldLane;
    return right && right->Visible() && lane.right-lane.left>=int(std::ceil(40*right->Scale()));
}

void TopBar::ShiftReferenceLanes(float delta) {
    const int shift=int(std::lround(std::max(0.f,delta)*glance->Scale()));
    referenceShift=shift;
    UpdateCompanionOffsets();
}

bool TopBar::HomeInMotion()const {return referenceHome.goal>0 || referenceHome.moving;}

void TopBar::RetireHomeIntoDetail(){
    if(!style::Animations()){ShowReferenceHome(false,true);return;}
    KillTimer(glance->Handle(),kHomeLeave);
    homeDetailFade=.0001;
    FrameClock::Instance().Run(&homeDetailFade,[this](double dt){
        homeDetailFade=std::min(1.,homeDetailFade+companion_motion::UpperDelta(dt, style::Pace())/.17);
        if(homeDetailFade>=1){ShowReferenceHome(false,true);return false;}
        DrawReferenceHome();return true;
    });
}
void TopBar::AnimateReferenceHome(bool& open, bool& immediate) {
    if(open){
        ClearInlineNotice();
        HideSatellites();
        referenceScroll=0;referencePlayer.ringed=true;referencePlayer.EnableRipple(true);referencePlayer.Reset();homeNoticeMeasured=false;
        if (!probe) {
            if (!homeRadios) homeRadios=std::make_unique<Radios>(glance->Handle(),false);
            if (!homeBrightness) homeBrightness=std::make_unique<Brightness>(glance->Handle());
            homeBrightness->Refresh();
        }
        if(!referenceHome.moving) referenceCompactHovered=glanceHover;
        if(drop && drop->Visible())drop->HideNow();
        HideActivities();
        referenceStash=activity::oriel::Stash().size();
        referenceHasMedia=media.active;
        SyncHomeStack(false);
        referencePressed=false;
        SetTimer(glance->Handle(),kHomeLeave,65,nullptr);
    }
    if (!open) frame_timer::Stop(glance->Handle(), kHomeLoading);
    referenceHome.Target(open,style::Animations()&&!immediate);
    if(!referenceHome.moving){
        if(open)DrawReferenceHome();
        else {KillTimer(glance->Handle(),kHomeLeave);if(companionExternalFootprint&&IsRectEmpty(&externalFootprint))companionExternalFootprint({});Layout();}
        return;
    }
    FrameClock::Instance().Run(&referenceHome,[this](double dt){
        if(concealed || !style::companionBar)return false;
        const bool moving=referenceHome.Step(companion_motion::UpperDelta(dt, style::Pace()));
        if(HomeInMotion())DrawReferenceHome();
        else {KillTimer(glance->Handle(),kHomeLeave);if(companionExternalFootprint&&IsRectEmpty(&externalFootprint))companionExternalFootprint({});Layout();}
        return moving;
    });
    DrawReferenceHome();
}

void TopBar::ShowReferenceHome(bool open,bool immediate) {
    if(homeDetailFade>0){FrameClock::Instance().Stop(&homeDetailFade);homeDetailFade=0;}

    if(!style::companionBar || concealed) return;
    if(!open)homeLegibility=-1;
    if(!open && (referenceVolumePreview>=0||referenceBrightnessPreview>=0||referenceDownId)){
        referenceVolumePreview=referenceBrightnessPreview=-1;
        if(GetCapture()==glance->Handle()) ReleaseCapture();
    }
    if(!immediate && referenceHome.goal==(open?1.:0.) && (referenceHome.moving || referenceHome.value==referenceHome.goal))return;
    if(open&&beforeCompanionOpen)beforeCompanionOpen(CompanionPanel::Home);
    referenceHoveredId=referenceDownId=0;
    if(!open){
        referencePlayer.Stop(glance->Handle());referencePlayer.CancelSeek();
        FrameClock::Instance().Stop(&homeNoticeSpace);
        homeNoticePressed.clear();
        ResetHomeNoticeSwipe();
    }
    return AnimateReferenceHome(open, immediate);
}

void TopBar::PaintReferenceGlass(const D2D1_RECT_F& shape, float corner) {
    glance->SetDockGlass(false);
    glance->SetBackdropBlur(-1);
    // Use the default Quick/LauncherPanel backdrop, clipped to the same moving rounded outline as input.
    glance->SetGlassShape(shape, corner);
    const bool live=style::PanelBackdrop() && glance->HasBackdrop();
    glance->SetBackdropHidden(!live);
    glance->DrawPlate([&](ID2D1DeviceContext* c) {
        if(!live)companion_look::Solid(c,shape,corner,style::Day()?D2D1::ColorF(colour::kHomeLight):D2D1::ColorF(colour::kHomeDark));
        material::GlassPlate(c,shape,corner,true,homeLegibility);
    });
}

void TopBar::DrawHomeFrame(const float& scale, ID2D1DeviceContext*& context, auto& state) {
    state.brightness=referenceBrightnessPreview>=0?referenceBrightnessPreview:referenceBrightness;
    if(homeRadios){const auto radios=homeRadios->Read();state.bluetoothKnown=radios.known&&(!radios.bluetoothPresent||radios.bluetoothStateKnown);state.bluetoothPresent=radios.bluetoothPresent;state.bluetoothOn=radios.known && radios.bluetoothPresent && radios.bluetoothOn;}
    state.wifiConnected=network.present&&network.connected;
    if(state.wifiConnected)state.wifiCaption=network.network;
    if(homeQuickSnapshot&&referenceHome.goal>0){
        auto quick=homeQuickSnapshot();
        if(state.bluetoothOn||!state.bluetoothKnown)state.bluetoothCaption=std::move(quick.bluetooth);
    }
    state.stash=referenceStash;
    state.hovered=companion_home::Id(referenceHoveredId);
    state.down=companion_home::Id(referenceDownId);
    referenceMediaSpots.clear();
    homeActivitySpots.clear();
    state.drawPlayer=[&](D2D1_RECT_F stackBox,float stackOpacity){
        DrawHomeStack(context,stackBox,stackOpacity,[&](D2D1_RECT_F box,float opacity,bool enabled,float poster){
            const auto& track=enabled?media:homeLastMedia;
            const float width=box.right-box.left;
            referencePlayerScale=std::min(1.f,width/270.f);
            referencePlayerLeft=box.left;referencePlayerTop=box.top;
            const float sc=referencePlayerScale;
            auto add=[&](int key,const D2D1_RECT_F& area){
                if(enabled&&referencePlayer.Enabled(key,track)&&(key!=int(companion_home::Id::Art)||MediaCard::CanOpen(media)))referenceMediaSpots.emplace_back(key,
                    D2D1::RectF(box.left+area.left*sc,box.top+area.top*sc,box.left+area.right*sc,box.top+area.bottom*sc));
            };
            MediaCard::Hooks hooks;
            hooks.spot=add;
            hooks.press=[&](int key,const D2D1_RECT_F& area,const std::function<void()>& paint){add(key,area);paint();};
            auto layer=D2D1::LayerParameters1(box);layer.opacity=opacity;context->PushLayer(layer,nullptr);
            D2D1_MATRIX_3X2_F old;context->GetTransform(&old);
            context->SetTransform(D2D1::Matrix3x2F::Scale(sc,sc)*D2D1::Matrix3x2F::Translation(box.left,box.top)*old);
            referencePlayer.SetPoster(poster);
            referencePlayer.SetRippleOrigin({-1,-1});
            if(opacity>=1 && enabled && !referenceHome.moving && referenceScroll==0) hooks.over=glance.get();
            referencePlayer.Draw(context,{0,0,width/sc,(box.bottom-box.top)/sc},now_player::radius,track,companionOutput,scale*sc,hooks);
            context->SetTransform(old);context->PopLayer();
        });
    };
}

void TopBar::AnimateNoticeSpace() {
    homeNoticeSpace.Start(homeNoticeContentHeight,.26,1.);
    FrameClock::Instance().Run(&homeNoticeSpace,[this](double dt){
        if(concealed || referenceHome.goal<=0)return false;
        homeNoticeSpace.Step(companion_motion::UpperDelta(dt, style::Pace()));
        DrawReferenceHome();
        return homeNoticeSpace.Moving();
    });
}

void TopBar::PopulateHomeState(auto& state) {
    if(!glanceRows.empty() && glanceRows[companion::Find(glanceRows,glanceKey)].key!=L"@media"){
        const auto& live=glanceRows[companion::Find(glanceRows,glanceKey)];
        state.identity=live.key==L"@media"?loc::T(media.playing?L"지금 재생 중":L"일시정지"):GlanceCaption(live);
        state.identityGlyph=live.key==L"@day"?"home":live.glyph.c_str();
    }
    state.endpoint=companionOutput;
    state.audio=!companionOutput.empty();
    state.muted=muted;
    state.volume=referenceVolumePreview>=0?referenceVolumePreview:volume;
}

void TopBar::DrawHomeControls(const float& scale, const float& width, auto& face, const float& height, const float& compact,
    const float& centerX, const D2D1_RECT_F& shape, const float& ink, const float& corner, ID2D1DeviceContext*& context) {
    const float compactInk=homeDetailFade?0.f:companion_motion::CompactInk(float(referenceHome.value),ink);
    if (referenceCompactHovered && compactInk > 0)
        companion_look::Solid(context, shape, corner, companion_look::StripInk(.065f * compactInk));
    if(compactInk>.001f && !glanceRows.empty()){
        // Carry the actual outgoing glyph, title and cover through the seam on the same HWND.
        const auto& row=glanceRows[companion::Find(glanceRows,glanceKey)];
        D2D1_MATRIX_3X2_F saved;context->GetTransform(&saved);
        const float design=glanceDrawWidth>0?glanceDrawWidth:compact;
        context->SetTransform(D2D1::Matrix3x2F::Scale(compact/design,1)*
            D2D1::Matrix3x2F::Translation(centerX-compact*.5f,0)*saved);
        PaintGlanceFace(context,row,GlanceCaption(row),design,compactInk*(.4f+.6f*glanceAmount));
        context->SetTransform(saved);
    }
    if(ink<.005f)return;
    context->PushAxisAlignedClip({shape.left+8,0,shape.right-8,shape.bottom-7},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    companion_home::Readout state;
    SYSTEMTIME now{};GetLocalTime(&now);
    state.date=loc::Date(now,face.narrow?L"M월 d일":L"M월 d일 dddd");
    state.time=Time(now);
    PopulateHomeState(state);
    DrawHomeFrame(scale, context, state);
    if(!homeNoticeRows.empty())state.drawNotices=[&](D2D1_RECT_F area,float opacity){DrawHomeNotices(context,area,opacity);};
    state.noticeCount=homeNoticeCount;
    state.clearBox=[&](D2D1_RECT_F box){
        box.top=std::max(box.top,referenceScroll);
        box.bottom=std::min(box.bottom,referenceScroll+height);
        if(box.bottom>box.top)homeNoticeClear=box;
    };
    state.viewTop=referenceScroll;
    state.viewBottom=referenceScroll+height;
    D2D1_MATRIX_3X2_F original;context->GetTransform(&original);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0,-referenceScroll)*original);
    companion_home::Paint(context,face,state,centerX-width/2,ink);
    context->SetTransform(original);
    context->PopAxisAlignedClip();
}

void TopBar::ApplyHomeShape(const float& scale, const float& w, auto& face, const float& h, const float& hostW,
    const float& hostH, const int& x) {
    glance->ResetElasticPose();
    const float compact=referenceChipWidth>0?referenceChipWidth:referenceCompact;
    const auto pose=companion_motion::Panel(float(referenceHome.value),0,compact,kHeight,w,h);
    const float cx=hostW/2;
    const float width=std::min(hostW,std::max(kHeight,pose.w)),height=std::min(hostH,std::max(27.f,pose.h));
    const D2D1_RECT_F shape{cx-width/2,0,cx+width/2,height};

    const float ink=float(referenceHome.Ink()*(1-homeDetailFade));
    const float corner=quick_look::PanelCorner(width,height);
    glance->SetInputArea(shape,corner);
    referenceHomeBounds={x+LONG(std::floor(shape.left*scale)),referenceY,x+LONG(std::ceil(shape.right*scale)),referenceY+LONG(std::ceil(height*scale))};
    ShiftReferenceLanes((width-referenceCompact)*.50f);
    if(companionExternalFootprint&&IsRectEmpty(&externalFootprint))companionExternalFootprint(referenceHomeBounds);
    if(referenceHome.goal>0 && homeLegibility<0)homeLegibility=readability::For(referenceHomeBounds,scale);
    PaintReferenceGlass(shape, corner);
    if(!glance->Visible())glance->Show();
    homeNoticeSpots.clear();
    homeNoticeClear={};
    glance->Draw([&](ID2D1DeviceContext* c){
        DrawHomeControls(scale, w, face, h, compact, cx, shape, ink, corner, c);
    });
    if(referenceHome.goal>0)referencePlayer.Update(glance->Handle(),referenceHasMedia,media);
}

void TopBar::DrawReferenceHome() {
    const float scale=glance->Scale();
    const float w=referenceLimit;
    MeasureHomeNotices(w);
    if(!homeNoticeMeasured || !style::Animations()) {
        homeNoticeMeasured=true;
        homeNoticeSpace=Tween{};
        homeNoticeSpace.value=homeNoticeSpace.to=homeNoticeContentHeight;
    } else if(referenceHome.goal>0 && std::abs(homeNoticeSpace.to-homeNoticeContentHeight)>.01f) {
        AnimateNoticeSpace();
    }
    const companion_home::Layout face(w,referenceHasMedia,referenceStash!=0,-1,referenceBrightness>=0,homeNoticeSpace.value,homeStack.Space());
    MONITORINFO mi{sizeof(mi)};
    const float available=GetMonitorInfoW(MonitorFromWindow(glance->Handle(),MONITOR_DEFAULTTONEAREST),&mi)
        ?std::max(100.f,(mi.rcWork.bottom-referenceY)/scale-10.f):face.height;
    // Keep a busy inbox scrollable rather than turning the wide panel into a tall sheet.
    const float viewLimit=w>=610?std::min(available,526.f):available;
    const float h=std::min(face.height,viewLimit);
    referenceOverflow=std::max(0.f,face.height-h);referenceScroll=std::clamp(referenceScroll,0.f,referenceOverflow);
    referenceHeight=h;
    // Size the backing once for both endpoints. Only the rounded viewport and
    // clip animate; growing every backing texture per frame would churn DWM.
    const float noticeReserve=homeNoticeSpace.Moving()?std::max(homeNoticeSpace.from,homeNoticeSpace.to)-homeNoticeSpace.value:0;
    const float heldHeight=std::min(viewLimit,face.height+noticeReserve+homeStack.Space(true)-homeStack.Space());
    const float hostW=w+28,hostH=std::max(heldHeight,h)+58;
    const int x=referenceCenter-int(std::lround(hostW*scale/2));
    const int pw=int(std::lround(hostW*scale)),ph=int(std::lround(hostH*scale));
    RECT current{};GetWindowRect(glance->Handle(),&current);
    if(current.left!=x || current.top!=referenceY || current.right-current.left!=pw || current.bottom-current.top!=ph){
        glance->Place(x,referenceY,pw,ph);
    }
    ApplyHomeShape(scale, w, face, h, hostW, hostH, x);
}

void TopBar::ResetReferenceInteraction(){
    ClearInlineNotice();
    HideSatellites();
    FrameClock::Instance().Stop(&homeDetailFade);homeDetailFade=0;
    FrameClock::Instance().Stop(&homeStack);homeStack.cards.clear();homeLastMedia={};homeActivitySpots.clear();homeActivityPressed.clear();
    FrameClock::Instance().Stop(&homeNoticeSpace);homeNoticeMeasured=false;homeNoticePressed.clear();ResetHomeNoticeSwipe();
    referencePlayer.Stop(glance->Handle());referencePlayer.CancelSeek();referenceMediaSpots.clear();
    FrameClock::Instance().Stop(&referenceHome);
    FrameClock::Instance().Stop(&glanceAmount);
    KillTimer(glance->Handle(),kHomeLeave);
    glancePreview=glanceHover=referencePressed=false;
    referenceHome.Rest(0);glanceAmount=1;glanceAccent.Kick(false);
    referenceShift=0;glanceAway=0;glanceReturnAt=0;
    referenceDownId=referenceHoveredId=0;referenceVolumePreview=referenceBrightnessPreview=-1;
    if(GetCapture()==glance->Handle())ReleaseCapture();
}
void TopBar::DismissReferenceHome(bool escape,bool clicked,POINT pointer) {
    if(referenceHome.goal>0 && (escape || (clicked && !glance->ElasticContains(pointer))))
        ShowReferenceHome(false);
}

bool TopBar::CompleteHomeSlider(auto& layout, const float& x, auto& hit, auto& commitVolume, const int& down) {
    using companion_home::Id;
    referenceDownId=0;
    if(down||referenceHoveredId)DrawReferenceHome();
    if(referenceVolumePreview>=0){
        const int level=layout.LevelAt(x);
        referenceVolumePreview=-1;
        if(GetCapture()==glance->Handle()) ReleaseCapture();
        if(referenceHome.goal>0)commitVolume(level);
        DrawReferenceHome();
        return true;
    }
    if (referenceBrightnessPreview>=0) {
        const int level=layout.LevelAt(x,Id::Brightness);
        referenceBrightnessPreview=-1;
        if(GetCapture()==glance->Handle())ReleaseCapture();
        if (referenceHome.goal>0 && referenceBrightness>=0 && homeBrightness && !probe) {
            homeBrightness->Set(level);
            referenceBrightness=level;
        }
        DrawReferenceHome();
        return true;
    }
    if(GetCapture()==glance->Handle())ReleaseCapture();
    if(referenceHome.moving || referenceHome.goal<=0 || !down || down!=int(hit))return true;
    if(const auto* page=companion_home::Page(hit)){
        if(openHomeDetail){openHomeDetail(page);RetireHomeIntoDetail();}
        else if(!probe) {
            ShowReferenceHome(false);
            if(hit==Id::Sound&&openSound)openSound();
            else shell::Open(companion_home::SystemPage(page));
        }
        return true;
    }
    return false;
}

bool TopBar::UpdateNoticeSwipe(const float& x, const float& y) {
    auto& swipe=homeNoticeSwipe;
    const float dx=x-swipe.x,dy=y-swipe.y;
    if(!swipe.drag&&std::abs(dy)>12&&std::abs(dy)>std::abs(dx)){
        homeNoticePressed.clear();referenceDownId=0;ResetHomeNoticeSwipe();
    }else if(swipe.drag||(std::abs(dx)>=12&&std::abs(dx)>=std::abs(dy)*1.2f)){
        swipe.drag=true;
        const auto now=GetTickCount64();
        if(now>swipe.last){swipe.velocity=(dx-swipe.offset)/float(now-swipe.last);swipe.last=now;}
        swipe.offset=dx;
        DrawReferenceHome();
        return true;
    }
    return false;
}

void TopBar::CommitHomeVolume(auto& layout, const float& x, auto& liveLevel) {
    using companion_home::Id;
    if (referenceVolumePreview>=0) {
        const int level=layout.LevelAt(x);
        if(level!=referenceVolumePreview){referenceVolumePreview=level;liveLevel(Id::Level,level,false);DrawReferenceHome();}
    } else if (referenceBrightnessPreview>=0) {
        const int level=layout.LevelAt(x,Id::Brightness);
        if(level!=referenceBrightnessPreview){referenceBrightnessPreview=level;liveLevel(Id::Brightness,level,false);DrawReferenceHome();}
    }
}

void TopBar::InvokeHomeAction(auto& layout, const float& x, auto& hit, std::wstring& liveKey, int& liveAction,
    std::wstring& noticeAction, auto& commitVolume, auto& pressedLive, auto& pressedAction, auto& noticePressed) {
    using companion_home::Id;
    switch(hit){
    case Id::ActivityAction:
        if(!liveKey.empty()&&pressedLive==liveKey&&pressedAction==liveAction&&!probe)InvokeHomeActivity(liveKey,liveAction);
        break;
    case Id::NoticeCard:
        if(!noticeAction.empty() && noticePressed==noticeAction) {
            if(noticeAction==L"#clear"){if(clearHomeNotices)clearHomeNotices();}
            else ToggleHomeNotice(noticeAction);
        }
        break;
    case Id::Close:ShowReferenceHome(false);break;
    case Id::Theme:
    case Id::Mute:
        if(invokeHomeQuickAction && (hit==Id::Theme||!companionOutput.empty())){
            invokeHomeQuickAction(hit==Id::Theme?L"theme":L"mute");
            if(hit==Id::Mute&&audio&&!probe)audio->Read(volume,muted);
            DrawReferenceHome();
        }
        break;
    case Id::Level:commitVolume(layout.LevelAt(x));DrawReferenceHome();break;
    case Id::Quick:ShowReferenceHome(false);if(openQuick)openQuick();break;
    case Id::Previous:case Id::Play:case Id::Next:case Id::Shuffle:case Id::Repeat:
        if (!probe && referencePlayer.Enabled(int(hit), media))
            referencePlayer.Run(int(hit), session.get());
        break;
    case Id::Art:if(!probe&&MediaCard::CanOpen(media))MediaCard::OpenApp(media.appId);break;
    case Id::Stash:
        if(!probe && activity::oriel::openStash){ShowReferenceHome(false);activity::oriel::openStash();}
        break;
    default:break;
    }
}

bool TopBar::ReleaseNoticeSwipe() {
    if(homeNoticeSwipe.drag){
        const auto& swipe=homeNoticeSwipe;
        const float velocity=GetTickCount64()-swipe.last>100?0:swipe.velocity;
        const bool remove=notice_card::SwipeCommits(swipe.offset,velocity,swipe.width);
        homeNoticePressed.clear();referenceDownId=0;
        SettleHomeNotice(remove);
        if(GetCapture()==glance->Handle())ReleaseCapture();
        return true;
    }
    return false;
}

std::optional<bool> TopBar::BeginHomeInput(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    if(message==Radios::kRadioMessage){if(HomeInMotion())DrawReferenceHome();return true;}
    if(message==WM_TIMER&&wParam==referencePlayer.Timer()){if(referencePlayer.Tick(glance->Handle(),referenceHome.goal>0,media))DrawReferenceHome();return true;}
    if (message == WM_TIMER && wParam == kHomeLoading) {
        if (referenceHome.goal <= 0 || homeDetailFade > 0 || !IsWindowVisible(glance->Handle())) {
            frame_timer::Stop(glance->Handle(), kHomeLoading);
        } else if (!referenceHome.moving && !homeStack.Moving() && otb_display_on()) {
            DrawReferenceHome();
        }
        return true;
    }
    if(message==WM_TIMER && wParam==kHomeLeave){
        POINT at{};GetCursorPos(&at);
        const bool down=(GetAsyncKeyState(VK_LBUTTON)&0x8000) || (GetAsyncKeyState(VK_RBUTTON)&0x8000);
        const bool escape=(GetAsyncKeyState(VK_ESCAPE)&0x8000)!=0;
        if(!escape)referenceIgnoreEscape=false;
        DismissReferenceHome(escape&&!referenceIgnoreEscape,down&&!referencePressed,at);
        referencePressed=down;
        return true;
    }
    if(!HomeInMotion())return false;
    if(homeDetailFade>0 && message>=WM_MOUSEFIRST && message<=WM_MOUSELAST)return true;
    if(message==WM_LBUTTONUP && referenceHome.moving && referenceHome.goal==0){
        const RECT tap=CompanionSlotBounds();
        POINT p{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};ClientToScreen(glance->Handle(),&p);
        if(PtInRect(&tap,p))ShowReferenceHome(true);
        return true; // No old button can fire while its card retracts.
    }
    return std::nullopt;
}

void TopBar::PressHomeSlider(auto& layout, const float& x, auto& hit, auto& liveLevel) {
    using companion_home::Id;
    if (hit==Id::Level && !companionOutput.empty()) referenceVolumePreview=layout.LevelAt(x);
    if (hit==Id::Brightness && referenceBrightness>=0) referenceBrightnessPreview=layout.LevelAt(x,Id::Brightness);
    if(referenceVolumePreview>=0)liveLevel(Id::Level,referenceVolumePreview,true);
    if(referenceBrightnessPreview>=0)liveLevel(Id::Brightness,referenceBrightnessPreview,true);
    if (referenceVolumePreview>=0 || referenceBrightnessPreview>=0) DrawReferenceHome();
}

void TopBar::BeginNoticeSwipe(const float& x, const float& y, const float& mx, const float& my, auto& hit,
    auto& noticeSpot) {
    using companion_home::Id;
    if(noticeSpot&&noticeSpot->targets){
        auto& swipe=homeNoticeSwipe;
        swipe.targets=*noticeSpot->targets;
        swipe.width=noticeSpot->box.right-noticeSpot->box.left;
        swipe.x=x;swipe.y=y;swipe.last=GetTickCount64();
    }
    SetCapture(glance->Handle());
    if(hit==Id::Seek)referencePlayer.Down(mx,my,media);
    DrawReferenceHome();
}

void TopBar::ApplyLiveLevel(auto& commitVolume, auto& id, int& level, bool& force, const ULONGLONG& now) {
    using companion_home::Id;
    if(!force && now-homeLevelTick<45)return;
    homeLevelTick=now;
    if(referenceHome.goal<=0)return;
    if(id==Id::Level)commitVolume(level);
    else if(homeBrightness && referenceBrightness>=0 && !probe){homeBrightness->Set(level);referenceBrightness=level;}
}

std::optional<bool> TopBar::HandleHomePointer(UINT& message, WPARAM& wParam, LRESULT& result, auto& layout, const float& x,
    const float& y, const float& mx, auto& hit, auto& liveLevel) {
    switch(message) {
    case WM_MOUSEACTIVATE:result=MA_NOACTIVATE;return true;
    case WM_MOUSEWHEEL:
        if(!referenceHome.moving&&referenceOverflow>0){referenceScroll=std::clamp(referenceScroll-GET_WHEEL_DELTA_WPARAM(wParam)*.42f,0.f,referenceOverflow);DrawReferenceHome();}return true;
    case WM_MOUSEMOVE:
        if(!homeNoticeSwipe.targets.empty()&&!homeNoticeSwipe.settle){
            if (UpdateNoticeSwipe(x, y)) return true;
        }
        if(referencePlayer.Seeking()){referencePlayer.Move(mx);DrawReferenceHome();return true;}
        if(!referenceHome.moving && referenceVolumePreview<0 && referenceBrightnessPreview<0 && referenceHoveredId!=int(hit)){
            referenceHoveredId=int(hit);
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,glance->Handle(),0};TrackMouseEvent(&track);
            DrawReferenceHome(); // Repaint on crossing a hit region, not on every mouse move.
        }
        if (GetCapture()==glance->Handle()) {
            CommitHomeVolume(layout, x, liveLevel);
        }
        return true;
    case WM_CAPTURECHANGED:
        if(homeNoticeSwipe.drag)SettleHomeNotice(false);
        else if(!homeNoticeSwipe.settle)ResetHomeNoticeSwipe();
        referencePlayer.CancelSeek();
        homeNoticePressed.clear();
        if(referenceVolumePreview>=0||referenceBrightnessPreview>=0||referenceDownId){
            referenceDownId=0;referenceVolumePreview=referenceBrightnessPreview=-1;DrawReferenceHome();
        }
        return true;
    case WM_MOUSELEAVE:
        if(referenceHoveredId){referenceHoveredId=0;DrawReferenceHome();}
        return true;
    }
    return std::nullopt;
}

bool TopBar::ReleaseHomePress(auto& layout, auto& x, auto& mx, auto& hit, auto& liveKey, auto& liveAction,
    auto& noticeAction, auto& commitVolume) {
    if (ReleaseNoticeSwipe()) return true;
    if(!homeNoticeSwipe.settle)ResetHomeNoticeSwipe();
    if(referencePlayer.Seeking()){referencePlayer.Up(mx,probe?nullptr:session.get());referenceDownId=0;if(GetCapture()==glance->Handle())ReleaseCapture();DrawReferenceHome();return true;}
    const int down=referenceDownId;
    const auto pressedLive=std::exchange(homeActivityPressed,std::wstring{});
    const auto pressedAction=std::exchange(homeActionPressed,0);
    const auto noticePressed=std::exchange(homeNoticePressed,std::wstring{});
    if (CompleteHomeSlider(layout, x, hit, commitVolume, down)) return true;
    InvokeHomeAction(layout, x, hit, liveKey, liveAction, noticeAction, commitVolume, pressedLive, pressedAction, noticePressed);
    return true;
}

bool TopBar::PressHomeControl(auto& layout, auto& x, auto& y, auto& mx, auto& my, auto& hit, auto& noticeSpot,
    auto& liveKey, auto& liveAction, auto& noticeAction, auto& liveLevel) {
    using companion_home::Id;
    if(hit==Id::NoticeCard&&homeNoticeSwipe.settle)return true;
    if(!referenceHome.moving && referenceHome.goal>0 && hit!=Id::None){
        referenceDownId=int(hit);referenceHoveredId=int(hit);
        homeNoticePressed=noticeAction;homeActivityPressed=liveKey;homeActionPressed=liveAction;
        BeginNoticeSwipe(x, y, mx, my, hit, noticeSpot);
    }
    if (!referenceHome.moving && referenceHome.goal>0) {
        PressHomeSlider(layout, x, hit, liveLevel);
    }
    return true;
}

void TopBar::ResolveHomeHit(auto& x, auto& y, auto& hit, auto& liveKey, auto& liveAction, auto& noticeAction,
    auto& noticeSpot) {
    using companion_home::Id;
    for(auto it=referenceMediaSpots.rbegin();it!=referenceMediaSpots.rend();++it)
        if(companion_home::Inside(it->second,x,y)){hit=Id(it->first);break;}
    if(hit==Id::None)for(const auto& spot:homeActivitySpots){
        if(companion_home::Inside(spot.box,x,y)){hit=Id::ActivityAction;liveKey=spot.key;liveAction=spot.code;break;}
    }
    if(hit==Id::None&&companion_home::Inside(homeNoticeClear,x,y)){hit=Id::NoticeCard;noticeAction=L"#clear";}
    if(hit==Id::None)for(const auto& spot:homeNoticeSpots) {
        if(companion_home::Inside(spot.box,x,y)){hit=Id::NoticeCard;noticeAction=spot.action;noticeSpot=&spot;break;}
    }
}

bool TopBar::ReferenceHomeMessage(UINT m,WPARAM w,LPARAM l,LRESULT& r) {
    using companion_home::Id;
    if (auto outcome = BeginHomeInput(m, w, l)) return *outcome;
    const companion_home::Layout layout(referenceLimit,referenceHasMedia,referenceStash!=0,-1,referenceBrightness>=0,homeNoticeSpace.value,homeStack.Space());
    const float scale=glance->Scale(),x=GET_X_LPARAM(l)/scale-14,y=GET_Y_LPARAM(l)/scale+referenceScroll;
    const float mx=(x-referencePlayerLeft)/referencePlayerScale,my=(y-referencePlayerTop)/referencePlayerScale;
    auto hit=layout.Hit(x,y);
    std::wstring liveKey;int liveAction=0;
    std::wstring noticeAction;
    const HomeNoticeSpot* noticeSpot=nullptr;
    ResolveHomeHit(x, y, hit, liveKey, liveAction, noticeAction, noticeSpot);
    const auto commitVolume=[&](int level){
        if(!audio || companionOutput.empty() || probe) return;
        audio->SetVolume(level);
        if(level>0 && muted)audio->SetMuted(false);
        audio->Read(volume,muted);
    };
    auto liveLevel=[&](Id id,int level,bool force){
        const auto now=GetTickCount64();
        return ApplyLiveLevel(commitVolume, id, level, force, now);
    };
    if (auto handled = HandleHomePointer(m, w, r, layout, x, y, mx, hit, liveLevel)) return *handled;
    switch(m) {
    case WM_KEYDOWN:if(w==VK_ESCAPE&&!referenceIgnoreEscape){ShowReferenceHome(false);return true;}return false;
    case WM_RBUTTONUP:ShowReferenceHome(referenceHome.goal==0);return true;
    case WM_LBUTTONDOWN:
        return PressHomeControl(layout, x, y, mx, my, hit, noticeSpot, liveKey, liveAction, noticeAction, liveLevel);
    case WM_LBUTTONUP:{
        return ReleaseHomePress(layout, x, mx, hit, liveKey, liveAction, noticeAction, commitVolume);
    }
    default:return false;
    }
}} // namespace otb