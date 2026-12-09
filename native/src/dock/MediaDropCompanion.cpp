#include "dock/MediaDrop.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include <algorithm>
#include <cmath>
namespace otb {
bool MediaDrop::TunedPlate(ID2D1DeviceContext* dc,const D2D1_RECT_F& box,float)const {
    if(!companion)return false;
    Com<ID2D1SolidColorBrush> b;
    dc->CreateSolidColorBrush(D2D1::ColorF(0x191B20),b.Put());
    if(b)dc->FillRoundedRectangle(D2D1::RoundedRect(box,16,16),b.Get());
    return bool(b);
}
void MediaDrop::PaceCompanion() {
    if(Visible() && state.playing && state.duration>0)SetTimer(Handle(),83,500,nullptr);else KillTimer(Handle(),83);
}
void MediaDrop::CompanionContent(ID2D1DeviceContext* c) {
    auto color=D2D1::ColorF(0xF5F5F7),soft=D2D1::ColorF(0xADB0B8);
    auto pill=[&](D2D1_RECT_F b,float r,D2D1_COLOR_F col){Com<ID2D1SolidColorBrush> p;c->CreateSolidColorBrush(col,p.Put());if(p)c->FillRoundedRectangle(D2D1::RoundedRect(b,r,r),p.Get());};
    if(companionArtSource.Get()!=state.cover.Get()) {
        companionArt.Reset();companionArtSource=state.cover;
        if(companionArtSource)c->CreateBitmapFromWicBitmap(companionArtSource.Get(),nullptr,companionArt.Put());
    }
    const auto art=D2D1::RectF(18,18,82,82);
    if(companionArt)draw::Cover(c,companionArt.Get(),art,15);
    else {pill(art,15,D2D1::ColorF(0xBDC2CC,.16f));glyphs::Draw(c,"play",color,D2D1::Point2F(50,50),22);}
    draw::Label(c,loc::T(state.playing?L"지금 재생 중":L"일시정지"),11,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,D2D1::RectF(94,16,width-16,32),soft,false);
    draw::Label(c,state.title.empty()?loc::T(L"미디어"):state.title,20,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,D2D1::RectF(94,30,width-16,60),color,false);
    draw::Label(c,state.artist,13,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,D2D1::RectF(94,59,width-16,82),soft,false);
    const auto f=companionSeeking?companionSeek:state.duration>0?std::clamp(state.Current()/state.duration,0.,1.):0.;
    pill(D2D1::RectF(20,101,width-20,105),2,D2D1::ColorF(0xBDC2CC,.20f));
    if(f>0)pill(D2D1::RectF(20,101,20+float(f)*(width-40),105),2,color);
    auto stamp=[](double sec){int v=int(std::max(0.,sec));wchar_t t[32];swprintf(t,32,L"%d:%02d",v/60,v%60);return std::wstring(t);};
    draw::Label(c,state.duration>0?stamp(f*state.duration):L"—",10,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,D2D1::RectF(20,106,80,124),soft,false);
    draw::Label(c,state.duration>0?stamp(state.duration):L"—",10,DWRITE_FONT_WEIGHT_NORMAL,Align::Trailing,D2D1::RectF(width-83,106,width-20,124),soft,false);
    auto key=[&](int id,float x,const char* icon,float rad,bool primary=false){auto box=D2D1::RectF(x-rad,149-rad,x+rad,149+rad);
        LauncherPanel::Press(c,id,box,[&]{if(primary)pill(box,rad,D2D1::ColorF(0xBDC2CC,.15f));glyphs::Draw(c,icon,D2D1::ColorF(0xF5F5F7,Enabled(id)?1.f:.32f),D2D1::Point2F(x,149),primary?20:15);});};
    key(kOutput,34,"volume",16);key(kPrevious,width/2-48,"previous",16);key(kPlay,width/2,state.playing?"pause":"play",22,true);
    key(kNext,width/2+48,"next",16);key(kTheater,width-34,"second-screen",16);
}
}
