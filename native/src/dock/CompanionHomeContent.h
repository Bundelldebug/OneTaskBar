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
// Wide is an expanded-player composition, never a generic dashboard breakpoint.
inline float HomeWidth(float normal,float monitor,bool poster){
    const float available=std::min(672.f,monitor-2*248.f);
    return poster && available>=610.f?available:normal;
}
inline float PlayerWidth(float w){return w>=610?std::round(w*.42f):w-2*(w<220?9.f:18.f);}
struct Layout {
    float w;bool media,stash,narrow,brightness;int columns;float mediaReveal;
    float stackBottom,controlX;float pad,gridTop,gridHeight,audioTop,brightTop,mediaTop,actions,noticeTop,stashTop,quickTop,height;
    explicit Layout(float width,bool hasMedia,bool hasStash,float reveal=-1,bool hasBrightness=false,float noticeSpace=24,float stackHeight=-1):w(width),media(hasMedia),stash(hasStash),narrow(w<305),brightness(hasBrightness),
        columns(w<248?1:2),mediaReveal(reveal<0?float(media):std::clamp(reveal,0.f,1.f)),pad(w<220?9.f:18.f) {
        const float stack=stackHeight<0?mediaReveal*147:stackHeight;
        stackBottom=80+stack;controlX=w>=610?pad+PlayerWidth(w)+12:pad;
        gridTop=w>=610?80:stackBottom;
        const float row=Row(),gap=quick_look::kGap;
        gridHeight=(columns==1?2*row+gap:row);
        brightTop=gridTop+gridHeight+gap;
        audioTop=brightTop+(brightness?row+gap:0);
        mediaTop=80;
        actions=audioTop+row+gap;
        noticeTop=actions+2;
        stashTop=noticeTop+49.f+std::max(24.f,noticeSpace);
        quickTop=stashTop+(stash?35:0)+6;
        height=std::max(stackBottom,stashTop+(stash?35:0))+10;
    }
    float Row()const{return std::clamp(((w-pad-controlX)+quick_look::kGap)/4-quick_look::kGap,44.f,quick_look::kControl);}
    Box Area(Id k)const{
        switch(k){
        case Id::Close:return {w-pad-30,18,w-pad+2,50};
        case Id::Wifi:case Id::Bluetooth:{
            int i=int(k)-int(Id::Wifi);
            const float gap=quick_look::kGap,cell=(w-pad-controlX-(columns-1)*gap)/columns;
            const float y=gridTop+(i/columns)*(Row()+gap),x=controlX+(i%columns)*(cell+gap);
            return {x,y,x+cell,y+Row()};
        }
        case Id::Mute:return {w-pad-Row(),audioTop,w-pad,audioTop+Row()};
        case Id::Theme:return brightness?Box{w-pad-Row(),brightTop,w-pad,brightTop+Row()}:Box{};
        case Id::Level:return {controlX,audioTop,Area(Id::Mute).left-quick_look::kGap,audioTop+Row()};
        case Id::Brightness:return brightness?Box{controlX,brightTop,Area(Id::Theme).left-quick_look::kGap,brightTop+Row()}:Box{};
        // The shared MediaCard registers its own precise spots during drawing.
        case Id::Notices:return {controlX,noticeTop,w-pad,stashTop};
        case Id::Stash:return stash?Box{controlX,stashTop,w-pad,stashTop+34}:Box{};
        default:return {};
        }
    }
    Box SliderBox(Id id=Id::Level)const{
        return Area(id);
    }
    float RailStart(Id id=Id::Level)const{return SliderBox(id).left;}
    float RailEnd(Id id=Id::Level)const{return SliderBox(id).right;}
    int LevelAt(float x,Id id=Id::Level)const{
        return int(std::lround(100*std::clamp((x-RailStart(id))/std::max(1.f,RailEnd(id)-RailStart(id)),0.f,1.f)));
    }
    Id Hit(float x,float y)const{
        if(Inside(Area(Id::Theme),x,y))return Id::Theme;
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
    std::function<void(Box,float)> drawPlayer, drawNotices;
    std::function<void(Box)> clearBox;
    std::wstring wifiCaption,bluetoothCaption;
    std::wstring date,time,title,artist,endpoint,identity;const char* identityGlyph="home";ID2D1Bitmap* art=nullptr;
    bool audio=false,muted=false,bluetoothKnown=false,bluetoothPresent=false,bluetoothOn=false,wifiConnected=false,playing=false,previous=false,play=false,next=false;

    std::size_t noticeCount=0;
    float viewTop=0,viewBottom=0;
    int volume=0,brightness=-1;Id hovered=Id::None,down=Id::None;size_t stash=0;
};
inline const wchar_t* Tr(const wchar_t* ko,const wchar_t* en,const wchar_t* ja,const wchar_t* zh){return loc::Say(ko,en,ja,zh);}
static inline void PaintHomeNotices(ID2D1DeviceContext*& context, const Layout& layout, const Readout& readout, auto& text, auto& glyph,
    const float& width, const float& padding, auto& hover, float& alpha) {
    const auto b=layout.Area(Id::Notices);
    auto title=loc::T(L"\uC54C\uB9BC");
    if(readout.noticeCount)title+=L"  "+std::to_wstring(readout.noticeCount);
    const auto clearText=loc::T(L"\uBAA8\uB450 \uC9C0\uC6B0\uAE30");
    const float clearWidth=draw::TextWidth(clearText,13,DWRITE_FONT_WEIGHT_NORMAL)+25.3f;
    const Box clear{b.right-3-clearWidth,b.top,b.right-3,b.top+39};
    text(title,17,{b.left+6,b.top,clear.left-6,b.top+39},alpha,true);
    if (readout.noticeCount) {
        material::Card(context,clear,19.5f,alpha);
        text(clearText,13,clear,alpha,false,Align::Center);
        if(readout.clearBox&&alpha>.97f)readout.clearBox(clear);
    }
    if(readout.drawNotices)
        readout.drawNotices({b.left,b.top+46.f,b.right,b.bottom},alpha);
    else
        text(Tr(L"\uC54C\uB9BC\uC774 \uC5C6\uC2B5\uB2C8\uB2E4.",L"No notifications",L"\u901A\u77E5\u306A\u3057",L"\u6682\u65E0\u901A\u77E5"),13,
             {b.left+8,b.top+46.f,b.right-8,b.bottom},.72f*alpha,false,Align::Center);
    if(layout.stash){auto b=layout.Area(Id::Stash);float y=Mid(b.top,b.bottom);
        hover(Id::Stash,alpha);glyph("folder",b.left+13,y,15,.8f*alpha);
        text(Tr(L"보관함",L"Stash",L"保管庫",L"暂存"),13,{b.left+29,b.top,width-62,b.bottom},alpha);
        text(std::to_wstring(readout.stash),13,{width-63,b.top,width-padding-6,b.bottom},.7f*alpha,false,Align::Trailing);
    }
}

static inline void PaintHomeSliders(ID2D1DeviceContext*& context, const Layout& layout, const Readout& readout, auto& fill, float& alpha) {
    auto slider=[&](Id id,int value,bool enabled){
        auto layer=D2D1::LayerParameters1();layer.opacity=alpha*(enabled?1.f:.42f);context->PushLayer(layer,nullptr);
        const bool volume=id==Id::Level;
        quick_look::Level(context,layout.SliderBox(id),volume,value,volume&&readout.muted,false,volume?readout.endpoint:std::wstring{},false);
        context->PopLayer();
    };
    auto button=[&](Id id,const char* glyph,bool on,bool available){
        const auto b=layout.Area(id);const auto t=quick_look::Tile(b,true,false);const float r=t.size*.5f;
        auto layer=D2D1::LayerParameters1();layer.opacity=alpha*(available?1.f:.45f);context->PushLayer(layer,nullptr);
        companion_look::Solid(context,b,layout.Row()*.5f,quick_look::FlatCard());
        quick_look::Medallion(context,{t.cx-r,t.cy-r,t.cx+r,t.cy+r},on?material::OnFace():quick_look::FlatInactive());
        glyphs::Draw(context,glyph,on?material::OnInk():material::Text(),{t.cx,t.cy},25);
        if(available && readout.hovered==id)fill(b,layout.Row()*.5f,readout.down==id?.14f:.075f);
        context->PopLayer();
    };
    if(layout.brightness){
        slider(Id::Brightness,readout.brightness,readout.brightness>=0);
        button(Id::Theme,"moon",style::Dark(),true);
    }
    slider(Id::Level,readout.volume,readout.audio);
    button(Id::Mute,readout.muted||readout.volume<=0?"mute":"volume",readout.muted||readout.volume<=0,readout.audio);
}

static inline void PaintHomeConnections(ID2D1DeviceContext*& context, const Layout& layout, const Readout& readout, auto& hover, float& alpha) {
    for(int i=0;i<2;++i){
        Id id=i?Id::Bluetooth:Id::Wifi;
        const auto b=layout.Area(id);const bool on=i?readout.bluetoothOn:readout.wifiConnected;
        const auto t=quick_look::Tile(b,false,false);const float r=t.size*.5f;
        auto layer=D2D1::LayerParameters1();layer.opacity=alpha;context->PushLayer(layer,nullptr);
        companion_look::Solid(context,b,layout.Row()*.5f,quick_look::FlatCard());
        const Box circle{t.cx-r,t.cy-r,t.cx+r,t.cy+r};
        quick_look::Medallion(context,circle,on?material::OnFace():quick_look::FlatInactive());
        if(style::Fluid())fluid_look::Rim(context,circle,r,1,t.cx*.004f+t.cy*.002f,.6f);
        glyphs::Draw(context,i?"bluetooth":on?"wifi":"wifi-disconnected",on?material::OnInk():material::Text(),{t.cx,t.cy},22);
        const auto caption=!i?(on?Tr(L"연결됨",L"Connected",L"接続済み",L"已连接"):Tr(L"연결 안 됨",L"Not connected",L"未接続",L"未连接")):
            !readout.bluetoothKnown?Tr(L"확인 중",L"Checking",L"確認中",L"正在检查"):!readout.bluetoothPresent?Tr(L"사용할 수 없음",L"Unavailable",L"利用不可",L"不可用"):
            on?Tr(L"켜짐",L"On",L"オン",L"开启"):Tr(L"꺼짐",L"Off",L"オフ",L"关闭");
        const auto& actual=i?readout.bluetoothCaption:readout.wifiCaption; quick_look::Words(context,b,t.size,i?Tr(L"블루투스",L"Bluetooth",L"Bluetooth",L"蓝牙"):L"Wi-Fi",actual.empty()?std::wstring(caption):actual);
        hover(id,1);context->PopLayer();
    }
}

static inline void PaintHomeHeader(const Layout& layout, const Readout& readout, auto& fill, auto& text, auto& glyph, const float& width,
    const float& padding, auto& hover, float& alpha) {
    const auto close=layout.Area(Id::Close);
    const float font=width<220?22.f:quick_look::kClockSize;
    const float th=draw::TextHeight(readout.time,font,DWRITE_FONT_WEIGHT_SEMI_BOLD,300,60);
    const float dh=draw::TextHeight(readout.date,quick_look::kDateSize,DWRITE_FONT_WEIGHT_NORMAL,300,40);
    const float y=quick_look::HeaderStart(12,64,th,dh);
    text(readout.time,font,{padding,y,close.left-2,y+th},alpha,true);
    text(readout.date,quick_look::kDateSize,{padding,y+th,width-padding,y+th+dh},.73f*alpha);
    if(width>=305&&!readout.identity.empty()){
        glyph(readout.identityGlyph,close.left-101,32,14,alpha*.8f);
        text(readout.identity,12,{close.left-90,17,close.left-5,46},.76f*alpha,true);
    }
    fill({close.left+3,close.top+3,close.right-3,close.bottom-3},13,.08f*alpha);
    hover(Id::Close,alpha);glyph("close",Mid(close.left,close.right),Mid(close.top,close.bottom),12,.85f*alpha);
}

static inline void PaintHomeSections(ID2D1DeviceContext*& context, const Layout& layout, const Readout& readout, auto& fill, auto& text,
    auto& glyph, auto& section) {
    const float p=layout.pad,w=layout.w;
    const auto hover=[&](Id id,float a){
        if(readout.hovered!=id || id==Id::Level || id==Id::Brightness || id==Id::Mute)return;
        const auto b=layout.Area(id);
        fill({b.left+1,b.top+1,b.right-1,b.bottom-1},(b.bottom-b.top-2)*.5f,(readout.down==id?.15f:.085f)*a);
    };
    section(0,[&](float a){
        PaintHomeHeader(layout, readout, fill, text, glyph, w, p, hover, a);
    });
    section(1,[&](float a){
        PaintHomeSliders(context, layout, readout, fill, a);
    });
    section(2,[&](float a){
        PaintHomeConnections(context, layout, readout, hover, a);
    });
    section(3,[&](float a){
        if(layout.stackBottom<=layout.mediaTop+.01f)return;
        const Box player{p,layout.mediaTop,p+PlayerWidth(w),layout.stackBottom};
        context->PushAxisAlignedClip(player,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if(readout.drawPlayer)readout.drawPlayer(player,a);
        context->PopAxisAlignedClip();
    });
    section(4,[&](float a){
        PaintHomeNotices(context, layout, readout, text, glyph, w, p, hover, a);
    });
}

inline void Paint(ID2D1DeviceContext* c,const Layout& l,const Readout& d,float offset,float ink){
    const auto fg=[](float a){auto color=material::Text();color.a*=a;return color;};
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
    PaintHomeSections(c, l, d, fill, text, glyph, section);
}
}
