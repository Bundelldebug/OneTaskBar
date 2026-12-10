#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace otb::dex {
// DIPs. Use one layout for painting, input, overflow, reorder and both lower-bar modes.
constexpr float Bar=42,Band=36,PillWidth=120,PillHeight=28,ReferenceBand=26;
// Midpoint between the old 38 and 48 DIP pitches: 28 DIP icon plus 15 DIP clearance.
constexpr float Pitch=43,GroupGap=20,TrailingPad=4,NavKey=38,NavEnd=12;
struct Row {
    float left=0,pill=PillWidth,start=130,grid=166,first=206,key=NavKey,end=NavEnd,gap=0,navLeft=0,right=0;
    size_t visible=0;
    bool more=false;
};
inline Row Resolve(float screen,size_t count,size_t pins,float widgets,bool leftAlign,size_t forced=0,bool finderAtTop=false){
    Row r;screen=std::max(1.f,screen);
    // At high DPI or on narrower panels, keep Finder as an icon, the two launcher actions,
    // and three separate navigation keys rather than letting apps hide the last controls.
    if(screen < 470){r.pill=34;r.start=40;r.grid=76;r.first=114;r.key=30;r.end=4;}
    if(screen < 260){r.pill=26;r.start=27;r.grid=54;r.first=81;r.key=22;r.end=2;}
    // Companion owns Finder as a real upper widget. Reclaim its whole cell and gap below.
    if(finderAtTop){r.grid-=r.start;r.first-=r.start;r.start=0;r.pill=0;}
    r.navLeft=std::max(0.f,screen-r.end-3*r.key);
    const float pad=std::min(8.f,screen*.02f);
    const float limit=r.navLeft-pad;
    const float room=std::max(0.f,limit-r.first-Pitch-TrailingPad);
    const float in=std::clamp(widgets>0?widgets+2*pad:0.f,0.f,room);
    // Try all visible first. On overflow, one full slot is reserved for the existing flyout.
    const auto gapFor=[&](size_t shown){return pins>0&&pins<shown?GroupGap:0.f;};
    const auto wide=[&](size_t shown,bool more){return r.first+Pitch*float(shown+(more?1:0))+gapFor(shown)+TrailingPad;};
    r.visible=count;
    r.more=wide(count,false)>limit-in || (forced && count>forced);
    if(r.more){
        const float appRoom=std::max(0.f,limit-in-r.first-TrailingPad);
        const size_t capacity=size_t(std::floor(appRoom/Pitch));
        r.visible=std::min(count,capacity>0?capacity-1:0);
        if(forced)r.visible=std::min(r.visible,forced-1);
        if(r.visible && wide(r.visible,true)>limit-in)--r.visible;
    }
    r.gap=gapFor(r.visible);
    const float span=wide(r.visible,r.more);
    r.left=std::clamp(leftAlign?std::max(pad,in):(screen-span)*.5f,in,std::max(in,limit-span));
    r.right=r.left+span;
    return r;
}
} // namespace otb::dex
