#include "dock/TopBar.h"
#include "gfx/Colours.h"
#include "dock/CompanionAppearance.h"
#include "gfx/FrameClock.h"
#include "ui/ArtworkPalette.h"
#include "ui/CompactActivityFace.h"
#include "ui/PillLook.h"
#include <cmath>
#include <windowsx.h>

namespace otb {
const companion::Row* TopBar::FindSource(const std::wstring& key)const{
    auto it=std::find_if(glanceRows.begin(),glanceRows.end(),[&](const auto& row){return row.key==key;});
    return it==glanceRows.end()?nullptr:&*it;
}
void TopBar::ArrangeSources(){
    companion::SourceOrder::Keys keys;
    for(const auto& row:glanceRows)if(row.key!=L"@day")keys.push_back(row.key);
    auto identity=media.playing&&media.active?L"playing:"+media.appId+L"\x1f"+media.title+L"\x1f"+media.artist:std::wstring{};
    sourceOrder.Observe(keys,identity);
    if(sourcePressWindow&&!FindSource(sourcePressKey))CancelSourceDrag();
    const auto next=sourceOrder.shown.empty()?std::wstring(L"@day"):sourceOrder.shown.front();
    if(glanceKey!=next){glanceKey=next;if(!HomeInMotion())AnimateGlance();}
}
D2D1_COLOR_F TopBar::SourceTint(const companion::Row& row){
    if(row.key==L"@incoming-notice")return inlineTone;
    auto a=D2D1::ColorF(colour::kSourceBlue);
    if(row.key==L"@media"){
        if(media.cover.Get()!=sourceAlbumArt.Get()){
            sourceAlbumArt=media.cover;
            sourceAlbumTone=ArtworkPalette::Read(media.cover.Get()).dominant;
        }
        if(media.cover)a=D2D1::ColorF(sourceAlbumTone.r,sourceAlbumTone.g,sourceAlbumTone.b);
    } else if(row.source>=0&&size_t(row.source)<activities.size()&&activity::Key(activities[row.source])==row.key){
        const auto& item=activities[row.source];
        const auto face=live_view::CompactPalette(item,false,D2D1::ColorF(0));
        a=D2D1::ColorF(face.accent.r,face.accent.g,face.accent.b);
    } else if(row.key==L"power:low")a=D2D1::ColorF(colour::kSourceLow);
    else if(row.key==L"power:saver")a=D2D1::ColorF(colour::kSourceSaver);
    else if(row.key==L"@audio")a=D2D1::ColorF(colour::kSourceAudio);
    // A source-colored matte with a dark floor and bounded luminance, not a translucent gray plate.
    const float l=.2126f*a.r+.7152f*a.g+.0722f*a.b;
    const float factor=std::min(.67f,.34f/std::max(.01f,l));
    return D2D1::ColorF(.043f+a.r*factor,.046f+a.g*factor,.057f+a.b*factor,.98f);
}
void TopBar::SourceBadge(ID2D1DeviceContext* c,const companion::Row& row,float d){
    const auto box=D2D1::RectF(0,0,d,d);
    companion_look::Solid(c,box,d*.5f,SourceTint(row));
    const auto inner=D2D1::RectF(d*.18f,d*.18f,d*.82f,d*.82f);
    if(row.key==L"@media"&&media.cover){
        Com<ID2D1Bitmap> bmp;
        if(SUCCEEDED(c->CreateBitmapFromWicBitmap(media.cover.Get(),nullptr,bmp.Put()))&&bmp){draw::Cover(c,bmp.Get(),inner,(inner.right-inner.left)*.5f);return;}
    }
    if(row.source>=0&&size_t(row.source)<activities.size()&&activity::Key(activities[row.source])==row.key){
        const auto& item=activities[row.source];
        if(item.kind!=activity::Kind::LoginCode){
            if(item.kind==activity::Kind::Timer||item.kind==activity::Kind::Stopwatch)live_view::ClockIcon(c,item,inner);
            else live_view::Icon(c,item,inner);
            return;
        }
    }
    glyphs::Draw(c,row.glyph.c_str(),D2D1::ColorF(colour::kWhite),{d*.5f,d*.5f},d*.52f);
}
void TopBar::ExpandForSatellites(RECT& center)const{
    // Departed apps no longer take input; their reserved room retracts over the same
    // timeline as the surviving media, rather than jerking both outside wings inward.
    if(compactSpace.count.Moving()&&compactSpace.count.to<compactSpace.count.from){
        center.left-=LONG(std::lround(compactSpace.Reach(true)*glance->Scale()));
        center.right+=LONG(std::lround(compactSpace.Reach(false)*glance->Scale()));
    }
    for(const auto& s:satellites)if(s.face&&s.face->Visible()&&!IsRectEmpty(&s.rect))UnionRect(&center,&center,&s.rect);
}
void TopBar::HideSatellites(){
    FrameClock::Instance().Stop(&compactSpace);
    compactSpace={};lastReserveLeft=lastReserveRight=0;
    CancelSourceDrag();
    for(auto& s:satellites){
        FrameClock::Instance().Stop(&s);
        if(s.face&&s.face->Visible())s.face->Hide();
        s.key.clear();s.paintToken.clear();s.rect={};
    }
}
void TopBar::PlaceSatellite(const size_t& index, auto& sat, auto& row, const bool& fresh, const bool& redrawDpi) {
    const auto tint=SourceTint(*row);
    const auto token=row->key+L":"+std::to_wstring(RGB(int(tint.r*255),int(tint.g*255),int(tint.b*255)))+
        (row->key==L"@media"?std::to_wstring(reinterpret_cast<uintptr_t>(media.cover.Get())):L"")+
        (sourceDropKey==row->key?L"+":L"");
    if(fresh||sat.paintToken!=token||redrawDpi){
        sat.paintToken=token;
        sat.face->Draw([&](ID2D1DeviceContext* c){
            SourceBadge(c,*row,32);
            if(sourceDropKey==row->key)companion_look::Solid(c,{0,0,32,32},16,D2D1::ColorF(colour::kWhite,.24f));
        });
    }
    if(!sat.face->Visible())sat.face->Show();
    if(fresh){
        FrameClock::Instance().Stop(&sat);
        if(style::Animations()){
            sat.arrive.value=.68f;sat.arrive.Start(1,.22,.90);
            sat.face->SetContentMotion(.7f,.7f,.5f,.5f,0);
            FrameClock::Instance().Run(&sat,[this,index](double dt){
                auto& s=satellites[index];if(!s.face||!s.face->Visible())return false;
                s.arrive.Step(companion_motion::UpperDelta(dt, style::Pace()));
                s.face->SetContentMotion(std::min(1.f,s.arrive.value),s.arrive.value,.5f,.5f,0);
                return s.arrive.Moving();
            });
        }else sat.face->SetContentMotion(1,1,.5f,.5f,0);
    }
}

void TopBar::CreateSatelliteFace(const size_t& index, auto& sat) {
    sat.face=std::make_unique<Surface>(L"One TaskBar activity satellite",false);
    sat.face->SetSmoothViewport(true);
    sat.face->OnMessage([this,index](UINT m,WPARAM,LPARAM l,LRESULT& r){
        auto& s=satellites[index];
        if(m==WM_MOUSEACTIVATE){r=MA_NOACTIVATE;return true;}
        if(m==WM_RBUTTONUP){ShowReferenceHome(true);return true;}
        return SourcePointer(s.face->Handle(),s.key,m,l,r,false);
    });
}

void TopBar::PaintSatellite(const HMONITOR& display, const float& scale, const LONG& side, auto& sat,
    const LONG& visibleSide, const RECT& target) {
    sat.face->UseMonitorDpi(display);
    sat.face->Place(target.left,target.top,side,side);
    // Keep the texture 32 DIP and animate the true round paint/input footprint,
    // not just opacity on a full-sized invisible mouse target.
    float d=visibleSide/scale;
    sat.face->ElasticPose(0,0,d,d,32,32,16);
}

bool TopBar::MoveSatellite(bool& changed, MONITORINFO& mi, const HMONITOR& display, const float& scale,
    const LONG& side, const LONG& gap) {
    const LONG half=LONG(std::ceil(referenceChipWidth*scale*.5f));
    const RECT detail=FixedObstacle();
    for(size_t i=0;i<satellites.size();++i){
        auto& sat=satellites[i];
        const bool leftWing=(i%2)==0;
        const float reveal=compactSpace.Cover(unsigned(i));
        const LONG visibleSide=std::max(1L,LONG(std::lround(side*reveal)));
        const LONG offset=LONG(std::lround(gap*reveal))+LONG(i/2)*(side+gap);
        const LONG left=leftWing?referenceCenter-half-offset-visibleSide:referenceCenter+half+offset;
        const LONG y=referenceY+LONG(std::lround((34*scale-visibleSide)*.5f));
        const RECT target{left,y,left+visibleSide,y+visibleSide};
        const auto wing=leftWing?referenceLeftBase:referenceRightBase;
        const LONG reserved=(wing.right-wing.left)+LONG(std::ceil(16*scale));
        RECT overlap{};
        const bool room=leftWing?target.left>=mi.rcMonitor.left+reserved:target.right<=mi.rcMonitor.right-reserved;
        const auto* row=(reveal>.008f&&i+1<sourceOrder.shown.size()&&room&&!IntersectRect(&overlap,&target,&externalFootprint)&&
            !IntersectRect(&overlap,&target,&studioFootprints[0])&&!IntersectRect(&overlap,&target,&studioFootprints[1])&&!IntersectRect(&overlap,&target,&detail))?FindSource(sourceOrder.shown[i+1]):nullptr;
        if(!row){
            changed|=!IsRectEmpty(&sat.rect);
            if(sat.face&&sat.face->Visible())sat.face->Hide();
            FrameClock::Instance().Stop(&sat);sat.key.clear();sat.rect={};sat.paintToken.clear();continue;
        }
        if(!sat.face){
            CreateSatelliteFace(i, sat);
        }
        const bool fresh=sat.key!=row->key||!sat.face->Visible();
        const bool moved=!EqualRect(&sat.rect,&target);
        changed|=moved||fresh;
        const bool redrawDpi=sat.face->PixelWidth()!=side;
        sat.key=row->key;sat.rect=target;
        if(moved||fresh){
            PaintSatellite(display, scale, side, sat, visibleSide, target);
        }
        PlaceSatellite(i, sat, row, fresh, redrawDpi);
    }
    return changed;
}

bool TopBar::LayoutSatellites(){
    bool changed=false;
    if(concealed||!style::companionBar||HomeInMotion()||homeDetailOwnsSource||!IsRectEmpty(&homeDetailFootprint)){HideSatellites();return true;}
    MONITORINFO mi{sizeof(mi)};
    const auto display=MonitorFromWindow(glance->Handle(),MONITOR_DEFAULTTONEAREST);
    if(!GetMonitorInfoW(display,&mi)){HideSatellites();return true;}
    const float scale=glance->Scale();
    const LONG side=std::max(1L,LONG(std::lround(32*scale)));
    const LONG gap=std::max(1L,LONG(std::lround(6*scale)));
    return MoveSatellite(changed, mi, display, scale, side, gap);
}
}
