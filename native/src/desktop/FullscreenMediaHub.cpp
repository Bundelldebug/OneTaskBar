#include "desktop/FullscreenMedia.h"
#include "gfx/Surface.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include <algorithm>
namespace otb {
namespace {constexpr int kHubNext=810, kHubRow=820;}
void FullscreenMedia::RefreshHub(){
    hubRefreshed=GetTickCount64();
    const auto previous=hubRows.empty()?std::wstring():hubRows.front().key;
    const auto count = hubRows.size();
    liveItems = activity::List();
    hubRows = companion::Current(liveItems);
    if (!pillKey.empty() && std::none_of(hubRows.begin(), hubRows.end(), [&](const auto& row) { return row.key == pillKey; })) {
        pillKey.clear();
        pillOpen = false;
        pillExpand = 0;
        pillFrom = 0;
    }
    if(hubOffset>=hubRows.size())hubOffset=0;
    if(!hubSelected.empty() && std::none_of(hubRows.begin(),hubRows.end(),[&](const auto& r){return r.key==hubSelected;}))hubSelected.clear();
    if(count!=hubRows.size()||(!hubRows.empty()&&previous!=hubRows.front().key))HubMotion();
}
void FullscreenMedia::HubMotion(){
    if(!surface||!Visible()||!style::Animations())return;
    hubSince=GetTickCount64();SetTimer(surface->Handle(),91,16,nullptr);
}
bool FullscreenMedia::HubPress(int id){
    if(id==kHubNext){if(!hubRows.empty()){hubOffset=(hubOffset+hubPageSize>=hubRows.size())?0:hubOffset+hubPageSize;hubSelected.clear();HubMotion();Paint();}return true;}
    if(id<kHubRow||id>=kHubRow+4)return false;
    const size_t ix=hubOffset+size_t(id-kHubRow);if(ix>=hubRows.size())return true;
    hubSelected=hubSelected==hubRows[ix].key?L"":hubRows[ix].key;HubMotion();Paint();return true;
}
void FullscreenMedia::DrawHubTile(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, bool& side, float& a, float& t,
    auto& brush, auto& ink, auto& label, const float& avail, const size_t& n) {
    if(!hubSelected.empty()){
        const auto it=std::find_if(hubRows.begin(),hubRows.end(),[&](const auto& r){return r.key==hubSelected;});
        if(it!=hubRows.end() && size_t(it-hubRows.begin())>=hubOffset && size_t(it-hubRows.begin())<hubOffset+n){
            const auto& selected=*it;
            const auto tile=D2D1::RectF(box.left+12,box.top+32,box.right-12,box.bottom-10);
            brush(tile,13,ink(.12f));
            const float left=tile.left+11;
            label(selected.title,side?17:12,DWRITE_FONT_WEIGHT_SEMI_BOLD,D2D1::RectF(left,tile.top+1,tile.right-32,tile.top+(side?40:22)),ink(.98f));
            glyphs::Draw(context,"back",ink(.85f),D2D1::Point2F(tile.right-15,tile.top+14),12);
            const float y=tile.top+(side?41:20);
            draw::Label(context,selected.detail,side?15:11,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,
                D2D1::RectF(left,y,tile.right-8,side?tile.bottom-20:tile.bottom),ink(.85f),side);
            if(side&&selected.progress>=0){
                const auto track=D2D1::RectF(left,tile.bottom-16,tile.right-12,tile.bottom-12);
                brush(track,2,ink(.21f));brush(D2D1::RectF(track.left,track.top,track.left+float(std::clamp(selected.progress,0.,1.))*(track.right-track.left),track.bottom),2,ink(.88f));
            }
            if(a>.9f)spots.push_back({tile,kHubRow+int(it-hubRows.begin()-hubOffset)});
            return;
        }
    }
    for(size_t i=0;i<n;++i){
        const auto& row=hubRows[hubOffset+i];const float shift=(1-t)*3.f;
        const float cw=side?avail:(avail-float(hubPageSize-1)*6)/hubPageSize;
        const float x=box.left+12+(side?0:i*(cw+6)) , y=box.top+34+(side?i*66:0)+shift;
        auto r=D2D1::RectF(x,y,x+cw,y+(side?59:43));
        bool chosen=hubSelected==row.key;
        brush(r,12,ink(chosen?.19f:.075f));const float icon=side?14:12;
        glyphs::Draw(context,row.glyph.empty()?"notification":row.glyph.c_str(),ink(.91f),D2D1::Point2F(x+16,(r.top+r.bottom)/2),icon);
        label(chosen?row.detail:row.title,side?14:12,DWRITE_FONT_WEIGHT_SEMI_BOLD,D2D1::RectF(x+30,y+2,r.right-6,y+(side?30:23)),ink(.98f));
        label(chosen?row.title:row.detail,side?12:10,DWRITE_FONT_WEIGHT_NORMAL,D2D1::RectF(x+30,y+(side?26:21),r.right-5,r.bottom-3),ink(.69f));
        if(row.progress>=0)brush(D2D1::RectF(x+30,r.bottom-4,x+30+float(std::clamp(row.progress,0.,1.))*std::max(1.f,cw-40),r.bottom-2),1,D2D1::ColorF(.63f,.78f,1.f,.88f*a));
        if(a>.9f)spots.push_back({r,kHubRow+int(i)});
    }
}

void FullscreenMedia::DrawHub(ID2D1DeviceContext* c,const D2D1_RECT_F& box,bool side,float a) {
    float t=hubSince&&style::Animations()?std::min(1.f,float(GetTickCount64()-hubSince)/180.f):1;
    auto brush=[&](D2D1_RECT_F b,float r,D2D1_COLOR_F color){Com<ID2D1SolidColorBrush> p;c->CreateSolidColorBrush(color,p.Put());
        if(p)c->FillRoundedRectangle(D2D1::RoundedRect(b,r,r),p.Get());};
    auto ink=[&](float v){return D2D1::ColorF(1,1,1,v*a);};
    const auto label=[&](const std::wstring& s,float sz,DWRITE_FONT_WEIGHT wt,D2D1_RECT_F r,D2D1_COLOR_F co){draw::Label(c,s,sz,wt,Align::Leading,r,co,false);};
    brush(box,20,D2D1::ColorF(.07f,.085f,.11f,.88f*a));
    label(loc::T(L"라이브 액티비티"),13,DWRITE_FONT_WEIGHT_SEMI_BOLD,D2D1::RectF(box.left+15,box.top+7,box.right-74,box.top+31),ink(.90f));
    if(hubRows.empty()){
        label(loc::T(L"진행 중인 활동이 없습니다"),14,DWRITE_FONT_WEIGHT_NORMAL,D2D1::RectF(box.left+15,box.top+34,box.right-12,box.top+65),ink(.68f));return;
    }
    const float avail=box.right-box.left-24;
    hubPageSize=side?std::clamp<size_t>(size_t(std::max(1.f,(box.bottom-box.top-42)/66.f)),1,4):avail>=540?3:avail>=334?2:1;
    const size_t n=std::min(hubPageSize,hubRows.size()-std::min(hubRows.size(),hubOffset));
    if(hubRows.size()>hubPageSize){
        const size_t pages=(hubRows.size()+hubPageSize-1)/hubPageSize,page=hubOffset/hubPageSize+1;
        const auto more=D2D1::RectF(box.right-76,box.top+4,box.right-5,box.top+32);
        label(std::to_wstring(page)+L"/"+std::to_wstring(pages)+L"  ›",12,DWRITE_FONT_WEIGHT_SEMI_BOLD,more,ink(.9f));
        if(a>.9f)spots.push_back({more,kHubNext});
    }
    return DrawHubTile(c, box, side, a, t, brush, ink, label, avail, n);
}
}
