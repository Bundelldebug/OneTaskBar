// Included once by ReferenceAiWidgets.cpp. Render in the widget's local box; do not change any host layout.
#include "ui/Draw.h"
#include "ui/Loc.h"
#include "ui/Glyphs.h"
#include <cwchar>
#include <string_view>
namespace otb::reference_ai {
namespace {
using Color=D2D1_COLOR_F;
Color Tint(unsigned int x,float a=1) {return D2D1::ColorF(x,a);}
const Color fg=Tint(0xF3F5FB), sub=Tint(0xA8AEBA), dim=Tint(0x727B8A), rail=Tint(0x343944);
const Color weekly=Tint(0x669DFF), rolling=Tint(0x97D1FF), violet=Tint(0xAA94F5);
constexpr double pi=3.14159265358979323846;
std::wstring Local(const wchar_t* ko,const wchar_t* en,const wchar_t* ja,const wchar_t* zh){return loc::Say(ko,en,ja,zh);}
std::wstring Percent(double n){
    if(n<0)return L"—";
    wchar_t t[32]{};
    if(n>0 && n<1)std::swprintf(t,32,L"%.1f%%",n);
    else std::swprintf(t,32,L"%.0f%%",n);
    return t;
}
double Left(const Window& w) {return w.used<0?-1:100-w.used;}
std::wstring Wait(const Window& w,std::int64_t now){
    if(w.used<0 || w.reset<=now)return L"";
    auto mins=(w.reset-now+59)/60;
    if(mins>=1440)return std::to_wstring(mins/1440)+L"d "+std::to_wstring(mins%1440/60)+L"h";
    if(mins>=60)return std::to_wstring(mins/60)+L"h "+std::to_wstring(mins%60)+L"m";
    return std::to_wstring(mins)+L"m";
}
std::wstring Qty(std::int64_t n){
    if(n<0)return L"—";
    if(n<1000)return std::to_wstring(n);
    wchar_t t[40]{};
    for(auto [div,sym]:{std::pair<double,const wchar_t*>{1e12,L"T"},{1e9,L"B"},{1e6,L"M"},{1e3,L"K"}}){
        if(n>=div){std::swprintf(t,40,L"%.1f%ls",n/div,sym);return t;}
    }
    return L"—";
}
std::wstring Money(const Service& s) {
    if(s.balance<0 || s.currency.empty())return L"—";
    wchar_t t[40]{};
    std::swprintf(t,40,L"%.2f",s.balance);
    return s.currency+L" "+t;
}
struct Canvas {
    ID2D1DeviceContext* c;
    Com<ID2D1SolidColorBrush> b;
    Canvas(ID2D1DeviceContext* context):c(context) {if(c)c->CreateSolidColorBrush(fg,b.Put());}
    void rect(float x,float y,float w,float h,float radius,Color col){
        if(!b || w<=0 || h<=0)return;
        b->SetColor(col);
        c->FillRoundedRectangle(D2D1::RoundedRect({x,y,x+w,y+h},radius,radius),b.Get());
    }
    void line(float x1,float y1,float x2,float y2,Color col,float width=1){
        b->SetColor(col); c->DrawLine({x1,y1},{x2,y2},b.Get(),width);
    }
    void text(const std::wstring& s,float x1,float y1,float x2,float y2,float size,Color col,bool bold=false,Align a=Align::Leading) {
        if(!s.empty() && x2>x1 && y2>y1)
            draw::Label(c,s,size,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,a,{x1,y1,x2,y2},col,false);
    }
    void arc(float x,float y,float r,double proportion,Color col,float stroke,Color track=rail){
        if (r<=0)return;
        b->SetColor(track);c->DrawEllipse(D2D1::Ellipse({x,y},r,r),b.Get(),stroke);
        if(proportion<=0)return;
        b->SetColor(col);
        if(proportion>=1){c->DrawEllipse(D2D1::Ellipse({x,y},r,r),b.Get(),stroke);return;}
        // Device-independent geometry, one draw rather than dozens of tiny draw calls per ring/frame.
        Com<ID2D1Factory> factory;
        c->GetFactory(factory.Put());
        Com<ID2D1PathGeometry> path;Com<ID2D1GeometrySink> sink;
        if(!factory || FAILED(factory->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put())))return;
        const auto rad=proportion*2*pi;
        auto end=D2D1::Point2F(x+float(std::sin(rad))*r,y-float(std::cos(rad))*r);
        sink->BeginFigure({x,y-r},D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(end,{r,r},0,D2D1_SWEEP_DIRECTION_CLOCKWISE,proportion>.5?D2D1_ARC_SIZE_LARGE:D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if(SUCCEEDED(sink->Close()))c->DrawGeometry(path.Get(),b.Get(),stroke);
        c->FillEllipse(D2D1::Ellipse({x,y-r},stroke/2,stroke/2),b.Get());
        c->FillEllipse(D2D1::Ellipse(end,stroke/2,stroke/2),b.Get());
    }
    void logo(const std::string& which,float x,float y,float size,Color ink){
        if(which=="claude"){
            for(int i=0;i<12;++i){
                double a=i*2*pi/12+.13;
                float rr=size*(i%3==0?.5f:i%3==1?.39f:.46f);
                line(x+float(std::cos(a))*.09f*size,y+float(std::sin(a))*.09f*size,x+float(std::cos(a))*rr,y+float(std::sin(a))*rr,
                     Tint(0xDB9376,ink.a),std::max(1.15f,size*(i%3==0?.115f:.085f)));
            }
        }else if(which=="codex"){
            rect(x-size/2,y-size/2,size,size,size*.28f,Tint(0x3884D4,ink.a));
            line(x-size*.25f,y-size*.18f,x-size*.06f,y,Tint(0xFFFFFF,ink.a),size*.085f);
            line(x-size*.06f,y,x-size*.25f,y+size*.18f,Tint(0xFFFFFF,ink.a),size*.085f);
            line(x+size*.015f,y+size*.18f,x+size*.25f,y+size*.18f,Tint(0xFFFFFF,ink.a),size*.09f);
        }else{
            arc(x-size*.14f,y,size*.28f,1,Tint(0x93BDFF,ink.a),1.8f);
            arc(x+size*.14f,y,size*.28f,.77,Tint(0xBBA4F7,ink.a),1.8f);
        }
    }
    void dual(const Service& s,float x,float y,float radius){
        arc(x,y,radius,Left(s.week)/100,weekly,std::max(2.5f,radius*.115f));
        arc(x,y,radius*.78f,Left(s.session)/100,rolling,std::max(2.f,radius*.083f));
        text(Percent(Left(s.week)),x-radius*.69f,y-radius*.44f,x+radius*.69f,y+radius*.15f,
             radius*.42f,fg,true,Align::Center);
        text(Local(L"주간 잔여",L"week left",L"週間残り",L"周剩余"),x-radius*.75f,y+radius*.09f,x+radius*.75f,y+radius*.44f,
             std::max(7.f,radius*.205f),sub,false,Align::Center);
    }
};
struct RestoreTransform {
    ID2D1DeviceContext* c;D2D1_MATRIX_3X2_F saved;
    RestoreTransform(ID2D1DeviceContext* context):c(context){c->GetTransform(&saved);}
    ~RestoreTransform(){c->SetTransform(saved);}
};
std::wstring Label(const std::string& id){return id=="codex"?L"Codex":id=="claude"?L"Claude":L"AI";}
std::wstring LocalOnly(){return Local(L"로컬 데이터 연결",L"Connect Claude Code",L"ローカルデータを接続",L"连接本地数据");}
void Recency(Canvas& v,const Data& data,const Service& s,float x,float y,float w){
    if(data.sample){v.text(L"SAMPLE",x,y,x+w,y+16,9,dim,true,Align::Trailing);return;}
    if(!s.observed){v.text(LocalOnly(),x,y,x+w,y+16,10,rolling,false,Align::Trailing);return;}
    const auto age=(std::max)(std::int64_t(0),data.now-s.observed);
    std::wstring txt;
    if(s.stale)txt=Local(L"이전 수치",L"Stale snapshot",L"古いデータ",L"旧快照")+L" · ";
    txt+=age<60?Local(L"방금",L"Just now",L"たった今",L"刚刚"):std::to_wstring(age/60)+Local(L"분 전",L"m ago",L"分前",L"分钟前");
    v.text(txt,x,y,x+w,y+16,10,s.stale?Tint(0xE8BA8B):dim,false,Align::Trailing);
}
void ServiceBlock(Canvas& v,const Service& s,float w,float y,std::int64_t now,float radius){
    v.dual(s,24+radius,y+radius,radius);
    const float left=45+radius*2;
    const std::wstring names[]={Local(L"주간 잔여",L"Week left",L"週間残り",L"本周剩余"),Local(L"세션 잔여",L"Session left",L"セッション残り",L"本轮剩余")};
    const Window ranges[]={s.week,s.session};
    for(int i=0;i<2;i++){
        float yy=y+(i?radius+2:0);
        v.rect(left,yy+9,4,4,2,i?rolling:weekly);
        v.text(names[i],left+10,yy,w-72,yy+20,12,sub);
        v.text(Percent(Left(ranges[i])),w-78,yy,w-18,yy+20,14,fg,true,Align::Trailing);
        auto wait=Wait(ranges[i],now);
        if(!wait.empty())v.text(Local(L"재설정 ",L"Resets in ",L"リセット ",L"重置 ")+wait,left+10,yy+18,w-18,yy+32,10,dim,false,Align::Trailing);
    }
}
std::wstring Forecast(const Service& s,std::int64_t now){
    if(s.stale || s.week.used<0 || s.week.reset<=now)return {};
    const double days=double(s.week.reset-now)/86400.;
    // Only full measured days from this same weekly window contribute (today is always incomplete).
    const int available=std::clamp(int(std::floor(7.-days))-1,0,6);
    double sum=0;int valid=0;
    for(int i=6-available;i<6;i++)if(s.daily[i]>=0){sum+=s.daily[i];++valid;}
    if(valid<3 || sum<=0)return {};
    const double headroom=100-s.week.used-days*sum/valid;
    if(headroom<0)return Local(L"현재 속도라면 재설정 전에 한도 도달 예상",L"At this pace, usage may reach the limit before reset",
                                L"現在のペースではリセット前に上限の見込み",L"按当前速度，重置前可能达到上限");
    return Local(L"현재 속도로 재설정 시 약 ",L"At reset, roughly ",L"このペースならリセット時 約",L"按当前速度，重置时约剩余 ")+Percent(headroom)+
           Local(L" 잔여 예상",L" may remain",L" 残る見込み",L"");
}
void ClaudeHistory(Canvas& v,const Data& data,float w,float top,float bottom){
    const auto& s=data.claude;
    v.text(Local(L"최근 7일",L"LAST 7 DAYS",L"直近7日",L"最近7天"),18,top,w-17,top+17,10,sub,true);
    const float base=bottom-33,roof=top+24,step=(w-36)/7;
    const double max=std::max(10.,std::ceil(*std::max_element(s.daily.begin(),s.daily.end())/10.)*10.);
    std::time_t t=std::time_t(data.now);
    std::tm tm{};localtime_s(&tm,&t);
    const auto daynames=Local(L"일월화수목금토",L"SMTWTFS",L"日月火水木金土",L"日一二三四五六");
    for(int i=0;i<7;i++){
        float center=18+(i+.5f)*step,thick=step*.36f,room=std::max(1.f,base-roof);
        v.rect(center-thick/2,roof,thick,room,thick*.42f,Tint(0x2B313C));
        if(s.daily[i]>=0){
            const float used=std::clamp(float(s.daily[i]/max),0.f,1.f)*room;
            v.rect(center-thick/2,base-used,thick,used,thick*.42f,weekly);
        }else v.line(center-2,base-3,center+2,base-3,dim);
        v.text(daynames.substr((tm.tm_wday+1+i)%7,1),center-12,base+2,center+12,base+15,9,dim,false,Align::Center);
    }
    auto line=Forecast(s,data.now);
    if(line.empty())line=s.observed?Local(L"관측된 일별 사용량 · 누락값은 —",L"Measured daily usage · gaps are unknown",L"実測した日別使用量 · 欠測は —",L"实测每日用量 · 缺失为 —"):LocalOnly();
    v.text(line,18,bottom-17,w-18,bottom,10,sub);
}
void TokenTiles(Canvas& v,const Today& t,float w,float y,float bottom){
    v.text(Local(L"오늘",L"TODAY",L"今日",L"今天"),18,y,w/2,y+17,10,sub,true);
    v.text(Qty(t.sessions)+Local(L"개 세션",L" sessions",L" セッション",L" 个会话"),w/2,y,w-18,y+17,10,sub,false,Align::Trailing);
    const std::int64_t nums[]={t.input<0 || t.output<0?-1:t.input+t.output,t.input,t.cached,t.output};
    const std::wstring names[]={Local(L"전체 토큰",L"Total tokens",L"総トークン",L"总 token"),Local(L"입력",L"Input",L"入力",L"输入"),
        Local(L"캐시 입력",L"Cached input",L"キャッシュ",L"缓存输入"),Local(L"출력",L"Output",L"出力",L"输出")};
    const float slot=(w-42)/2, gap=5, hh=(bottom-y-39-gap)/2;
    for(int i=0;i<4;i++){
        float x=18+(i%2)*(slot+6), yy=y+20+(i/2)*(hh+gap);
        v.rect(x,yy,slot,hh,7,Tint(0x232834));
        v.text(names[i],x+8,yy+2,x+slot-7,yy+hh-1,10,sub);
        v.text(Qty(nums[i]),x+slot*.45f,yy+2,x+slot-8,yy+hh-1,14,fg,true,Align::Trailing);
    }
    float x=19,yb=bottom-9,span=w-38;
    v.rect(x,yb,span,4,2,rail);
    if(nums[0]>0 && t.cached>=0){
        const double den=double(nums[0]);
        const std::int64_t parts[]={t.input-t.cached,t.cached,t.output};
        const Color cols[]={weekly,violet,rolling};
        for(int i=0;i<3;i++){
            float dx=float(parts[i]/den)*span;
            if(dx>.1f)v.rect(x,yb,dx,4,1,cols[i]);
            x+=dx;
        }
    }
}
}
float CompactWidth(const std::string& id){return id=="ai_limits"?162.f:176.f;}
float Height(const std::string& id){return id=="codex"?270.f:id=="claude"?244.f:274.f;}
std::wstring CompactText(const Data& d,const std::string& id){
    if(id=="ai_limits")return L"AI  "+Percent(Left(d.claude.session))+L" / "+Percent(Left(d.codex.session));
    const auto& s=id=="claude"?d.claude:d.codex;
    return Label(id)+L"  "+Percent(Left(s.session));
}
void DrawCompact(ID2D1DeviceContext* c,const Data& d,const std::string& id,D2D1_RECT_F r,D2D1_COLOR_F ink){
    if(!c || !Handles(id) || r.right<=r.left || r.bottom<=r.top)return;
    Canvas v(c);if(!v.b)return;
    c->PushAxisAlignedClip(r,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const float w=r.right-r.left,h=r.bottom-r.top,cy=(r.top+r.bottom)/2;
    float x=r.left+6;
    if(id=="ai_limits"){
        for(const auto* key:{"claude","codex"}){
            const auto& s=std::string_view(key)=="claude"?d.claude:d.codex;
            v.logo(key,x+8,cy,std::min(17.f,h*.57f),ink);
            v.text(Percent(Left(s.session)),x+20,r.top,x+w*.48f-2,r.bottom,12.5f,ink,true);
            x+=w*.48f;
        }
    }else{
        const auto& s=id=="claude"?d.claude:d.codex;
        v.logo(id,x+8,cy,std::min(18.f,h*.61f),ink);
        auto session=Percent(Left(s.session));
        v.text(session,x+21,r.top,x+59,r.bottom,13,ink,true);
        auto weaker=ink;weaker.a*=.64f;
        std::wstring reset=s.stale?Local(L"이전",L"Stale",L"旧",L"旧"):Wait(s.session,d.now);
        if(!s.observed)reset=Local(L"연결",L"Set up",L"設定",L"设置");
        if(w>=122)v.text(reset,x+61,r.top,r.right-49,r.bottom,10.5f,weaker);
        if(w>=94){
            v.arc(r.right-42,cy,4.6f,Left(s.week)/100,weekly,1.7f,weaker);
            v.text(Percent(Left(s.week)),r.right-33,r.top,r.right-4,r.bottom,10.5f,weaker,false,Align::Trailing);
        }
    }
    c->PopAxisAlignedClip();
}
void DrawCard(ID2D1DeviceContext* c,const Data& data,const std::string& id,D2D1_RECT_F r){
    if(!c || !Handles(id) || r.right<=r.left || r.bottom<=r.top)return;
    Canvas v(c);if(!v.b)return;
    RestoreTransform guard(c);
    c->PushAxisAlignedClip(r,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    constexpr float w=288;
    const float h=Height(id), sx=(r.right-r.left)/w,sy=(r.bottom-r.top)/h;
    c->SetTransform(D2D1::Matrix3x2F::Scale(sx,sy)*D2D1::Matrix3x2F::Translation(r.left,r.top)*guard.saved);
    // Dark, softly tinted top with no added borders.
    D2D1_GRADIENT_STOP stops[]={{0,Tint(id=="claude"?0x282128:0x1D2535)},{.48f,Tint(0x161920)},{1,Tint(0x14171C)}};
    Com<ID2D1GradientStopCollection> ramp;
    Com<ID2D1LinearGradientBrush> brush;
    if(SUCCEEDED(c->CreateGradientStopCollection(stops,3,ramp.Put())) &&
       SUCCEEDED(c->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,0},{0,h}),ramp.Get(),brush.Put())))
        c->FillRoundedRectangle(D2D1::RoundedRect({0,0,w,h},20,20),brush.Get());
    else v.rect(0,0,w,h,20,Tint(0x171A21));
    const bool aggregate=id=="ai_limits";
    auto header=aggregate?Local(L"AI 사용 한도",L"AI LIMITS",L"AI 利用上限",L"AI 限额"):
        Label(id)+L" · "+Local(L"사용량",L"USAGE",L"使用量",L"用量");
    v.text(header,18,8,w-117,27,10,sub,true);
    if(!aggregate){
        const auto& s=id=="claude"?data.claude:data.codex;
        Recency(v,data,s,w-134,10,116);
        v.logo(id,27,45,18,fg);
        v.text(Label(id),43,31,116,59,17,fg,true);
        if(!s.plan.empty()){
            const auto bw=std::min(96.f,draw::TextWidth(s.plan,10,DWRITE_FONT_WEIGHT_SEMI_BOLD)+15);
            v.rect(102,37,bw,17,8,Tint(0x333944));v.text(s.plan,103,36,101+bw,54,10,sub,true,Align::Center);
        }
        ServiceBlock(v,s,w,66,data.now,30);
        v.line(18,138,w-18,138,rail);
        if(id=="codex")TokenTiles(v,s.today,w,146,h-11);else ClaudeHistory(v,data,w,146,h-8);
    }else{
        if(data.sample)v.text(L"SAMPLE",w-94,8,w-18,26,9,dim,true,Align::Trailing);
        if(!data.sample && !data.codex.observed && !data.claude.observed && data.deepseek.balance<0)
            v.text(LocalOnly(),w-141,8,w-18,26,10,rolling,false,Align::Trailing);
        for(int i=0;i<2;++i){
            auto key=i?"codex":"claude";const auto& s=i?data.codex:data.claude;
            const float y=36+i*100;
            v.logo(key,25,y+10,16,fg);v.text(Label(key),39,y-1,153,y+22,15,fg,true);
            Recency(v,data,s,145,y+2,w-162);
            ServiceBlock(v,s,w,y+29,data.now,27);
            if(!i)v.line(18,y+92,w-18,y+92,rail);
        }
        v.line(18,h-44,w-18,h-44,rail);
        if(data.deepseek.balance>=0){
            v.text(L"DeepSeek",18,h-37,117,h-13,13,fg,true);
            if(data.deepseek.stale)v.text(Local(L"이전 수치",L"Stale",L"旧",L"旧"),117,h-35,175,h-12,10,dim);
            v.text(Money(data.deepseek),145,h-37,w-18,h-13,14,fg,true,Align::Trailing);
        }else v.text(Local(L"연결된 잔액 데이터 없음",L"No balance source connected",L"残高データ未接続",L"未连接余额来源"),
                    18,h-38,w-18,h-12,11,dim);
    }
    c->PopAxisAlignedClip();
}
} // namespace otb::reference_ai
