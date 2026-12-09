#pragma once
#include "dock/CompanionAppearance.h"
#include "ui/Loc.h"
#include "ui/PillSlider.h"
#include "ui/QuickLook.h"
#include "ui/OutputKind.h"
#include <array>

namespace otb::companion_home {
enum class Id { None, Close, Wifi, Bluetooth, Display, Quick, Mute, Level, Sound, Previous, Play, Next, Timer, Focus, Stash, Brightness };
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
    float w;bool media,stash,narrow,brightness;int columns;float mediaReveal;
    float pad,gridTop,gridHeight,audioTop,brightTop,mediaTop,actions,stashTop,quickTop,height;
    explicit Layout(float width,bool hasMedia,bool hasStash,float reveal=-1,bool hasBrightness=false):w(width),media(hasMedia),stash(hasStash),narrow(w<305),brightness(hasBrightness),
        columns(w<248?1:2),mediaReveal(reveal<0?float(media):std::clamp(reveal,0.f,1.f)),pad(w<220?9.f:18.f) {
        audioTop=75;
        brightTop=audioTop+108;
        gridTop=audioTop+111+(brightness?58.f:0.f);
        gridHeight=(columns==1?3:2)*36;
        mediaTop=gridTop+gridHeight+8;
        actions=mediaTop+mediaReveal*(narrow?92:55);
        stashTop=actions+(narrow?76:46);
        quickTop=stashTop+(stash?35:0)+6;
        height=quickTop+42+10;
    }
    Box Area(Id k)const{
        switch(k){
        case Id::Close:return {w-pad-30,18,w-pad+2,50};
        case Id::Wifi:case Id::Bluetooth:case Id::Display:{
            int i=int(k)-int(Id::Wifi);
            const float cell=(w-2*pad)/columns;
            const float y=gridTop+(i/columns)*36;
            return {pad+(i%columns)*cell,y,(i==2?w-pad:pad+(i%columns+1)*cell),y+36};
        }
        case Id::Quick:return {pad,quickTop,w-pad,quickTop+42};
        case Id::Mute:return {pad,audioTop+27,pad+36,audioTop+63};
        case Id::Level:return {pad+36,audioTop+27,w-pad-5,audioTop+63};
        case Id::Sound:return {pad,audioTop+64,w-pad,audioTop+100};
        case Id::Brightness:return brightness?Box{pad,brightTop+23,w-pad,brightTop+55}:Box{};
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
            if(narrow)return {pad,actions+(second?38:0),w-pad,actions+(second?76:38)};
            return {second?w*.5f:pad,actions,second?w-pad:w*.5f,actions+46};
        }
        case Id::Stash:return stash?Box{pad,stashTop,w-pad,stashTop+34}:Box{};
        default:return {};
        }
    }
    Box SliderBox(Id id=Id::Level)const{
        if(id==Id::Brightness)return Area(id);
        const float cy=Mid(Area(Id::Level).top,Area(Id::Level).bottom);
        return {pad,cy-16,w-pad,cy+16};
    }
    float RailStart(Id id=Id::Level)const{return SliderBox(id).left;}
    float RailEnd(Id id=Id::Level)const{return SliderBox(id).right;}
    int LevelAt(float x,Id id=Id::Level)const{
        return int(std::lround(100*std::clamp((x-RailStart(id))/std::max(1.f,RailEnd(id)-RailStart(id)),0.f,1.f)));
    }
    Id Hit(float x,float y)const{
        for(int i=int(Id::Close);i<=int(Id::Brightness);++i){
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
    std::wstring date,time,title,artist,timer,focus,endpoint,identity;const char* identityGlyph="home";ID2D1Bitmap* art=nullptr;
    bool audio=false,muted=false,wifiConnected=false,playing=false,previous=false,play=false,next=false;
    int volume=0,brightness=-1;Id hovered=Id::None,down=Id::None;size_t stash=0;
};
inline const wchar_t* Tr(const wchar_t* ko,const wchar_t* en,const wchar_t* ja,const wchar_t* zh){return loc::Say(ko,en,ja,zh);}
inline void Paint(ID2D1DeviceContext* c,const Layout& l,const Readout& d,float offset,float ink){
    const auto fg=[](float a){return companion_look::StripInk(a);};
    const auto fill=[&](Box b,float r,float a){companion_look::Solid(c,b,r,fg(a));};
    const auto film=[&](Box b,float r,float a){
        if (style::Light()) fill(b,r,.08f*a);
        else material::Film(c,b,r,a);
    };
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
    const auto hover=[&](Id id,float a){
        if(d.hovered!=id)return;
        const auto b=l.Area(id);
        fill({b.left+1,b.top+1,b.right-1,b.bottom-1},10,(d.down==id?.15f:.085f)*a);
    };
    const auto nav=[&](const Box& b,float a){
        if(b.right-b.left>=112)glyph("chevron",b.right-12,Mid(b.top,b.bottom),10,.58f*a);
    };
    section(0,[&](float a){
        const auto close=l.Area(Id::Close);
        text(d.time,w<220?22:quick_look::kClockSize,{p,12,close.left-2,46},a,true);
        text(d.date,quick_look::kDateSize,{p,44,w-p,67},.73f*a);
        if(w>=305){
            glyph(d.identityGlyph,close.left-101,32,14,a*.8f);
            text(d.identity,12,{close.left-90,17,close.left-5,46},.76f*a,true);
        }
        fill({close.left+3,close.top+3,close.right-3,close.bottom-3},13,.08f*a);
        hover(Id::Close,a);glyph("close",Mid(close.left,close.right),Mid(close.top,close.bottom),12,.85f*a);
    });
    section(1,[&](float a){
        const float y=l.audioTop;
        film({p,y,w-p,y+103},20,a);
        const int level = d.muted ? 0 : d.volume;
        text(loc::T(L"음량"),14,{p+4,y+2,w-p-45,y+30},a,true);
        if (!style::ValueNumbers() || !d.audio)
            text(d.audio?std::to_wstring(level)+L"%":L"—",14,{w-p-48,y+2,w-p-10,y+30},.88f*a,true,Align::Trailing);
        const auto inverse=companion_look::DarkStrip()?D2D1::ColorF(0x19221E):D2D1::ColorF(0xFFFFFF);
        const SliderTone tone{fg(.13f),fg(1),fg(.9f),inverse};
        const auto drawSlider=[&](Id id,int level,const char* mark,bool available,const std::wstring& endpoint={}){
            auto layer=D2D1::LayerParameters1();
            layer.opacity=a*(available?1.f:.42f);
            c->PushLayer(layer,nullptr);
            DrawGlassSlider(c,l.SliderBox(id),level,mark,!style::Light(),false,endpoint,&tone);
            c->PopLayer();
        };
        const auto device=level>0 && d.audio ? OutputKind(d.endpoint) : nullptr;
        const char* volumeGlyph=device?device:(d.muted||level==0?"mute":level<=33?"volume-low":"volume");
        drawSlider(Id::Level,d.audio?level:0,volumeGlyph,d.audio,d.endpoint);
        if (d.audio){hover(Id::Mute,a);hover(Id::Level,a);}
        if (l.brightness && d.brightness>=0) {
            const float top=l.brightTop;
            text(loc::T(L"밝기"),14,{p+4,top,w-p-48,top+21},a,true);
            if (!style::ValueNumbers())
                text(std::to_wstring(d.brightness)+L"%",14,{w-p-48,top,w-p-10,top+21},.88f*a,true,Align::Trailing);
            drawSlider(Id::Brightness,d.brightness,"brightness",true);
            hover(Id::Brightness,a);
        }
        const auto o=l.Area(Id::Sound);hover(Id::Sound,a);

        glyph("headphones",p+17,Mid(o.top,o.bottom),15,.77f*a);
        text(d.endpoint.empty()?loc::T(L"오디오 출력"):d.endpoint,12,
             {p+32,o.top+1,w-p-(w>=160?24:4),o.bottom},.82f*a);
        nav(o,a);
    });
    section(2,[&](float a){

        const char* icons[]={d.wifiConnected?"wifi":"wifi-disconnected","bluetooth","brightness"};
        const wchar_t* labels[]={L"Wi-Fi",Tr(L"블루투스",L"Bluetooth",L"Bluetooth",L"蓝牙"),Tr(L"디스플레이",L"Display",L"ディスプレイ",L"显示")};
        for(int i=0;i<3;++i){
            const auto b=l.Area(Id(int(Id::Wifi)+i));
            const float cy=Mid(b.top,b.bottom);
            film({b.left+1,b.top+1,b.right-1,b.bottom-1},17,a);
            const float x=b.left+19;
            if(i==0&&d.wifiConnected){
                quick_look::Medallion(c,{x-13,cy-13,x+13,cy+13},fg(a),a>.95f&&!style::Light());
                auto on=companion_look::DarkStrip()?D2D1::ColorF(0x19221E,a):D2D1::ColorF(0xFFFFFF,a);
                glyphs::Draw(c,icons[i],on,{x,cy},14);
            }else{quick_look::Medallion(c,{x-13,cy-13,x+13,cy+13},fg(.11f*a),a>.95f&&!style::Light());glyph(icons[i],x,cy,14,.86f*a);}
            hover(Id(int(Id::Wifi)+i),a);
            text(labels[i],13,{b.left+37,b.top,b.right-(b.right-b.left>=112?23:3),b.bottom},a);
            nav(b,a);
        }
    });
    section(3,[&](float a){
        if(!l.media||l.mediaReveal<.005f)return;
        a*=l.mediaReveal;
        c->PushAxisAlignedClip({p,l.mediaTop,w-p,l.actions-1},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const float y=l.mediaTop,art=40;
        film({p,y-3,w-p,l.actions-4},17,a);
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
            if(active[i])hover(Id(int(Id::Previous)+i),a);
            if(i==1)fill({x-14,cy-14,x+14,cy+14},14,.12f*a);
            glyph(icons[i],x,cy,i==1?16.f:14.f,a*(active[i]?1:.30f));
        }
        c->PopAxisAlignedClip();
    });
    section(4,[&](float a){

        for(int i=0;i<2;++i){auto b=l.Area(i?Id::Focus:Id::Timer);float y=Mid(b.top,b.bottom);
            hover(i?Id::Focus:Id::Timer,a);
            fill({b.left+1,b.top+2,b.right-1,b.bottom-2},19,.065f*a);
            glyph(i?"focus":"timer",b.left+18,y,16,.88f*a);
            const auto title=i?Tr(L"집중",L"Focus",L"集中",L"专注"):Tr(L"타이머",L"Timer",L"タイマー",L"计时器");
            text(title,14,{b.left+34,b.top+2,b.right-5,y+3},a,true);
            text(i?d.focus:d.timer,11,{b.left+34,y,b.right-5,b.bottom-2},.68f*a);
        }
        if(l.stash){auto b=l.Area(Id::Stash);float y=Mid(b.top,b.bottom);
            hover(Id::Stash,a);glyph("folder",p+13,y,15,.8f*a);
            text(Tr(L"보관함",L"Stash",L"保管庫",L"暂存"),13,{p+29,b.top,w-62,b.bottom},a);
            text(std::to_wstring(d.stash),13,{w-63,b.top,w-p-6,b.bottom},.7f*a,false,Align::Trailing);
        }
        const auto q=l.Area(Id::Quick);
        const float cy=Mid(q.top,q.bottom);
        fill({q.left,q.top+4,q.right,q.bottom-4},17,.075f*a);
        hover(Id::Quick,a);glyph("pref-native-quick",p+16,cy,19,a);
        text(loc::T(L"빠른 설정"),13,{p+32,q.top,w-p-18,q.bottom},a,true);
        nav(q,a);
    });
}
}
