#include "dock/TopBar.h"
#include "gfx/Colours.h"
#include <algorithm>
#include "dock/CompanionAppearance.h"
#include "dock/CompanionHomeContent.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "shell/DataStore.h"
#include "ui/LiveActivityView.h"
#include "ui/Style.h"

namespace otb {
namespace {
constexpr int sourceAction=20,clockAction=60,recordStop=2;
}
void TopBar::ReloadHomePlayerMode(){
    const bool next=Json::ReadFile(LegacyDataFolder()+L"\\settings.json")["NowBarLargeCover"].Bool(false);
    if(next==homeLargeCover)return;
    homeLargeCover=next;
    if(HomeInMotion()){
        if(referencePlayer.Seeking()){referencePlayer.CancelSeek();referenceDownId=0;if(GetCapture()==glance->Handle())ReleaseCapture();}
        SyncHomeStack(style::Animations());DrawReferenceHome();
    }
}
void TopBar::SyncSourceOrder(bool& animate) {
    // The expanded Home adopts the chosen compact order at its next opening. An
    // in-flight resize keeps its own slots rather than snapping a departing card.
    if(!animate && (!sourceOrder.manual.empty()||!sourceOrder.playing.empty())){
        auto rank=[&](const auto& card){return std::find(sourceOrder.shown.begin(),sourceOrder.shown.end(),card.row.key);};
        std::stable_sort(homeStack.cards.begin(),homeStack.cards.end(),[&](const auto& a,const auto& b){return rank(a)<rank(b);});
    }
    if(!homeStack.Moving()){
        FrameClock::Instance().Stop(&homeStack);
        if(!media.active)homeLastMedia={};
        return;
    }
    if(FrameClock::Instance().Running(&homeStack))return;
    FrameClock::Instance().Run(&homeStack,[this](double dt){
        if(concealed||referenceHome.goal<=0||!style::companionBar)return false;
        homeStack.Step(companion_motion::UpperDelta(dt, style::Pace()));
        if(!media.active&&std::none_of(homeStack.cards.begin(),homeStack.cards.end(),[](const auto& c){return c.media;}))
            homeLastMedia={};
        DrawReferenceHome();
        return homeStack.Moving();
    });
}

void TopBar::SyncHomeStack(bool animate) {
    const bool trackChanged=homeLastMedia.active&&(!media.active || media.appId!=homeLastMedia.appId ||
                            media.title!=homeLastMedia.title || media.artist!=homeLastMedia.artist);
    if(trackChanged){
        using Id=companion_home::Id;
        const auto pressed=Id(referenceDownId);
        if(referencePlayer.Seeking()||pressed==Id::Art||pressed==Id::Previous||pressed==Id::Play||pressed==Id::Next||
           pressed==Id::Seek||pressed==Id::Shuffle||pressed==Id::Repeat||pressed==Id::Sound){
            referencePlayer.CancelSeek();
            referenceDownId=0;
            if(GetCapture()==glance->Handle())ReleaseCapture();
        }
    }
    referenceHasMedia=media.active;
    if(media.active)homeLastMedia=media;
    referenceLimit=companion_home::HomeWidth(referenceNormalWidth,referenceMonitorWidth,homeLargeCover&&media.active&&bool(media.cover));
    const float inner=std::max(1.f,companion_home::PlayerWidth(referenceLimit));
    const float scale=std::min(1.f,inner/270.f);
    MONITORINFO mi{sizeof(mi)};
    float room=now_player::controls+288;
    if(homeLargeCover && media.cover && GetMonitorInfoW(MonitorFromWindow(glance->Handle(),MONITOR_DEFAULTTONEAREST),&mi))
        room=((mi.rcWork.bottom-referenceY)/glance->Scale()-90)/scale;
    const float edge=now_player::Poster(homeLargeCover,bool(media.cover),inner/scale,std::min(room,now_player::controls+(referenceLimit>=610?225.f:166.f)));
    homeStack.Sync(glanceRows,activities,animate,edge,scale);
    const bool loading = std::any_of(homeStack.cards.begin(), homeStack.cards.end(), [](const auto& card) {
        return card.source && live_view::LoadingBar(*card.source);
    });
    if (loading) frame_timer::Start(glance->Handle(), kHomeLoading);
    else frame_timer::Stop(glance->Handle(), kHomeLoading);
    return SyncSourceOrder(animate);
}
void TopBar::DrawStackItem(ID2D1DeviceContext*& context, auto& card, D2D1_RECT_F& local, auto& spot) {
    if(card.source){
        const auto& item=*card.source;
        companion_look::Solid(context,local,24,live_view::Background(item));
        if(item.kind==activity::Kind::Timer||item.kind==activity::Kind::Stopwatch)
            live_view::ClockCard(context,item,local,1,[&](const auto& r,activity::Control act){spot(r,clockAction+int(act));});
        else if(activity::Live(item.kind))
            live_view::SourceCard(context,item,local,[&](const auto& r,live_view::Action act){spot(r,sourceAction+int(act));});
        else {
            const auto ink=live_view::Ink(item);
            live_view::Icon(context,item,{16,18,48,50});
            draw::Label(context,live_view::Title(item)+L"  "+activity::Text(item),15,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,{58,14,local.right-15,62},ink,false);
            if(item.kind==activity::Kind::Recording){
                const D2D1_RECT_F action{16,local.bottom-48,local.right-16,local.bottom-10};
                draw::Label(context,loc::T(L"\uB179\uD654 \uC911\uC9C0"),13,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Center,action,ink,false);
                spot(action,recordStop);
            }
        }
    } else {
        // Power/audio advisories and private codes/notices are safe, read-only rows.
        // Never pass the original notification payload to ExternalCard on Home.
        companion_look::Solid(context,local,22,D2D1::ColorF(colour::kActivityCard));
        glyphs::Draw(context,card.row.glyph.c_str(),D2D1::ColorF(colour::kStackGlyph),{34,local.bottom*.5f},24);
        draw::Label(context,card.row.title,15,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,{60,8,local.right-14,local.bottom*.55f},D2D1::ColorF(colour::kWhite),false);
        draw::Label(context,card.row.detail,12,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{60,local.bottom*.51f,local.right-14,local.bottom-6},D2D1::ColorF(colour::kStackMuted),false);
    }
}

void TopBar::DrawHomeStack(ID2D1DeviceContext* c,D2D1_RECT_F area,float opacity,
                            const std::function<void(D2D1_RECT_F,float,bool,float)>& player) {
    float y=area.top;
    for(const auto& card:homeStack.cards){
        const float t=std::clamp(card.show.value,0.f,1.f);
        const auto extent=(card.body+8)*t;
        const float start=y;
        y+=extent;
        if(t<=.005f || y<referenceScroll || start>referenceScroll+referenceHeight)continue;
        D2D1_RECT_F box={area.left,start,area.right,start+card.body};
        // Clip each expanding slot individually to keep neighboring controls visually separate.
        c->PushAxisAlignedClip({box.left,start,box.right,start+card.body*t},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const bool interactive=card.show.to==1 && t>.96f && referenceHome.goal>0;
        if(card.media){
            const float scale=std::min(1.f,(box.right-box.left)/270.f);
            const float small=now_player::compact*scale,big=now_player::Body(card.fullPoster)*scale;
            const float mix=big>small+.5f?std::clamp((card.body-small)/(big-small),0.f,1.f):0.f;
            const bool keys=interactive&&media.active&&!card.size.Moving();
            auto draw=[&](float body,float alpha,float edge){auto frame=box;frame.bottom=frame.top+body;if(alpha>.002f)player(frame,opacity*t*alpha,keys,edge);};
            draw(small,1-mix,0);draw(big,mix,card.fullPoster);
            c->PopAxisAlignedClip();continue;
        }
        // Source presenters use DIP-local controls. Preserve their minimum legible layout
        // at narrow widths and put registered hit areas through exactly the same transform.
        D2D1_MATRIX_3X2_F previous;c->GetTransform(&previous);
        float width=area.right-area.left;
        if(width<=0){c->PopAxisAlignedClip();continue;}
        float scale=std::min(1.f,width/270.f);
        D2D1_RECT_F local{0,0,width/scale,card.body/scale};
        c->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(box.left,box.top)*previous);
        auto layer=D2D1::LayerParameters1(local);
        layer.opacity=opacity*t;
        c->PushLayer(layer,nullptr);
        auto spot=[&](const D2D1_RECT_F& r,int code){
            if(interactive)homeActivitySpots.push_back({card.row.key,code,{box.left+r.left*scale,box.top+r.top*scale,box.left+r.right*scale,box.top+r.bottom*scale}});
        };
        DrawStackItem(c, card, local, spot);
        c->PopLayer();c->SetTransform(previous);c->PopAxisAlignedClip();
    }
}
void TopBar::InvokeHomeActivity(const std::wstring& key,int code){
    const auto it=std::find_if(activities.begin(),activities.end(),[&](const auto& a){return activity::Key(a)==key;});
    if(it==activities.end()||it->kind==activity::Kind::LoginCode||it->notice)return;
    auto item=*it;
    if(code>=clockAction)activity::ControlItem(item,activity::Control(code-clockAction));
    else if(code>=sourceAction)live_view::Invoke(item,live_view::Action(code-sourceAction));
    else if(code==recordStop&&item.kind==activity::Kind::Recording)activity::StopRecording();
}
}
