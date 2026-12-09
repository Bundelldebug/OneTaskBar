#pragma once
#include "dock/CompanionAppearance.h"
#include "ui/Loc.h"
#include <array>

namespace otb::companion_home {
enum class Id { None, Close, Wifi, Bluetooth, Display, Quick, Mute, Level, Sound, Previous, Play, Next, Timer, Focus, Stash };
using Box=D2D1_RECT_F;
inline bool Inside(Box b,float x,float y){return x>=b.left&&x<b.right&&y>=b.top&&y<b.bottom;}
inline float Mid(float a,float b){return (a+b)*.5f;}
inline const wchar_t* Page(Id id){
    return id==Id::Wifi?L"wifi":id==Id::Bluetooth?L"bluetooth":id==Id::Display?L"display":id==Id::Sound?L"sound":nullptr;
}
inline const wchar_t* SystemPage(const std::wstring& k){
    if(k==L"wifi")return L"ms-settings:network-wifi";
    if(k==L"bluetooth")return L"ms-settings:bluetooth";
    if(k==L"display")return L"ms-settings:display";
    if(k==L"sound")return L"ms-settings:sound";
    return nullptr;
}
struct Layout {
    float w;bool media,stash,narrow;int columns;float mediaReveal;
    float pad,gridTop=61,gridHeight,audioTop,mediaTop,actions,stashTop,height;
    explicit Layout(float width,bool hasMedia,bool hasStash,float reveal=-1):w(width),media(hasMedia),stash(hasStash),narrow(w<305),
        columns(narrow?2:4),mediaReveal(reveal<0?float(media):std::clamp(reveal,0.f,1.f)),pad(w<220?10.f:18.f) {
        gridHeight=(4/columns)*51;
        audioTop=gridTop+gridHeight+5;
        mediaTop=audioTop+52;
        actions=mediaTop+mediaReveal*(narrow?96:65)+2;
        stashTop=actions+(narrow?80:49)+4;
        height=stashTop+(stash?37:0)+12;
    }
    Box Area(Id k)const{
        switch(k){
        case Id::Close:return {w-pad-29,13,w-pad+3,45};
        case Id::Wifi:case Id::Bluetooth:case Id::Display:case Id::Quick:{
            int i=int(k)-int(Id::Wifi);float cell=(w-2*pad)/columns;
            return {pad+(i%columns)*cell,gridTop+(i/columns)*51,pad+(i%columns+1)*cell,gridTop+(i/columns+1)*51};
        }
        case Id::Mute:return {pad,audioTop,pad+30,audioTop+42};
        case Id::Level:return {pad+30,audioTop,w-pad-30,audioTop+42};
        case Id::Sound:return {w-pad-30,audioTop,w-pad,audioTop+42};
        case Id::Previous:case Id::Play:case Id::Next:{
            if(!media)return {};
            int i=int(k)-int(Id::Previous);
            float step=narrow?std::min(38.f,(w-2*pad)/3):31.f;
            float base=narrow?w*.5f-1.5f*step:w-pad-3*step;
            float top=mediaTop+(narrow?46:1);
            return {base+i*step,top,base+(i+1)*step,top+36};
        }
        case Id::Timer:case Id::Focus:{
            bool second=k==Id::Focus;
            if(narrow)return {pad,actions+(second?40:0),w-pad,actions+(second?80:40)};
            return {second?w*.5f:pad,actions,second?w-pad:w*.5f,actions+49};
        }
        case Id::Stash:return stash?Box{pad,stashTop,w-pad,stashTop+34}:Box{};
        default:return {};
        }
    }
    float RailStart()const{return Area(Id::Level).left+4;}
    float RailEnd()const{return Area(Id::Level).right-4;}
    int LevelAt(float x)const{return int(std::lround(100*std::clamp((x-RailStart())/std::max(1.f,RailEnd()-RailStart()),0.f,1.f)));}
    Id Hit(float x,float y)const{
        for(int i=int(Id::Close);i<=int(Id::Stash);++i){
            Id id=Id(i);
            if(id>=Id::Previous&&id<=Id::Next&&mediaReveal<.96f)continue;
            if(Inside(Area(id),x,y))return id;
        }
        return Id::None;
    }
};
// Per-section reveal uses the common reversible spring ink. There is no additional ticking
// animation, independent timer or activity-dependent panel translation.
inline float Reveal(float ink,int section) {
    const float delay=.065f*section;
    const float t=std::clamp((ink-delay)/(1-delay),0.f,1.f);
    return t*t*(3-2*t);
}
struct Readout {
    std::wstring date,time,title,artist,timer,focus;ID2D1Bitmap* art=nullptr;
    bool audio=false,muted=false,wifiConnected=false,playing=false,previous=false,play=false,next=false;
    int volume=0;size_t stash=0;
};
inline const wchar_t* Tr(const wchar_t* ko,const wchar_t* en,const wchar_t* ja,const wchar_t* zh){return loc::Say(ko,en,ja,zh);}
inline void Paint(ID2D1DeviceContext* c,const Layout& l,const Readout& d,float offset,float ink){
    const auto fg=[](float a){return companion_look::StripInk(a);};
    const auto fill=[&](Box b,float r,float a){companion_look::Solid(c,b,r,fg(a));};
    const auto text=[&](const std::wstring& s,float size,Box b,float a,bool bold=false,Align align=Align::Leading){
        if(!s.empty()&&b.right>b.left)draw::Label(c,s,size,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,align,b,fg(a),false);
    };
    const auto glyph=[&](const char* name,float x,float y,float sz,float a){glyphs::Draw(c,name,fg(a),{x,y},sz);};
    D2D1_MATRIX_3X2_F old{};c->GetTransform(&old);
    const auto section=[&](int index,auto render){
        float a=Reveal(ink,index);if(a<=.003f)return;
        c->SetTransform(D2D1::Matrix3x2F::Translation(offset,(1-a)*(index?7.f:3.f))*old);
        render(a);
        c->SetTransform(old);
    };
    const float p=l.pad,w=l.w;
    section(0,[&](float a){
        text(d.date,l.narrow?18:22,{p,8,w-p-(l.narrow?31:109),49},a,true);
        if(!l.narrow)text(d.time,14,{w-p-105,8,w-p-34,49},a*.7f,false,Align::Trailing);
        auto b=l.Area(Id::Close);glyph("close",Mid(b.left,b.right),Mid(b.top,b.bottom),14,a*.8f);
    });
    section(1,[&](float a){
        const char* icons[]={d.wifiConnected?"wifi":"wifi-disconnected","bluetooth","brightness","pref-native-quick"};
        const wchar_t* labels[]={L"Wi-Fi",Tr(L"블루투스",L"Bluetooth",L"Bluetooth",L"蓝牙"),Tr(L"화면",L"Display",L"画面",L"显示"),Tr(L"빠른 설정",L"Quick panel",L"クイック設定",L"快捷设置")};
        for(int i=0;i<4;++i){
            auto b=l.Area(Id(int(Id::Wifi)+i));
            const float cx=Mid(b.left,b.right);
            if(i==0&&d.wifiConnected)fill({cx-15,b.top-1,cx+15,b.top+27},14,.12f*a);
            glyph(icons[i],cx,b.top+13,19,a*(i==0&&d.wifiConnected?1:.84f));
            text(labels[i],12,{b.left,b.top+26,b.right,b.bottom-1},a*.88f,false,Align::Center);
        }
    });
    section(2,[&](float a){
        const float y=l.audioTop+21;
        auto m=l.Area(Id::Mute),s=l.Area(Id::Sound);
        glyph(d.muted?"mute":d.volume<34?"volume-low":"volume",Mid(m.left,m.right),y,18,a*(d.audio?1:.32f));
        const float x=l.RailStart(),end=l.RailEnd(),level=x+(end-x)*std::clamp(d.volume,0,100)/100.f;
        fill({x,y-2.5f,end,y+2.5f},2.5f,.17f*a);
        if(d.audio){
            fill({x,y-2.5f,level,y+2.5f},2.5f,a*(d.muted?.38f:.85f));
            fill({level-4.5f,y-4.5f,level+4.5f,y+4.5f},4.5f,.98f*a);
        }
        glyph("headphones",Mid(s.left,s.right),y,17,.82f*a);
    });
    section(3,[&](float a){
        if(!l.media||l.mediaReveal<.005f)return;
        a*=l.mediaReveal;
        c->PushAxisAlignedClip({p,l.mediaTop,w-p,l.actions-1},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const float y=l.mediaTop,art=40;
        Box cover{p,y,p+art,y+art};
        if(d.art){
            if(a<.99f){auto layer=D2D1::LayerParameters1(cover);layer.opacity=a;c->PushLayer(layer,nullptr);}
            draw::Cover(c,d.art,cover,10);
            if(a<.99f)c->PopLayer();
        }else{fill(cover,10,.08f*a);glyph("headphones",p+20,y+20,21,a*.72f);}
        const float end=l.narrow?w-p:l.Area(Id::Previous).left-7;
        text(d.title,15,{p+48,y,end,y+22},a,true);text(d.artist,12,{p+48,y+20,end,y+42},.68f*a);
        const char* icons[]={"previous",d.playing?"pause":"play","next"};const bool active[]={d.previous,d.play,d.next};
        for(int i=0;i<3;++i){auto b=l.Area(Id(int(Id::Previous)+i));float x=Mid(b.left,b.right),cy=Mid(b.top,b.bottom);
            if(i==1)fill({x-14,cy-14,x+14,cy+14},14,.12f*a);
            glyph(icons[i],x,cy,i==1?16.f:14.f,a*(active[i]?1:.30f));
        }
        c->PopAxisAlignedClip();
    });
    section(4,[&](float a){
        fill({p,l.actions,w-p,l.stashTop-4},15,.055f*a);
        for(int i=0;i<2;++i){auto b=l.Area(i?Id::Focus:Id::Timer);float y=Mid(b.top,b.bottom);
            if(i&&!l.narrow)fill({b.left,y-10,b.left+1,y+10},.5f,.12f*a);
            glyph(i?"focus":"timer",b.left+18,y,16,.88f*a);
            const auto title=i?Tr(L"집중",L"Focus",L"集中",L"专注"):Tr(L"타이머",L"Timer",L"タイマー",L"计时器");
            text(title,14,{b.left+34,b.top+2,b.right-5,y+3},a,true);
            text(i?d.focus:d.timer,11,{b.left+34,y,b.right-5,b.bottom-2},.68f*a);
        }
        if(l.stash){auto b=l.Area(Id::Stash);float y=Mid(b.top,b.bottom);
            glyph("folder",p+13,y,15,.8f*a);
            text(Tr(L"보관함",L"Stash",L"保管庫",L"暂存"),13,{p+29,b.top,w-62,b.bottom},a);
            text(std::to_wstring(d.stash),13,{w-63,b.top,w-p-6,b.bottom},.7f*a,false,Align::Trailing);
        }
    });
}
}
