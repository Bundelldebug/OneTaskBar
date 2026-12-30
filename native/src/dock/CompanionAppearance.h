#pragma once
#include <algorithm>
#include <cmath>
#include "ui/Material.h"
#include "gfx/Colours.h"
#include "ui/Style.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/DockLook.h"

namespace otb::companion_look {
// The compact controls and the expanding center share the dock material, independent of the panel theme.
inline bool DarkStrip() { return style::Fluid() ? !style::Day() : style::DockDark(); }
inline D2D1_COLOR_F StripInk(float alpha=1) {
    return DarkStrip() ? D2D1::ColorF(colour::kPaleInk,alpha) : D2D1::ColorF(colour::kDarkInk,alpha);
}
// Accent marks an actual value or primary action, never an inferred toggle state.
inline D2D1_COLOR_F Accent(float a=1){
    return StripInk(a);
}
inline void Solid(ID2D1DeviceContext* c, D2D1_RECT_F box, float radius, D2D1_COLOR_F color) {
    if(box.right<=box.left || box.bottom<=box.top) return;
    Com<ID2D1SolidColorBrush> b;
    if(SUCCEEDED(c->CreateSolidColorBrush(color,b.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect(box,radius,radius),b.Get());
}
inline void Strip(ID2D1DeviceContext* c, D2D1_RECT_F box, float corner,float hovered=0) {
    // These three input-shaped hosts have no backdrop layer. Keep the dock's glass treatment,
    // but give text a readable neutral underlay even against a white window, not a second colored rim.
    Solid(c,box,corner,DarkStrip()?D2D1::ColorF(colour::kPanelDark,.81f):D2D1::ColorF(colour::kPanelLight,.88f));
    material::DockPlate(c,box,corner);
    if(hovered>0) Solid(c,box,corner,StripInk(.065f*std::clamp(hovered,0.f,1.f)));
}
// The center is a live panel like Quick, not another dock plate. Keep the chosen dock ink
// readable even over an extreme backdrop, and use the panel's existing lens rim only once.
inline void RibbonGlass(ID2D1DeviceContext* c, D2D1_RECT_F box, float corner, bool live) {
    const bool dark = DarkStrip();
    D2D1_COLOR_F tint = dark ? D2D1::ColorF(colour::kRibbonDark, live ? .73f : 1.f)
                            : D2D1::ColorF(colour::kRibbonLight, live ? .70f : 1.f);
    D2D1_COLOR_F custom{};
    if (live && dark && dock_look::PanelFill(true, custom)) {
        custom.a = .76f;
        tint = custom;
    }
    Solid(c, box, corner, tint);
    if (!style::Light()) material::GlassEdge(c, box, corner);
}
inline void Panel(ID2D1DeviceContext* c, D2D1_RECT_F box, float corner) {
    Solid(c,box,corner,style::Day()?D2D1::ColorF(colour::kPanelLight,.96f):D2D1::ColorF(colour::kPanelDark,.89f));
    material::GlassPlate(c,box,corner);
}
// The home face becomes a single property list on narrow or magnified displays.
struct HomeFace {
    float w;bool media,stacked;float controls,actions,height;
    HomeFace(float width,bool hasMedia,bool stash):w(width),media(hasMedia),stacked(width<305),
        controls(media?(stacked?185.f:161.f):67.f),actions(stacked?124.f:62.f),
        height(controls+actions+(stash?54.f:0.f)+(media?32.f:29.f)){}
    float StashY()const{return controls+actions+8.f;}
    float MediaX(int i)const{return (stacked?w*.5f-41:w-118)+i*(stacked?41:42);}
    float MediaY()const{return stacked?151:99;}
    int HitMedia(float x,float y)const {
        if(!media || std::abs(y-MediaY())>20)return -1;
        for(int i=0;i<3;++i) if(std::abs(x-MediaX(i))<=20)return i;
        return -1;
    }
    int HitAction(float x,float y)const{
        if(x<18 || x>w-18 || y<controls || y>=controls+actions)return -1;
        return stacked?(y>=controls+62):(x>=w*.5f);
    }
};
// Rectangles are in design DIPs until placement into an identified monitor.
struct Lanes {float gutter,compact,home,status,clockX,quickX,quickWidth,leftBegin,leftEnd,rightBegin,rightEnd;};
inline Lanes Arrange(float available,float statusWidth) {
    const float half=available*.5f;
    const float gutter=std::clamp(available*.013f,6.f,18.f);
    const float compact=std::clamp(available*.15f,124.f,282.f);
    const float home=std::clamp(available-2*(gutter+40+8+72+8+14),124.f,396.f);
    const float seam=compact*.5f;
    const float reach=std::max(0.f,(home+std::max(0.f,home-42.f)*.034f-compact)*.5f);
    const float outboard=half-gutter-seam-16-reach;
    const float symmetric=std::max(96.f,statusWidth);
    const float status=std::min(symmetric,std::max(64.f,outboard-40));
    // Match the complete clockwise control group to the time capsule; keep both anchored symmetrically.
    const float quick=half>=seam+80?status:0.f;
    const float clockX=std::max(0.f,half-seam-8-status);
    const float quickX=half+seam+8;
    // Reserve the maximum elastic extension of HOME once. The two outer strips never
    // jump under the pointer when Home opens, when a lane is empty or when an activity changes.
    return {gutter,compact,home,status,clockX,quickX,quick,gutter,clockX-8-reach,
            quickX+quick+8+reach,available-gutter};
}
}
