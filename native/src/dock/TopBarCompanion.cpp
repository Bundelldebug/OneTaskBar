#include "ui/CompactActivityFace.h"
#include "gfx/Colours.h"
#include "ui/PillLook.h"
#include "ui/NowPlayingFace.h"
#include "ui/ArtworkPalette.h"
#include "dock/TopBar.h"
#include "shell/Icons.h"
#include "system/Brightness.h"
#include "dock/CompanionAppearance.h"
#include "dock/MediaDrop.h"
#include "dock/LiveActivityDrop.h"
#include "gfx/FrameClock.h"
#include "ui/CompanionFeed.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include <windowsx.h>
#include <algorithm>

namespace otb {
namespace {
constexpr UINT_PTR kBridge=82;
constexpr int kMediaChip = 2, kActivityBase = 1000;
std::wstring Pretty(std::wstring path) {
    const auto cut = path.find_last_of(L"\\/");
    if(cut!=std::wstring::npos) path.erase(0,cut+1);
    if(path.size()>4 && _wcsicmp(path.c_str()+path.size()-4,L".exe")==0) path.resize(path.size()-4);
    if(!_wcsicmp(path.c_str(),L"explorer")) return loc::T(L"파일 탐색기");
    return path;
}
}
std::wstring TopBar::ForegroundName() {
    DWORD pid=0; GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if(!pid || pid==GetCurrentProcessId()) return foregroundName.empty()?loc::T(L"바탕화면"):foregroundName;
    if(pid==foregroundPid) return foregroundName;
    foregroundPid=pid;
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    wchar_t path[1024]{}; DWORD size=1024;
    foregroundName=p && QueryFullProcessImageNameW(p,0,path,&size)?Pretty(std::wstring(path,size)):loc::T(L"앱");
    if(p) CloseHandle(p);
    return foregroundName;
}
bool TopBar::CompanionWidgetLane(RECT& lane) const {
    if(!style::companionBar || concealed || !glance || !right || !IsWindowVisible(right->Handle()))return false;
    lane=referenceWidgetLane;
    return lane.right-lane.left>=MulDiv(40,GetDpiForWindow(right->Handle()),96);
}
RECT TopBar::CompanionControlBounds(bool notifications) const {
    if(style::companionBar&&companionDockControl&&!concealed)return companionDockControl(notifications);
    return {};
}
RECT TopBar::CompanionButtonBounds(int id) const {
    if(!style::companionBar || concealed || !referenceShowQuick || !right || companionControlsClipped) return {};
    if(pressedFixedId==id)return pressedFixedBounds;
    if(fixedSourceSuppressed){
        const int order[]={5,7,kCompanionClipboard};
        for(size_t i=0;i<3;i++)if(order[i]==id&&fixedWings[i]){RECT r{};if(fixedWings[i]->VisibleFootprint(r))return r;}
        for(auto& item:fixedFaces)if(item.second.id==id)return item.second.source;
        return {};
    }
    RECT visible{};
    if(!right->VisibleFootprint(visible) || IsRectEmpty(&visible) || parts.empty()) return {};
    const float design=parts.back().left+parts.back().width;
    if(design<=0) return {};
    const int wanted=id;
    const auto edge=[&](float dip){return visible.left+LONG(std::lround((visible.right-visible.left)*dip/design));};
    for(const auto& p:parts) if(p.id==wanted) return {edge(p.left),visible.top,edge(p.left+p.width),visible.bottom};
    return {};
}

RECT TopBar::CompanionSlotBounds() const {
    RECT rect{};
    if(!style::companionBar || concealed || !glance || !glance->Visible())return rect;
    if(!HomeInMotion() && glance->VisibleFootprint(rect))return rect;
    const float scale=glance->Scale();
    const int half=int(std::lround((referenceChipWidth>0?referenceChipWidth:referenceCompact)*scale/2));
    return RECT{referenceCenter-half,referenceY,referenceCenter+half,referenceY+int(std::lround(34*scale))};
}

void TopBar::LayoutGlance(const RECT& monitor) {
    if(!glance) return;
    if(!style::companionBar || concealed){HideSatellites();KillTimer(glance->Handle(),kGlanceRest);KillTimer(glance->Handle(),kBridge);if(glance->Visible() || HomeInMotion())ResetReferenceInteraction();if(glance->Visible())glance->Hide();return;}
    if(homeDetailOwnsSource && !HomeInMotion()){HideSatellites();if(glance->Visible())glance->Hide();return;}
    glanceRows=probe?companion::Rows(activities,nullptr):companion::Current(activities);
    if(media.active)glanceRows.insert(glanceRows.begin(),{L"@media",media.title.empty()?loc::T(L"미디어"):media.title,media.artist,"play",
       media.duration>0?std::clamp(media.Current()/media.duration,0.,1.):-1.});
    if(glanceRows.empty())glanceRows.push_back({L"@day",date,clock,"calendar"});
    ArrangeSources();
    SyncHomeStack(referenceHome.goal>0 && style::Animations());
    (void)monitor;
    if(HomeInMotion()){DrawReferenceHome();return;}
    const int width=int(std::lround((referenceCompact+28)*glance->Scale()));
    const int h=int(std::lround(34*glance->Scale()));
    RECT current{};GetWindowRect(glance->Handle(),&current);
    const RECT slot={referenceCenter-width/2,referenceY,referenceCenter-width/2+width,referenceY+h};
    if(!EqualRect(&slot,&current))glance->Place(slot.left,slot.top,width,h);
    DrawGlance();
    if(!glance->Visible())glance->Show();
}
void TopBar::AdvanceCompactSpace() {
    FrameClock::Instance().Run(&compactSpace,[this](double dt){
        if(concealed||HomeInMotion()||!style::companionBar||!glance->Visible())return false;
        compactSpace.Step(companion_motion::UpperDelta(dt, style::Pace()));
        DrawGlance();
        return compactSpace.Moving();
    });
}

void TopBar::DrawGlanceShape(auto& row, const float& height, const float& mid, const std::wstring& caption, float& width) {
    const D2D1_RECT_F shape{0, 0, width, height};
    dock_look::ConfigureBackdrop(*glance);
    glance->SetGlassShape(shape, mid);
    glance->DrawPlate([&](ID2D1DeviceContext* c) {
        if(row.key==L"@day")material::DockPlate(c,shape,mid);
        else companion_look::Solid(c,shape,mid,SourceTint(row));
    });
    glance->Draw([&](ID2D1DeviceContext* c){
        if (glanceHover) companion_look::Solid(c, {0, 0, width, height}, mid, CompactDockInk(2, .065f));
        PaintGlanceFace(c,row,caption,width,.4f+.6f*glanceAmount,true);
        if(sourceDropKey==row.key)companion_look::Solid(c,shape,mid,D2D1::ColorF(colour::kWhite,.17f));
    });
}

void TopBar::DrawGlance() {
    if(!glance || concealed || !style::companionBar || glanceRows.empty() || HomeInMotion())return;
    const bool incoming=!inlineNotice.live.empty();
    const auto& row=incoming?inlineRow:glanceRows[companion::Find(glanceRows,glanceKey)];
    RECT area{};GetClientRect(glance->Handle(),&area);
    const float slot=area.right/glance->Scale(),h=34,mid=h*.5f;
    const auto caption=GlanceCaption(row);
    const auto token=incoming?row.key+inlineNotice.live.front().appId+L":"+std::to_wstring(inlineNotice.live.front().id):
                     row.key==L"@media"?row.key+row.title:row.key;
    if(token!=glanceWidthToken || !glanceNatural){
        if(!glanceWidthToken.empty() && token!=glanceWidthToken && glanceAmount>=1)AnimateGlance();
        glanceWidthToken=token;
        glanceNatural=incoming?referenceCompact:draw::TextWidth(caption,14.f,DWRITE_FONT_WEIGHT_SEMI_BOLD)+67;
    }
    const auto occupied=std::min<size_t>(4,std::count_if(glanceRows.begin(),glanceRows.end(),[&](const auto& r){return r.key!=glanceKey&&r.key!=L"@day";}));
    const bool player=row.key==L"@media"&&media.active;
    compactSpace.Observe(player,glanceNatural,referenceCompact,int(occupied),style::Animations()&&glance->Visible());
    if(compactSpace.Moving()&&!FrameClock::Instance().Running(&compactSpace)){
        AdvanceCompactSpace();
    }
    const float target=player?compactSpace.width.value:row.key==L"@day"?h:std::clamp(glanceNatural,118.f,referenceCompact);
    float progress=float(SpringPosition(glanceAccent.phase,.67));
    float w=glanceOldWidth>0?glanceOldWidth+(target-glanceOldWidth)*progress:target;
    w=std::max(h,w);
    glanceDrawWidth=w;
    const float drawn=std::clamp(w*glanceAccent.x,h,slot);
    const bool widthChanged=std::lround(referenceChipWidth*glance->Scale())!=std::lround(drawn*glance->Scale());
    referenceChipWidth=drawn;
    glance->ElasticPose((slot-drawn)/2,0,drawn,h,w,h,mid);
    const bool changed=LayoutSatellites();
    const LONG reservedLeft=LONG(std::lround(compactSpace.Reach(true)*glance->Scale()));
    const LONG reservedRight=LONG(std::lround(compactSpace.Reach(false)*glance->Scale()));
    const bool reserveChanged=reservedLeft!=lastReserveLeft||reservedRight!=lastReserveRight;
    lastReserveLeft=reservedLeft;lastReserveRight=reservedRight;
    if(widthChanged||changed||reserveChanged)UpdateCompanionOffsets();
    DrawGlanceShape(row, h, mid, caption, w);
}
std::wstring TopBar::GlanceCaption(const companion::Row& row) const {
    if(row.key==L"@incoming-notice")return row.title;
    std::wstring caption=row.key==L"@day"?loc::Say(L"홈",L"Home",L"ホーム",L"主页"):row.title;
    bool numeric=!row.detail.empty() && row.detail.size()<=14 && row.detail.find_first_of(L"0123456789")!=std::wstring::npos;
    if(numeric && row.key!=L"@day" && row.key!=L"@media")caption=row.detail;
    return caption;
}
void TopBar::DrawSourceMedia(ID2D1DeviceContext*& context, auto& row, const std::wstring& caption, float& width, float& a,
    const float& mid, const float& height, auto& tone, auto& source, auto& face, D2D1_COLOR_F& ink) {
    const bool home=row.key==L"@day";
    const float glyphX=19;
    // One recognizable badge remains at the leading edge of every glance.
    auto badge=source?face.accent:tone(.10f);
    badge.a*=a;
    companion_look::Solid(context,{7,5,31,29},12,badge);
    if(row.key==L"@media" && media.cover){
        if(glanceArtSource.Get()!=media.cover.Get()){glanceArt.Reset();glanceArtSource=media.cover;context->CreateBitmapFromWicBitmap(media.cover.Get(),nullptr,glanceArt.Put());}
        if(glanceArt){
            const bool fade=a<.999f;
            if(fade){auto p=D2D1::LayerParameters1();p.opacity=a;context->PushLayer(p,nullptr);}
            draw::Cover(context,glanceArt.Get(),D2D1::RectF(9,mid-10,29,mid+10),5);
            if(fade)context->PopLayer();
        }
    } else if(source && (activity::Live(source->kind)||source->notice) && source->kind!=activity::Kind::LoginCode) {
        live_view::Icon(context,*source,{9,7,29,27});
    } else {
        const char* glyph=source&&face.copied?"check":row.key==L"@media"?(media.playing?"pause":"play"):home?"home":row.glyph.c_str();
        glyphs::Draw(context,glyph,source?D2D1::ColorF(colour::kWhite,a):tone(.9f*a),{glyphX,mid},home?15.f:15.5f);
    }
    const D2D1_RECT_F title={36,1,(home||glanceRows.size()>1)?width-26:width-10,height-1};
    draw::Label(context,caption,14,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,title,ink,false);
    if(home){
        // Down disclosure, intentionally not a paging chevron.
        D2D1_MATRIX_3X2_F restore{};context->GetTransform(&restore);
        context->SetTransform(D2D1::Matrix3x2F::Rotation(90,{width-14,mid})*restore);
        glyphs::Draw(context,"chevron",tone(.68f*a),{width-14,mid},10);
        context->SetTransform(restore);
    }
    if(row.progress>=0 && row.key!=L"@media"){
        const float edge=28+float(std::clamp(row.progress,0.,1.))*std::max(0.f,width-56);
        companion_look::Solid(context,{28,height-5,width-28,height-3.5f},.75f,tone(.12f*a));
        companion_look::Solid(context,{28,height-5,edge,height-3.5f},.75f,source?face.accent:tone(.7f*a));
    }
}

bool TopBar::DrawGlanceIcon(ID2D1DeviceContext*& context, auto& row, const std::wstring& caption, float& width, float& a,
    const float& mid, const float& height, D2D1_COLOR_F& ink) {
    referenceCompactKeys.clear();
    if(row.key==L"@incoming-notice"){
        if(inlineLogoSource&&!inlineLogo)context->CreateBitmapFromWicBitmap(inlineLogoSource.Get(),nullptr,inlineLogo.Put());
        ID2D1Bitmap* icon=inlineLogo.Get();
        if(!icon&&!inlineNotice.live.empty()){
            const auto& id=inlineNotice.live.front().appId;
            if(!probe&&!id.empty()&&id.size()<=512&&id.find_first_of(L"\\/:")==std::wstring::npos)
                icon=Icons::Get(context,L"shell:AppsFolder\\"+id,32);
        }
        if(icon)draw::Cover(context,icon,{5,3,33,31},9);
        else glyphs::Draw(context,"notification",ink,{19,mid},17);
        if(width<72)return true; // While growing from the artwork-only face, publish the icon first.
        const bool badge=inlineSenderCount>1 && width>152;
        const float end=width-(badge?28.f:9.f);
        const bool two=!row.detail.empty();
        auto sub=ink;sub.a*=.83f;
        draw::VerbatimLabel(context,caption,two?12.f:13.f,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,{39,two?1.f:0.f,end,two?17.f:height},ink);
        if(two)draw::VerbatimLabel(context,row.detail,11.5f,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{39,16,end,33},sub);
        if(badge){
            companion_look::Solid(context,{width-23,8,width-5,26},9,D2D1::ColorF(colour::kWhite,.13f*a));
            draw::VerbatimLabel(context,std::to_wstring(inlineSenderCount),10,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Center,{width-23,8,width-5,26},ink);
        }
        return true;
    }
    if(row.key==L"@day") {
        glyphs::Draw(context,"home",ink,{width*.5f,mid},16.f);
        return true;
    }
    return false;
}

bool TopBar::DrawGlanceCover(ID2D1DeviceContext*& context, float& width, const float& height, const float& mid, D2D1_COLOR_F& ink) {
    if(media.cover.Get()!=glanceArtSource.Get()){
        glanceArt.Reset();glanceArtSource=media.cover;
        if(media.cover)context->CreateBitmapFromWicBitmap(media.cover.Get(),nullptr,glanceArt.Put());
    }
    // Only a visible title and all three drawn controls justify the full treatment.
    // While growing, do not expose transports until their text layout fits again.
    if(compactSpace.artwork || width<compact_media::readable){
        referenceCompactTitle.Rest();
        const D2D1_RECT_F album{(width-height)*.5f+1,1,(width+height)*.5f-1,height-1};
        if(glanceArt)draw::Cover(context,glanceArt.Get(),album,(height-2)*.5f);
        else glyphs::Draw(context,"volume",ink,{width*.5f,mid},16);
        return true;
    }
    return false;
}

void TopBar::PaintGlanceFace(ID2D1DeviceContext* c,const companion::Row& row,const std::wstring& caption,float w,float a,bool dockFace) {
        constexpr float h=34,mid=h/2;
        if(w<1 || a<=0)return;
        const auto tone = [&](float opacity) {
            return dockFace ? CompactDockInk(2, opacity) : companion_look::StripInk(opacity);
        };
        const activity::Item* source=nullptr;
        if(row.source>=0 && size_t(row.source)<activities.size() && activity::Key(activities[row.source])==row.key)
            source=&activities[row.source];
        live_view::CompactFace face{};
        if(source){
            face=live_view::CompactPalette(*source,pill_look::On(),D2D1::ColorF(colour::kBlack,.94f));
            auto bg=SourceTint(row);bg.a*=a;
            companion_look::Solid(c,{0,0,w,h},mid,bg);

            if(face.pill)pill_look::Halo(c,{0,0,w,h},mid,face.accent,(source->running?1.f:.55f)*a);
        }
        if(!source && row.key!=L"@day"){auto bg=SourceTint(row);bg.a*=a;companion_look::Solid(c,{0,0,w,h},mid,bg);}
        auto ink=row.key==L"@day"?tone(1):D2D1::ColorF(colour::kWhite);ink.a*=a;
        if (DrawGlanceIcon(c, row, caption, w, a, mid, h, ink)) return;
        if(row.key==L"@media" && media.active){
            if (DrawGlanceCover(c, w, h, mid, ink)) return;
            const float end=w;
            const float zoom=h/44.f;
            D2D1_MATRIX_3X2_F orig;c->GetTransform(&orig);
            c->SetTransform(D2D1::Matrix3x2F::Scale(zoom,zoom)*orig);
            if(media.cover.Get()!=referenceWaveSource.Get()){
                referenceWaveSource=media.cover;referenceWaveTone=ArtworkPalette::Read(media.cover.Get()).progress;
            }
            Com<ID2D1SolidColorBrush> brushes[3];
            if(media.playing)now_playing::Wave(c,{0,0,end/zoom,44},media.cover?referenceWaveTone:ink,.72f*a,style::Animations()?GetTickCount64()*.001:0.,brushes);
            now_playing::Face(c,{0,0,end/zoom,44},ink,glanceArt.Get(),media,referenceCompactTitle,[&](D2D1_RECT_F area,int key){
                if(key)referenceCompactKeys.emplace_back(key,D2D1::RectF(area.left*zoom,area.top*zoom,area.right*zoom,area.bottom*zoom));
            });
            c->SetTransform(orig);

            return;
        }
        DrawSourceMedia(c, row, caption, w, a, mid, h, tone, source, face, ink);
}
void TopBar::AnimateGlance() {
    glanceOldWidth=glanceDrawWidth;glanceAmount=1;
    const bool animate=style::Animations() && glance->Visible();
    glanceAccent.Kick(animate);if(!animate)return;
    glanceAmount=0;
    FrameClock::Instance().Run(&glanceAmount,[this](double dt){
        if(!glance->Visible())return false;
        bool moving=glanceAccent.Step(companion_motion::UpperDelta(dt, style::Pace()));
        glanceAmount=float(std::clamp((glanceAccent.phase-.13)/.50,0.,1.));
        DrawGlance();return moving;
    });
}
void TopBar::PickGlance(int step) {
    if(glanceRows.size()<2)return;
    glanceReturnAt=0;
    int n=int(sourceOrder.shown.size());if(n<2)return;
    if(sourceOrder.Swap(sourceOrder.shown.front(),sourceOrder.shown[(step%n+n)%n])){ArrangeSources();DrawGlance();}
}
void TopBar::OpenGlance() {
    if(glanceRows.empty())return;
    const auto row=glanceRows[companion::Find(glanceRows,glanceKey)];
    if(row.key==L"@audio"){if(openSound)openSound();}
    else if(row.key==L"@media")Press(kMediaChip);
    else if(row.key==L"@day"){if(openCalendar)openCalendar();}
    else if(row.source>=0)PressActivity(kActivityBase+row.source);
    else shell::Open(L"ms-settings:powersleep");
}
int TopBar::CompactMediaKey(float x,float y)const{
    if(glanceKey!=L"@media"||!media.active||referenceChipWidth<=0||HomeInMotion())return 0;
    RECT host{};GetClientRect(glance->Handle(),&host);
    x=(x-(host.right/glance->Scale()-referenceChipWidth)*.5f)*glanceDrawWidth/referenceChipWidth;
    for(const auto& [id,b]:referenceCompactKeys)if(x>=b.left&&x<b.right&&y>=b.top&&y<b.bottom)return id;
    return 0;
}
bool TopBar::SelectGlanceSource() {
    const auto& row=glanceRows[companion::Find(glanceRows,glanceKey)];
    if(row.key==L"@media" || row.key==L"@day")return true;
    // Never launch apps, copy data, or run a real action on hover.
    if(row.source>=0 && size_t(row.source)<activities.size() &&
       !activity::DirectPress(activities[row.source].kind) && !activities[row.source].notice){
        glanceHoverOpening=true;OpenGlance();glanceHoverOpening=false;glancePreview=CardOpen();glanceAway=0;if(glancePreview)SetTimer(glance->Handle(),kBridge,100,nullptr);
    }
    return false;
}

bool TopBar::TrackHomeSlider(WPARAM& wParam, LRESULT& result) {
    const int value=int(wParam);
    const int next=value>=0 && value<=100 ? value : -1;
    if (referenceBrightness!=next) {
        referenceBrightness=next;
        if (HomeInMotion() && !referenceDownId) DrawReferenceHome();
    }
    result=0;
    return true;
}

bool TopBar::DismissGlancePreview() {
    if(!glancePreview){KillTimer(glance->Handle(),kBridge);return true;}
    if(!CardOpen()){
        // The visual remains interactive for 265 ms while retracting. The panel can reverse
        // itself when the pointer re-enters; continue watching so the next leave still closes it.
        if(glanceAway && GetTickCount64()-glanceAway<740)return true;
        glancePreview=false;KillTimer(glance->Handle(),kBridge);return true;
    }
    return false;
}

std::optional<bool> TopBar::HandleCompanionGlance(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result) {
    if(!style::companionBar || !glance)return false;
    if (!fullscreenInteractive && message == WM_TIMER && (wParam == kGlanceRest || wParam == kBridge || wParam == kCompanionHoverTimer)) {
        KillTimer(glance->Handle(), wParam);
        return true;
    }
    if (message==Brightness::kBrightnessMessage) {
        return TrackHomeSlider(wParam, result);
    }
    if(InlineMessage(message,wParam,lParam,result))return true;
    if(ReferenceHomeMessage(message,wParam,lParam,result))return true;
    if(SourcePointer(glance->Handle(),glanceKey,message,lParam,result,true))return true;
    return std::nullopt;
}

std::optional<bool> TopBar::HandleGlancePointer(UINT& message, WPARAM& wParam, LRESULT& result) {
    switch(message) {
    case WM_MOUSEACTIVATE:result=MA_NOACTIVATE;return true;
    case WM_MOUSEMOVE:if(!glanceHover){ArmCompanionHover(glance->Handle(),-1);glanceHover=true;TRACKMOUSEEVENT e{sizeof(e),TME_LEAVE,glance->Handle(),0};TrackMouseEvent(&e);
        SetTimer(glance->Handle(),kGlanceRest,300,nullptr);DrawGlance();}return true;
    case WM_MOUSELEAVE:CancelCompanionHover(glance->Handle());glanceHover=false;KillTimer(glance->Handle(),kGlanceRest);DrawGlance();return true;
    case WM_TIMER:
        if(wParam==kCompanionHoverTimer)return InvokeCompanionHover(glance->Handle());
        if(wParam==kGlanceRest){
            KillTimer(glance->Handle(),kGlanceRest);
            if(glanceHover && !HoverEnabled(CompanionPanel::Home) && !CardOpen() && !glanceRows.empty()){
                if (SelectGlanceSource()) return true;
            }return true;
        }
        if(wParam==kBridge){
            if (DismissGlancePreview()) return true;
            RECT g{},p{};glance->VisibleFootprint(g);
            HWND panel=drop && drop->Visible()?drop->Handle():activityDrop && activityDrop->Visible()?activityDrop->Handle():nullptr;
            POINT at{};GetCursorPos(&at);
            bool inCard=false;if(panel){
                LauncherPanel* visible=drop&&drop->Visible()?static_cast<LauncherPanel*>(drop.get()):static_cast<LauncherPanel*>(activityDrop.get());
                visible->VisibleFootprint(p);inCard=visible->VisibleAt(at);
            }
            RECT bridge={g.left,std::min(g.bottom,p.top),g.right,std::max(g.bottom,p.top)+1};InflateRect(&bridge,4,3);
            if(panel && (inCard||PtInRect(&bridge,at)||glance->ElasticContains(at)||GetCapture()==panel)){glanceAway=0;return true;}
            auto now=GetTickCount64();if(!glanceAway)glanceAway=now;else if(now-glanceAway>280){
                if(drop&&drop->Visible())drop->CloseHoverPreview();
                if(activityDrop&&activityDrop->Visible())activityDrop->CloseHoverPreview();
                // Keep the bridge alive through the reversible closing frames.
            }return true;
        }return false;
    }
    return std::nullopt;
}

bool TopBar::GlanceMessage(UINT m,WPARAM w,LPARAM l,LRESULT& r) {
    if (auto outcome = HandleCompanionGlance(m, w, l, r)) return *outcome;
    const auto transportAt=[&]{
        // The native surface has already inverse-mapped l to the compact design face.
        const float x=GET_X_LPARAM(l)/glance->Scale(),y=GET_Y_LPARAM(l)/glance->Scale();
        if(glanceKey==L"@media"&&media.active)
            for(const auto& [id,b]:referenceCompactKeys)if(x>=b.left&&x<b.right&&y>=b.top&&y<b.bottom)return id;
        return 0;
    };
    if (auto handled = HandleGlancePointer(m, w, r)) return *handled;
    switch(m) {
    case WM_MOUSEWHEEL:PickGlance(GET_WHEEL_DELTA_WPARAM(w)<0?1:-1);return true;
    case WM_RBUTTONUP: if(glanceKey==L"@media")OpenGlance();else ShowReferenceHome(true);return true;
    case WM_LBUTTONDOWN:
        CancelCompanionHover(glance->Handle());
        compactDownKey=transportAt();
        if(compactDownKey){SetCapture(glance->Handle());return true;}return false;
    case WM_CAPTURECHANGED:compactDownKey=0;return false;
    case WM_LBUTTONUP:
        if(compactDownKey){
            const int down=compactDownKey,up=transportAt();
            compactDownKey=0;if(GetCapture()==glance->Handle())ReleaseCapture();
            if(up==down&&!probe&&session){if(up==1)session->Previous();else if(up==2)session->PlayPause();else session->Next();}
            return true;
        }
        KillTimer(glance->Handle(),kGlanceRest);
        if(glanceKey==L"@day" || glanceKey==L"@media")ShowReferenceHome(true);
        else if(glancePreview && CardOpen()){glancePreview=false;KillTimer(glance->Handle(),kBridge);}
        else OpenGlance();
        return true;
    default:return false;
    }
}
}
