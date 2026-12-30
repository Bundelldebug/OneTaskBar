#include "dock/MediaDrop.h"
#include "dock/CompanionAppearance.h"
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
    companion_look::Strip(dc,box,24);
    return true;
}
void MediaDrop::PaceCompanion() {
    player.Update(Handle(),Visible(),state);
}
void MediaDrop::CompanionContent(ID2D1DeviceContext* c) {
    MediaCard::Hooks hooks{
        [&](int id,const D2D1_RECT_F& r,const std::function<void()>& paint){LauncherPanel::Press(c,id,r,paint);},
        [&](int id,const D2D1_RECT_F& r){Spot(id,r);}
    };
    hooks.over=Unveiled({0,0,width,height-34});
    player.Draw(c,{0,0,width,height-34},24,state,device,surface.Scale(),hooks);
    const D2D1_RECT_F theater{12,height-33,width-12,height-1};
    LauncherPanel::Press(c,kTheater,theater,[&]{
        glyphs::Draw(c,"second-screen",companion_look::StripInk(.78f),{theater.left+15,height-17},16);
        draw::Label(c,loc::Say(L"전체 화면",L"Fullscreen",L"全画面",L"全屏"),12,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,
                    {theater.left+30,theater.top,theater.right,theater.bottom},companion_look::StripInk(),false);
    });
}
}
