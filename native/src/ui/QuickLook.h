#pragma once

#include <algorithm>
#include "ui/Material.h"
#include "gfx/Colours.h"
#include "ui/FluidLook.h"
#include "ui/Draw.h"
#include "ui/OutputKind.h"
#include "ui/PillSlider.h"

namespace otb::quick_look {

inline constexpr float kPanelRadius = 30.f;
inline constexpr float kClockSize = 28.f;
inline constexpr float kDateSize = 12.f;

inline constexpr float kControl=60.f,kGap=10.f;
inline D2D1_COLOR_F FlatCard(){return style::Fluid()?fluid_look::Card():style::Glass95()?D2D1::ColorF(colour::kGlassCard,0x32/255.f):D2D1::ColorF(colour::kWhite,0x18/255.f);}
inline D2D1_COLOR_F FlatInactive(){return style::Fluid()?material::Wash(0x24/255.f):style::Glass95()?D2D1::ColorF(colour::kGlassInactive,0x47/255.f):D2D1::ColorF(colour::kBlack,0x2A/255.f);}
inline void Level(ID2D1DeviceContext* c,D2D1_RECT_F box,bool volume,int value,bool muted,bool vertical,const std::wstring& output,bool allowNumber=true){
    const char* device=volume&&!muted&&value>0?OutputKind(output):nullptr;
    const char* mark=!volume?"brightness":device?device:muted||value<=0?"mute":value<=33?"volume-low":"volume";
    DrawGlassSlider(c,box,volume&&muted?0:std::max(0,value),mark,true,vertical,output,nullptr,allowNumber);
}
inline void Words(ID2D1DeviceContext* c,const D2D1_RECT_F& rect,float size,const std::wstring& title,const std::wstring& caption){
    const float left=rect.left+size+18,right=rect.right-8;
    const float nh=draw::TextHeight(title,13,DWRITE_FONT_WEIGHT_SEMI_BOLD,300,40),ch=caption.empty()?0:draw::TextHeight(caption,10.5f,DWRITE_FONT_WEIGHT_NORMAL,300,40);
    const float y=(rect.top+rect.bottom-nh-ch)*.5f;
    draw::Label(c,title,13,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,{left,y,right,y+nh},material::Text(),false,true);
    if(ch)draw::Label(c,caption,10.5f,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{left,y+nh,right,y+nh+ch},material::Muted(),false,true);
}
struct TileMetrics { float size,cx,cy; };
inline TileMetrics Tile(const D2D1_RECT_F& r,bool solo,bool tall){
    const float w=r.right-r.left,h=r.bottom-r.top;
    const float size=solo?std::max(28.f,std::min(w,h)-2):std::min(42.f,std::max(28.f,std::min(w-12,h-10)));
    return {size,solo?(r.left+r.right)/2:r.left+(tall?5:7)+size/2,tall?r.top+7+size/2:(r.top+r.bottom)/2};
}
// Explicit vertical rhythm keeps the first line below the outer glass and shadow at any DPI.
inline float HeaderStart(float top,float height,float timeHeight,float dateHeight){
    return top+(height-timeHeight-dateHeight)*.5f;
}
inline float PanelCorner(float width, float height) {
    return std::min(kPanelRadius, std::min(width, height) * .5f);
}

// The same filled control and lens edge appear in the Quick grid and companion controls.
// Palette and glyph remain with the caller because the companion can use a separate dock theme.
inline void Medallion(ID2D1DeviceContext* context, const D2D1_RECT_F& box,
                       const D2D1_COLOR_F& tone, bool edge = true) {
    const float rx=(box.right-box.left)*.5f, ry=(box.bottom-box.top)*.5f;
    if (rx<=0 || ry<=0) return;
    Com<ID2D1SolidColorBrush> brush;
    if (SUCCEEDED(context->CreateSolidColorBrush(tone,brush.Put())))
        context->FillEllipse(D2D1::Ellipse({box.left+rx,box.top+ry},rx,ry),brush.Get());
    if (edge) material::GlassEdge(context,box,std::min(rx,ry));
}

}  // namespace otb::quick_look
