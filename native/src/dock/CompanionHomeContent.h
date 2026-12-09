#pragma once
#include "dock/CompanionAppearance.h"
#include "dock/CompanionHomeId.h"
#include "ui/Loc.h"
#include "ui/PillSlider.h"
#include "ui/QuickLook.h"
#include "ui/OutputKind.h"
#include <array>
#include <vector>

namespace otb::companion_home {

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
    float pad,gridTop,gridHeight,audioTop,brightTop,mediaTop,actions,noticeTop,stashTop,quickTop,height;
    std::size_t notices;
    static constexpr float kNoticeRow = 64.f;
    explicit Layout(float width,bool hasMedia,bool hasStash,float reveal=-1,bool hasBrightness=false,std::size_t noticeRows=0):w(width),media(hasMedia),stash(hasStash),narrow(w<305),brightness(hasBrightness),
        columns(w<248?1:2),mediaReveal(reveal<0?float(media):std::clamp(reveal,0.f,1.f)),pad(w<220?9.f:18.f),notices(std::min(noticeRows,kNoticeLimit)) {
        gridTop=80;
        gridHeight=(columns==1?2:1)*48;
        audioTop=gridTop+gridHeight+5;
        brightTop=audioTop+(narrow?62:0);
        mediaTop=audioTop+61+(brightness&&narrow?62:0);
        actions=mediaTop+mediaReveal*145;
        noticeTop=actions+2;
        stashTop=noticeTop+32.f+std::max(24.f,float(notices)*kNoticeRow);
        quickTop=stashTop+(stash?35:0)+6;
        height=stashTop+(stash?35:0)+10;
    }
    Box Area(Id k)const{
        switch(k){
        case Id::Close:return {w-pad-30,18,w-pad+2,50};
        case Id::Wifi:case Id::Bluetooth:{
            int i=int(k)-int(Id::Wifi);
            const float cell=(w-2*pad)/columns;
            const float y=gridTop+(i/columns)*48;
            return {pad+(i%columns)*cell,y,(i==2?w-pad:pad+(i%columns+1)*cell),y+48};
        }
        case Id::Mute:return {pad,audioTop+23,pad+32,audioTop+55};
        case Id::Level:return {pad+32,audioTop+23,brightness&&!narrow?w*.5f-3:w-pad,audioTop+55};
        case Id::Brightness:return brightness?Box{narrow?pad:w*.5f+3,brightTop+23,w-pad,brightTop+55}:Box{};
        // The shared MediaCard registers its own precise spots during drawing.
        case Id::Notices:return {pad,noticeTop,w-pad,stashTop};
        case Id::Stash:return stash?Box{pad,stashTop,w-pad,stashTop+34}:Box{};
        default:return {};
        }
    }
    Box SliderBox(Id id=Id::Level)const{
        if(id==Id::Brightness)return Area(id);
        const float cy=Mid(Area(Id::Level).top,Area(Id::Level).bottom);
        return {pad,cy-16,Area(Id::Level).right,cy+16};
    }
    float RailStart(Id id=Id::Level)const{return SliderBox(id).left;}
    float RailEnd(Id id=Id::Level)const{return SliderBox(id).right;}
    int LevelAt(float x,Id id=Id::Level)const{
        return int(std::lround(100*std::clamp((x-RailStart(id))/std::max(1.f,RailEnd(id)-RailStart(id)),0.f,1.f)));
    }
    Id Hit(float x,float y)const{
        for(int i=int(Id::Close);i<int(Id::Notices);++i){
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
    std::function<void(Box,float)> drawPlayer;
    std::wstring date,time,title,artist,endpoint,identity;const char* identityGlyph="home";ID2D1Bitmap* art=nullptr;
    bool audio=false,muted=false,bluetoothKnown=false,bluetoothPresent=false,bluetoothOn=false,wifiConnected=false,playing=false,previous=false,play=false,next=false;
    const std::vector<NoticePreview>* notices=nullptr;
    std::size_t noticeCount=0;
    float viewTop=0,viewBottom=0;
    int volume=0,brightness=-1;Id hovered=Id::None,down=Id::None;size_t stash=0;
};
inline const wchar_t* Tr(const wchar_t* ko,const wchar_t* en,const wchar_t* ja,const wchar_t* zh){return loc::Say(ko,en,ja,zh);}
inline void Paint(ID2D1DeviceContext* c,const Layout& l,const Readout& d,float offset,float ink){
    const auto fg=[](float a){auto color=material::Text();color.a*=a;return color;};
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
        if(d.hovered!=id || id==Id::Level || id==Id::Brightness || id==Id::Mute)return;
        const auto b=l.Area(id);
        fill({b.left+1,b.top+1,b.right-1,b.bottom-1},(b.bottom-b.top-2)*.5f,(d.down==id?.15f:.085f)*a);
    };
    const auto nav=[&](const Box& b,float a){
        if(b.right-b.left>=112)glyph("chevron",b.right-12,Mid(b.top,b.bottom),10,.58f*a);
    };
    section(0,[&](float a){
        const auto close=l.Area(Id::Close);
        const float font=w<220?22.f:quick_look::kClockSize;
        const float th=draw::TextHeight(d.time,font,DWRITE_FONT_WEIGHT_SEMI_BOLD,300,60);
        const float dh=draw::TextHeight(d.date,quick_look::kDateSize,DWRITE_FONT_WEIGHT_NORMAL,300,40);
        const float y=quick_look::HeaderStart(12,64,th,dh);
        text(d.time,font,{p,y,close.left-2,y+th},a,true);
        text(d.date,quick_look::kDateSize,{p,y+th,w-p,y+th+dh},.73f*a);
        if(w>=305&&!d.identity.empty()){
            glyph(d.identityGlyph,close.left-101,32,14,a*.8f);
            text(d.identity,12,{close.left-90,17,close.left-5,46},.76f*a,true);
        }
        fill({close.left+3,close.top+3,close.right-3,close.bottom-3},13,.08f*a);
        hover(Id::Close,a);glyph("close",Mid(close.left,close.right),Mid(close.top,close.bottom),12,.85f*a);
    });
    section(1,[&](float a){
        const float y=l.audioTop;
        const float audioRight=l.Area(Id::Level).right;
        const int level = d.muted ? 0 : d.volume;
        text(loc::T(L"음량"),14,{p+4,y-1,audioRight-42,y+22},a,true);
        if (!style::ValueNumbers() || !d.audio)
            text(d.audio?std::to_wstring(level)+L"%":L"—",14,{audioRight-44,y-1,audioRight-4,y+22},.88f*a,true,Align::Trailing);
        const auto inverse=!style::Day()?D2D1::ColorF(0x19221E):D2D1::ColorF(0xFFFFFF);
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
            text(loc::T(L"밝기"),14,{l.Area(Id::Brightness).left+4,top-1,w-p-44,top+22},a,true);
            if (!style::ValueNumbers())
                text(std::to_wstring(d.brightness)+L"%",14,{w-p-48,top,w-p-10,top+21},.88f*a,true,Align::Trailing);
            drawSlider(Id::Brightness,d.brightness,"brightness",true);
            hover(Id::Brightness,a);
        }
    });
    section(2,[&](float a){

        const char* icons[]={d.wifiConnected?"wifi":"wifi-disconnected","bluetooth","brightness"};
        const wchar_t* labels[]={L"Wi-Fi",Tr(L"블루투스",L"Bluetooth",L"Bluetooth",L"蓝牙"),Tr(L"디스플레이",L"Display",L"ディスプレイ",L"显示")};
        for(int i=0;i<2;++i){
            const auto b=l.Area(Id(int(Id::Wifi)+i));
            const float cy=Mid(b.top,b.bottom);
            film({b.left+1,b.top+1,b.right-1,b.bottom-1},23,a);
            const auto t=quick_look::Tile(b,false,false);const float x=t.cx,r=t.size*.5f;
            if(i==0?d.wifiConnected:d.bluetoothOn){
                quick_look::Medallion(c,{x-r,cy-r,x+r,cy+r},fg(a),a>.95f&&!style::Light());
                auto on=!style::Day()?D2D1::ColorF(0x19221E,a):D2D1::ColorF(0xFFFFFF,a);
                glyphs::Draw(c,icons[i],on,{x,cy},19);
            }else{quick_look::Medallion(c,{x-r,cy-r,x+r,cy+r},fg(.11f*a),a>.95f&&!style::Light());glyph(icons[i],x,cy,14,.86f*a);}
            hover(Id(int(Id::Wifi)+i),a);
            const float left=b.left+t.size+15,right=b.right-(b.right-b.left>=112?23:3);
            if(i==1){
                text(labels[i],13,{left,b.top+3,right,cy+2},a);
                const auto status=!d.bluetoothKnown?Tr(L"확인 중",L"Checking",L"確認中",L"正在检查"):
                    !d.bluetoothPresent?Tr(L"사용할 수 없음",L"Unavailable",L"利用不可",L"不可用"):
                    d.bluetoothOn?Tr(L"켜짐",L"On",L"オン",L"开启"):Tr(L"꺼짐",L"Off",L"オフ",L"关闭");
                text(status,10.5f,{left,cy-1,right,b.bottom-3},.75f*a);
            }else text(labels[i],13,{left,b.top,right,b.bottom},a);
            nav(b,a);
        }
    });
    section(3,[&](float a){
        if(!l.media||l.mediaReveal<.005f)return;
        a*=l.mediaReveal;
        c->PushAxisAlignedClip({p,l.mediaTop,w-p,l.actions-1},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if(d.drawPlayer)d.drawPlayer({p,l.mediaTop,w-p,l.mediaTop+139},a);
        c->PopAxisAlignedClip();
    });
    section(4,[&](float a){

        const auto b=l.Area(Id::Notices);
        glyph("notification",b.left+15,b.top+14,15,.88f*a);
        text(loc::T(L"\uC54C\uB9BC"),14,{b.left+29,b.top,b.right-42,b.top+28},a,true);
        if (d.noticeCount)
            text(std::to_wstring(d.noticeCount),12,{b.right-42,b.top,b.right-6,b.top+28},.75f*a,false,Align::Trailing);
        if (!d.notices || d.notices->empty())
            text(Tr(L"\uC0C8 \uC54C\uB9BC \uC5C6\uC74C",L"No notifications",L"\u901A\u77E5\u306A\u3057",L"\u6682\u65E0\u901A\u77E5"),12,{b.left+8,b.top+28,b.right-8,b.bottom},.72f*a);
        if (d.notices) for (std::size_t i=0;i<l.notices;++i) {
            const float y=b.top+29.f+float(i)*Layout::kNoticeRow;
            if (y+Layout::kNoticeRow < d.viewTop-8.f || y > d.viewBottom+8.f) continue;
            const auto& notice=(*d.notices)[i];
            film({b.left+1,y,b.right-1,y+59.f},19,a);
            glyph("notification",b.left+19,y+28.f,15,.72f*a);
            const float x=b.left+35.f,r=b.right-10.f;
            const std::wstring& title=notice.title.empty()?notice.app:notice.title;
            const std::wstring& subject=notice.title.empty()?notice.body:notice.app;
            text(subject,10.f,{x,y+4.f,r,y+18.f},.72f*a);
            text(title,13.f,{x,y+17.f,r,y+37.f},a,true);
            if (!notice.title.empty()) text(notice.body,11.f,{x,y+35.f,r,y+54.f},.77f*a);
        }
        if(l.stash){auto b=l.Area(Id::Stash);float y=Mid(b.top,b.bottom);
            hover(Id::Stash,a);glyph("folder",p+13,y,15,.8f*a);
            text(Tr(L"보관함",L"Stash",L"保管庫",L"暂存"),13,{p+29,b.top,w-62,b.bottom},a);
            text(std::to_wstring(d.stash),13,{w-63,b.top,w-p-6,b.bottom},.7f*a,false,Align::Trailing);
        }
    });
}
}
