#include "dock/BarWidgets.h"
#include "dock/ReferenceLocalWidgets.h"
#include "activity/OrielActivities.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include "ui/GlassMenu.h"
#include "shell/DataStore.h"
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace otb {
namespace {
constexpr double pi = 3.141592653589793;
constexpr int presets[] = {15,25,50};
int pomodoroMode=0; // 0 focus, 1 short break, 2 long break; no background collection.
int pomoSeconds(int work){return 60*(pomodoroMode==1?5:pomodoroMode==2?15:work);}
template<class T> int reportedCode(const T& r){if constexpr(requires{r.code;})return r.code;return -1;}
std::wstring percent(double value){return std::to_wstring(int(std::lround(value)))+L"%";}
std::wstring degree(double value){return std::to_wstring(int(std::lround(value)))+L"°";}
std::wstring gib(double n){wchar_t t[48]{};swprintf(t,48,L"%.1f GiB",n);return t;}
std::wstring duration(double sec){int s=std::max(0,int(std::ceil(sec)));wchar_t t[32]{};swprintf(t,32,L"%d:%02d",s/60,s%60);return t;}
std::wstring date(const SYSTEMTIME& st,const wchar_t* fmt){
    wchar_t t[80]{};if(GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&st,fmt,t,80,nullptr))return t;return {};
}
// Fixed hierarchy: one plate, an identifying line, then only facts this source can actually provide.
struct Canvas {
    ID2D1DeviceContext* c; Com<ID2D1SolidColorBrush> b;
    D2D1_COLOR_F field,ink,muted,hair,accent; float width;
    Canvas(ID2D1DeviceContext* dc,float w):c(dc),width(w){
        constexpr bool light=false; // The reference companion stays ink-dark above either wallpaper theme.
        field=D2D1::ColorF(light?0xF6F7FA:0x191C22);
        ink=D2D1::ColorF(light?0x171B22:0xF4F5F7);
        muted=D2D1::ColorF(light?0x495363:0xAFB6C2);
        hair=D2D1::ColorF(light?0x151C28:0xD1DAE6,light?.13f:.14f);
        accent=D2D1::ColorF(light?0x1A65BF:0x8FBAF7);
        c->CreateSolidColorBrush(ink,b.Put());
    }
    void rect(float x,float y,float w,float h,float r,D2D1_COLOR_F col){
        if(!b||w<=0||h<=0)return;
        b->SetColor(col);c->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x,y,x+w,y+h),r,r),b.Get());
    }
    void line(float x,float y,float x2,float y2,D2D1_COLOR_F col,float thickness=1){
        if(!b)return;
        b->SetColor(col);c->DrawLine(D2D1::Point2F(x,y),D2D1::Point2F(x2,y2),b.Get(),thickness);
    }
    void text(const std::wstring& val,float x,float y,float x2,float y2,float size,D2D1_COLOR_F col,bool heavy=false,Align align=Align::Leading){
        if(val.empty()||x>=x2)return;
        draw::Label(c,val,size,heavy?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,align,D2D1::RectF(x,y,x2,y2),col,false);
    }
    void ring(float x,float y,float r,float value,D2D1_COLOR_F col){
        if(!b)return;
        b->SetColor(hair);c->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x,y),r,r),b.Get(),2.5f);
        int n=int(std::ceil(std::clamp(value,0.f,1.f)*64));
        for(int i=0;i<n;++i){double a=i*2*pi/64-pi/2,z=std::min((i+1)/64.,double(value))*2*pi-pi/2;
            line(x+r*float(std::cos(a)),y+r*float(std::sin(a)),x+r*float(std::cos(z)),y+r*float(std::sin(z)),col,2.5f);}
    }
    void head(const char* glyph,const std::wstring& name){
        glyphs::Draw(c,glyph,muted,D2D1::Point2F(24,22),14);
        text(name,40,10,width-42,34,12,ink,true);
    }
    void rule(float y){line(19,y,width-19,y,hair);}
    void meter(float x,float y,float w,double ratio,D2D1_COLOR_F col){
        rect(x,y,w,4,2,hair);rect(x,y,w*float(std::clamp(ratio,0.,1.)),4,2,col);
    }
};
}
bool BarWidgets::StudioPress(float x,float y){
    if(!studioCard || opened<0 || size_t(opened)>=pills.size())return false;
    if(studioSpring.Ink()<.36) return true;
    const auto& kind=pills[opened].kind;
    if(kind=="world"){
        if(probe)return true;
        static const wchar_t* const cities[][2]={{L"UTC",L"UTC"},{L"Korea Standard Time",L"서울"},{L"Tokyo Standard Time",L"도쿄"},
            {L"China Standard Time",L"베이징"},{L"AUS Eastern Standard Time",L"시드니"},{L"GMT Standard Time",L"런던"},
            {L"Romance Standard Time",L"파리"},{L"Eastern Standard Time",L"뉴욕"},{L"Pacific Standard Time",L"LA"}};
        preview=false;awaySince=0;std::vector<GlassMenuItem> entries;
        for(int i=0;i<int(std::size(cities));++i){
            auto text=loc::T(cities[i][1]); // Resolve only the selected zone, not all nine on the UI thread.
            if(zone==cities[i][0])text=L"✓  "+text;
            entries.push_back({i+1,text,nullptr,true});
        }
        POINT where{};GetCursorPos(&where);int index=glass_menu::Run(entries,where)-1;
        if(index>=0&&index<int(std::size(cities))){
            std::wstring selectedZone=cities[index][0];if(data::EditPreferences([&](Json& json){json.Set("BarWidgetZone",Json::Of(selectedZone));})){
                zone=selectedZone;zoneLabel=loc::T(cities[index][1]);
                if(reference_local::onWorldCityChanged)reference_local::onWorldCityChanged();
                RenderCard();Render();
            }
        }
        return true;
    }
    if(reference_local::Handles(kind)){
        if(y<35 && x>studioWidth-40){Fold();return true;}
        if(!probe){preview=false;reference_local::Press(kind,x,y,studioWidth,card.Handle());RenderCard();Render();}
        return true;
    }
    if(y<35){
        if(x>studioWidth-44 && kind!="focus" && kind!="media")PressCard();else Fold();
        return true;
    }
    if(kind=="focus"){
        activity::Item f;const bool exists=activity::oriel::CurrentCountdown(f);
        if(y>=180 && y<=222 && studioHeight>=222 && !exists){pomodoroMode=std::clamp(int((x-15)/((studioWidth-30)/3)),0,2);RenderCard();return true;}
        if(exists && y>=225 && y<=255 && !probe){activity::oriel::StopCountdown();RenderCard();Render();return true;}
        if(!exists && y>=98 && y<133){
            if(x>=18 && x<177){pomodoroMode=0;focusMinutes=presets[std::clamp(int((x-18)/53),0,2)];}
            RenderCard();return true;
        }
        if(y>=135 && y<178 && x>=15 && x<=studioWidth-15){
            if(!probe){
                if(exists && f.seconds>0)activity::oriel::Open(f);
                else{if(exists){activity::oriel::StopCountdown();pomodoroMode=pomodoroMode?0:1;}activity::oriel::StartCountdown(pomoSeconds(focusMinutes),pomodoroMode==0);}
            }
            preview=false;RenderCard();Render();
        }
        return true;
    }
    if(kind=="media"){if(y>=76)PressCard();return true;}
    // Information and charts do not turn into a giant accidental launch target.
    return true;
}
void BarWidgets::StudioContent(ID2D1DeviceContext* ctx,const std::string& kind){
    if(reference_local::Handles(kind)){reference_local::Draw(ctx,kind,studioWidth,studioHeight);return;}
    Canvas v(ctx,studioWidth);if(!v.b)return;
    const auto w=studioWidth,h=studioHeight;
    (void)h;
    const auto tr=[](const wchar_t* k){return loc::T(k);};
    auto hero=[&](const std::wstring& t,float y=36,float width=195){v.text(t,19,y,width,y+43,31,v.ink,true);};
    auto row=[&](std::wstring a,std::wstring b,float y){v.text(a,19,y,w*.50f,y+23,12.5f,v.muted);v.text(b,w*.42f,y,w-19,y+23,13,v.ink,true,Align::Trailing);};
    if(kind!="media" && kind!="focus" && kind!="world")glyphs::Draw(ctx,"chevron",v.muted,D2D1::Point2F(w-23,23),10);
    if(kind=="memory"){
        v.head("task-manager",L"메모리");hero(memoryTotalGb?percent(memory):L"—");v.text(L"사용 중",19,78,w-19,97,12,v.muted);
        if(memoryTotalGb){v.meter(19,107,w-38,memory/100,v.accent);row(L"사용 중",gib(memoryUsedGb),121);row(L"사용 가능",gib(std::max(0.,memoryTotalGb-memoryUsedGb)),146);row(L"전체 물리 메모리",gib(memoryTotalGb),169);}
    }else if(kind=="system"){
        v.head("task-manager",tr(L"시스템")); hero(cpuHistory.empty()?L"—":percent(cpu));
        v.text(L"CPU",19,76,125,95,12,v.muted);
        if(cpuHistory.size()>1){
            const float left=123,right=w-20,top=42,bottom=97;
            v.line(left,bottom,right,bottom,v.hair);
            for(size_t i=1;i<cpuHistory.size();++i){
                // Only the actual samples are plotted; the latest reading is always at the right.
                float x1=left+float(i-1)*(right-left)/float(cpuHistory.size()-1),x2=left+float(i)*(right-left)/float(cpuHistory.size()-1);
                v.line(x1,bottom-(bottom-top)*float(cpuHistory[i-1]/100),x2,bottom-(bottom-top)*float(cpuHistory[i]/100),v.accent,1.8f);
            }
        }
        v.rule(109);row(tr(L"메모리"),memoryTotalGb?gib(memoryUsedGb)+L" / "+gib(memoryTotalGb):L"—",123);
        if(memoryTotalGb){v.meter(19,155,w-38,memory/100,v.accent);v.text(percent(memory),19,160,w-19,183,11.5f,v.muted,false,Align::Trailing);}
    }else if(kind=="weather"){
        WeatherReport r;bool known=ReadForecast(r);const auto& place=studioPlace;
        v.head("internet",place.empty()?tr(L"날씨"):place);
        if(!known){const auto& issue=studioIssue;v.text(issue.empty()?tr(L"날씨를 읽는 중"):issue,19,42,w-19,88,14,v.muted);return;}
        hero(degree(r.temperature),35,109);v.text(r.summary,110,38,w-18,81,13,v.ink);
        if(r.rainKnown)v.text(tr(L"강수 확률")+L"  "+std::to_wstring(r.rainPercent)+L"%",110,69,w-19,89,11.5f,v.muted);
        if(!r.days.empty()){
            v.text(tr(L"일별 예보"),19,89,76,108,10.5f,v.muted,true);
            v.text(tr(L"강수"),76,89,107,108,10.5f,v.muted,false,Align::Trailing);
            v.text(tr(L"최저"),113,89,151,108,10.5f,v.muted,false,Align::Trailing);
            v.text(tr(L"최고"),230,89,w-19,108,10.5f,v.muted,false,Align::Trailing);
            v.rule(111);double low=r.days.front().low,high=r.days.front().high;
            for(const auto& day:r.days){low=std::min(low,day.low);high=std::max(high,day.high);}
            float y=120;for(const auto& day:r.days){
                int code=reportedCode(day);
                v.text(date(day.date,L"ddd"),19,y,54,y+23,12,v.ink,true);
                if(code>=0){
                    const float cx=61,cy=y+12;auto col=code<=1?D2D1::ColorF(0xEAC575):code>=51?D2D1::ColorF(0x7BB4F4):v.muted;
                    if(code<=1){v.b->SetColor(col);ctx->FillEllipse(D2D1::Ellipse({cx,cy},3.2f,3.2f),v.b.Get());for(int j=0;j<8;++j){double a=j*pi/4;v.line(cx+5*float(cos(a)),cy+5*float(sin(a)),cx+6.5f*float(cos(a)),cy+6.5f*float(sin(a)),col);}}
                    else {v.b->SetColor(col);ctx->FillEllipse(D2D1::Ellipse({cx-1,cy},4,3),v.b.Get());ctx->FillEllipse(D2D1::Ellipse({cx+2,cy-2},3.4f,3.4f),v.b.Get());if(code>=51)v.line(cx,cy+4,cx-2,cy+7,col);}
                }
                v.text(day.rain>=0?percent(day.rain):L"—",59,y,107,y+23,11.5f,v.muted,false,Align::Trailing);
                v.text(degree(day.low),113,y,151,y+23,12,v.muted,false,Align::Trailing);
                const double span=std::max(1.,high-low);float x=159+float((day.low-low)/span)*69,xx=159+float((day.high-low)/span)*69;
                v.rect(159,y+10,69,4,2,v.hair);v.rect(x,y+10,std::max(3.f,xx-x),4,2,v.accent);
                v.text(degree(day.high),231,y,w-19,y+23,12,v.ink,true,Align::Trailing);y+=27;
            }
        }
    }else if(kind=="world"){
        SYSTEMTIME st{};double diff=0;auto known=ReadWorld(st,diff);v.head("internet",zoneLabel);v.text(L"도시 변경 ›",w-94,9,w-18,35,11.5f,v.muted,false,Align::Trailing);if(!known){hero(L"—");return;}
        wchar_t time[24]{},off[48]{};swprintf(time,24,L"%d:%02d",st.wHour,st.wMinute);
        const int mins=int(std::round(std::abs(diff)*60));swprintf(off,48,L"%lc%02d:%02d",diff<0?L'−':L'+',mins/60,mins%60);
        v.text(time,19,198,w-19,228,21,v.ink,true,Align::Center);
        v.text(date(st,nullptr),19,231,w-19,255,13,v.muted,false,Align::Center);
        v.text(tr(L"로컬 시간 대비")+L"  "+off,19,256,w-19,282,12,v.muted,false,Align::Center);
        const float x=w/2,y=112,r=66;
        v.b->SetColor(D2D1::ColorF(0xEEEEEF));ctx->FillEllipse(D2D1::Ellipse({x,y},r+10,r+10),v.b.Get());for(int i=0;i<12;++i){double a=i*pi/6;
            float co=float(std::cos(a)),si=float(std::sin(a));v.line(x+(r-3)*co,y+(r-3)*si,x+r*co,y+r*si,i%3?D2D1::ColorF(0xB1B1B4):D2D1::ColorF(0x323235),i%3?2.3f:4.f);}
        auto hand=[&](double t,float length,float thick,D2D1_COLOR_F col){double a=t*2*pi-pi/2;v.line(x,y,x+length*float(std::cos(a)),y+length*float(std::sin(a)),col,thick);};
        hand((st.wHour%12+st.wMinute/60.)/12.,30,7,D2D1::ColorF(0x171719));hand(st.wMinute/60.,52,4.5f,D2D1::ColorF(0x56AAC5));
        v.b->SetColor(D2D1::ColorF(0x55ABC8));ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x,y),4,4),v.b.Get());
    }else if(kind=="focus"){
        activity::Item f;bool active=activity::oriel::CurrentCountdown(f);
        v.head("focus",active&&f.seconds<=0?L"세션 완료":pomodoroMode==1?L"짧은 휴식":pomodoroMode==2?L"긴 휴식":L"포모도로");
        hero(duration(active?f.seconds:pomoSeconds(focusMinutes)),39);
        double fraction=active&&f.total>0?std::clamp(1.-f.seconds/f.total,0.,1.):0.;
        if(active){
            v.ring(w-46,64,23,float(fraction),v.accent);
            v.text(percent(fraction*100),w-68,50,w-24,79,10.5f,v.ink,true,Align::Center);
        }
        if(!active){for(int i=0;i<3;++i){
            float x=18+53*i;bool selected=presets[i]==focusMinutes;
            v.text(std::to_wstring(presets[i])+tr(L"분"),x,97,x+47,129,13,selected?v.ink:v.muted,selected,Align::Center);
            if(selected)v.rect(x+11,125,25,2,1,v.accent);
        }}else v.text(f.running?tr(L"진행 중"):tr(L"일시정지"),19,99,w-19,126,13,v.muted);
        v.rule(135);glyphs::Draw(ctx,active&&f.running?"pause":"play",v.ink,D2D1::Point2F(28,155),13);
        v.text(active?(f.seconds<=0?(pomodoroMode?L"집중 시작":L"휴식 시작"):(f.running?tr(L"일시정지"):tr(L"재개"))):tr(L"시작"),46,139,w-19,171,14,v.ink,true);
        if(h>=222){
            v.rule(177);const wchar_t* names[]={L"집중",L"짧은 휴식",L"긴 휴식"};for(int i=0;i<3;++i){
                float l=15+i*(w-30)/3;v.text(names[i],l,182,l+(w-30)/3,217,12,pomodoroMode==i?v.accent:v.muted,pomodoroMode==i,Align::Center);}
            if(active)v.text(L"세션 종료",19,224,w-19,252,12,v.muted,false,Align::Trailing);
        }
    }else if(kind=="media"){
        const auto& m=Media(); v.head("play",tr(L"미디어"));if(!m.active){v.text(tr(L"재생 중인 미디어 없음"),19,48,w-19,91,16,v.muted);return;}
        float x=19;Com<ID2D1Bitmap> art;if(m.cover)ctx->CreateBitmapFromWicBitmap(m.cover.Get(),nullptr,art.Put());
        if(art){draw::Cover(ctx,art.Get(),D2D1::RectF(19,42,75,98),9);x=88;}
        v.text(m.title,x,41,w-19,68,17,v.ink,true);v.text(m.artist,x,69,w-44,93,12,v.muted);
        if(m.canPlay)glyphs::Draw(ctx,m.playing?"pause":"play",v.ink,D2D1::Point2F(w-28,93),15);
        if(m.duration>0)v.meter(19,110,w-38,m.Current()/m.duration,v.accent);
    }else if(kind=="battery"||kind=="storage"){
        bool disk=kind=="storage",valid=disk?diskTotal!=0:battery>=0;double n=disk?(diskTotal?100.*(diskTotal-diskFree)/diskTotal:0.):battery;
        v.head(disk?"folder":"battery-plain",disk?tr(L"시스템 드라이브"):tr(L"배터리"));hero(valid?percent(n):L"—");
        if(!valid)return;
        v.meter(19,91,w-38,n/100,v.accent);
        if(disk)row(tr(L"사용 가능한 공간"),gib(diskFree/1073741824.),105);
        else if(charging)v.text(tr(L"전원 연결됨"),19,105,w-19,130,13,v.muted);
        else if(batteryMinutes>0)row(tr(L"남은 시간"),std::to_wstring(batteryMinutes)+tr(L"분"),105);
    }else{
        const auto minutes=GetTickCount64()/60000; v.head("timer",tr(L"시스템 가동 시간"));
        hero(std::to_wstring(minutes/60)+L"h  "+std::to_wstring(minutes%60)+L"m",39,w-20);
        FILETIME now{};GetSystemTimeAsFileTime(&now);ULARGE_INTEGER n{};n.LowPart=now.dwLowDateTime;n.HighPart=now.dwHighDateTime;
        n.QuadPart-=GetTickCount64()*10000ull;FILETIME boot{n.LowPart,n.HighPart},local{};SYSTEMTIME st{};
        if(FileTimeToLocalFileTime(&boot,&local)&&FileTimeToSystemTime(&local,&st)){v.rule(92);wchar_t t[20]{};swprintf(t,20,L"%02d:%02d",st.wHour,st.wMinute);row(tr(L"부팅 시각"),date(st,L"MMM d")+L"  "+t,103);}
    }
}
} // namespace otb
