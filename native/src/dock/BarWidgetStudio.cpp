#include "dock/BarWidgets.h"
#include "dock/ReferenceLocalWidgets.h"
#include "activity/OrielActivities.h"
#include "system/AiUsage.h"
#include "system/GoogleTasks.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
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
    Canvas(ID2D1DeviceContext* dc,float w,D2D1_COLOR_F foreground):c(dc),width(w){
        const bool light=foreground.r+foreground.g+foreground.b < 1.5f;
        ink=muted=hair=field=foreground;
        muted.a=.65f;
        hair.a=.16f;
        field.a=.07f;
        accent=D2D1::ColorF(light?0x1765B5:0x80B9FA);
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
bool BarWidgets::PressStudioFocus(float x, float y) {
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

bool BarWidgets::PressStudioAiUsage(float y) {
    auto list = ai_usage::Snapshot();
    int idx = int((y - 44.f) / 92.f);
    if (!probe && idx >= 0 && size_t(idx) < list.size()) {
        ai_usage::OpenService(list[size_t(idx)].service);
        Fold();
    }
    return true;
}

bool BarWidgets::PressStudioReminder(float y) {
    auto items = google_tasks::List();
    int idx = int((y - 46.f) / 32.f);
    if (!probe && idx >= 0 && size_t(idx) < items.size() && idx < 6) {
        if (google_tasks::CompleteAt(idx)) {
            Measure();
            Place();
            RenderCard();
            Render();
        }
    }
    return true;
}

bool BarWidgets::HandleStudioAction(float& x, float& y, const std::string& kind) {
    if(reference_local::Handles(kind)){
        if(y<35 && x>studioWidth-40){Fold();return true;}
        if(!probe){preview=false;reference_local::Press(kind,x,y,studioWidth,card.Handle());RenderCard();Render();}
        return true;
    }
    if(y<35){
        if(kind=="reminders"){
            if(!probe && x>=studioWidth-74.f && x<=studioWidth-14.f){
                if(google_tasks::PromptAdd(card.Handle())){ Measure(); Place(); RenderCard(); Render(); }
                return true;
            }
            if(!probe && google_tasks::Connected() && x>=studioWidth-136.f && x<studioWidth-78.f){
                google_tasks::SyncAsync();
                RenderCard(); Render();
                return true;
            }
            Fold();
            return true;
        }
        if(x>studioWidth-44 && kind!="focus" && kind!="media" && kind!="ai-usage")PressCard();else Fold();
        return true;
    }
    if(kind=="focus"){
        return PressStudioFocus(x, y);
    }
    if(kind=="media"){if(y>=76)PressCard();return true;}
    if(kind=="ai-usage"){
        return PressStudioAiUsage(y);
    }
    if(kind=="reminders"){
        return PressStudioReminder(y);
    }
    // Information and charts do not turn into a giant accidental launch target.
    return true;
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
    return HandleStudioAction(x, y, kind);
}
void BarWidgets::DrawStudioForecast(ID2D1DeviceContext*& ctx, auto& canvas, const float& width, auto& translate, auto& forecast) {
    if(!forecast.days.empty()){
        canvas.text(translate(L"일별 예보"),19,89,76,108,10.5f,canvas.muted,true);
        canvas.text(translate(L"강수"),76,89,107,108,10.5f,canvas.muted,false,Align::Trailing);
        canvas.text(translate(L"최저"),113,89,151,108,10.5f,canvas.muted,false,Align::Trailing);
        canvas.text(translate(L"최고"),230,89,width-19,108,10.5f,canvas.muted,false,Align::Trailing);
        canvas.rule(111);double low=forecast.days.front().low,high=forecast.days.front().high;
        for(const auto& day:forecast.days){low=std::min(low,day.low);high=std::max(high,day.high);}
        float y=120;for(const auto& day:forecast.days){
            int code=reportedCode(day);
            canvas.text(date(day.date,L"ddd"),19,y,54,y+23,12,canvas.ink,true);
            if(code>=0){
                const float cx=61,cy=y+12;auto col=code<=1?D2D1::ColorF(0xEAC575):code>=51?D2D1::ColorF(0x7BB4F4):canvas.muted;
                if(code<=1){canvas.b->SetColor(col);ctx->FillEllipse(D2D1::Ellipse({cx,cy},3.2f,3.2f),canvas.b.Get());for(int j=0;j<8;++j){double a=j*pi/4;canvas.line(cx+5*float(cos(a)),cy+5*float(sin(a)),cx+6.5f*float(cos(a)),cy+6.5f*float(sin(a)),col);}}
                else {canvas.b->SetColor(col);ctx->FillEllipse(D2D1::Ellipse({cx-1,cy},4,3),canvas.b.Get());ctx->FillEllipse(D2D1::Ellipse({cx+2,cy-2},3.4f,3.4f),canvas.b.Get());if(code>=51)canvas.line(cx,cy+4,cx-2,cy+7,col);}
            }
            canvas.text(day.rain>=0?percent(day.rain):L"—",59,y,107,y+23,11.5f,canvas.muted,false,Align::Trailing);
            canvas.text(degree(day.low),113,y,151,y+23,12,canvas.muted,false,Align::Trailing);
            const double span=std::max(1.,high-low);float x=159+float((day.low-low)/span)*69,xx=159+float((day.high-low)/span)*69;
            canvas.rect(159,y+10,69,4,2,canvas.hair);canvas.rect(x,y+10,std::max(3.f,xx-x),4,2,canvas.accent);
            canvas.text(degree(day.high),231,y,width-19,y+23,12,canvas.ink,true,Align::Trailing);y+=27;
        }
    }
}

void BarWidgets::DrawStudioHistory(auto& canvas, const float& width, auto& translate, auto& row) {
    canvas.text(L"CPU",19,76,125,95,12,canvas.muted);
    if(cpuHistory.size()>1){
        const float left=123,right=width-20,top=42,bottom=97;
        canvas.line(left,bottom,right,bottom,canvas.hair);
        for(size_t i=1;i<cpuHistory.size();++i){
            // Only the actual samples are plotted; the latest reading is always at the right.
            float x1=left+float(i-1)*(right-left)/float(cpuHistory.size()-1),x2=left+float(i)*(right-left)/float(cpuHistory.size()-1);
            canvas.line(x1,bottom-(bottom-top)*float(cpuHistory[i-1]/100),x2,bottom-(bottom-top)*float(cpuHistory[i]/100),canvas.accent,1.8f);
        }
    }
    canvas.rule(109);
    canvas.text(translate(L"메모리"), 19, 119, width-100, 143, 13, canvas.ink, true);
    if (memoryTotalGb) {
        canvas.text(percent(memory), width-100, 119, width-19, 143, 13, canvas.ink, true, Align::Trailing);
        canvas.meter(19, 149, width-38, memory/100, canvas.accent);
        row(translate(L"사용 중인 메모리"), gib(memoryUsedGb), 163);
        row(translate(L"사용 가능한 메모리"), gib(std::max(0., memoryTotalGb-memoryUsedGb)), 188);
        row(translate(L"전체 물리 메모리"), gib(memoryTotalGb), 213);
    } else canvas.text(L"\u2014", width-100, 119, width-19, 143, 13, canvas.muted, false, Align::Trailing);
}

void BarWidgets::DrawStudioFocus(auto& canvas, const float& width, auto& translate, auto& hero, auto& f, bool& active) {
    canvas.head("focus",active&&f.seconds<=0?L"세션 완료":pomodoroMode==1?L"짧은 휴식":pomodoroMode==2?L"긴 휴식":L"포모도로");
    hero(duration(active?f.seconds:pomoSeconds(focusMinutes)),39);
    double fraction=active&&f.total>0?std::clamp(1.-f.seconds/f.total,0.,1.):0.;
    if(active){
        canvas.ring(width-46,64,23,float(fraction),canvas.accent);
        canvas.text(percent(fraction*100),width-68,50,width-24,79,10.5f,canvas.ink,true,Align::Center);
    }
    if(!active){for(int i=0;i<3;++i){
        float x=18+53*i;bool selected=presets[i]==focusMinutes;
        canvas.text(std::to_wstring(presets[i])+translate(L"분"),x,97,x+47,129,13,selected?canvas.ink:canvas.muted,selected,Align::Center);
        if(selected)canvas.rect(x+11,125,25,2,1,canvas.accent);
    }}else canvas.text(f.running?translate(L"진행 중"):translate(L"일시정지"),19,99,width-19,126,13,canvas.muted);
}

void BarWidgets::DrawStudioNames(auto& canvas, const float& height, const float& width, bool& active) {
    if(height>=222){
        canvas.rule(177);const wchar_t* names[]={L"집중",L"짧은 휴식",L"긴 휴식"};for(int i=0;i<3;++i){
            float l=15+i*(width-30)/3;canvas.text(names[i],l,182,l+(width-30)/3,217,12,pomodoroMode==i?canvas.accent:canvas.muted,pomodoroMode==i,Align::Center);}
        if(active)canvas.text(L"세션 종료",19,224,width-19,252,12,canvas.muted,false,Align::Trailing);
    }
}

bool BarWidgets::DrawStudioBattery(auto& canvas, const float& width, auto& translate, auto& row, bool& valid, bool& disk, double& n) {
    if(!valid)return true;
    canvas.meter(19,91,width-38,n/100,canvas.accent);
    if(disk)row(translate(L"사용 가능한 공간"),gib(diskFree/1073741824.),105);
    else if(charging)canvas.text(translate(L"전원 연결됨"),19,105,width-19,130,13,canvas.muted);
    else if(batteryMinutes>0)row(translate(L"남은 시간"),std::to_wstring(batteryMinutes)+translate(L"분"),105);
    return false;
}

void BarWidgets::DrawStudioClock(ID2D1DeviceContext*& ctx, auto& canvas, const float& width, auto& translate, SYSTEMTIME& st,
    double& diff) {
    wchar_t time[24]{},off[48]{};swprintf(time,24,L"%d:%02d",st.wHour,st.wMinute);
    const int mins=int(std::round(std::abs(diff)*60));swprintf(off,48,L"%lc%02d:%02d",diff<0?L'−':L'+',mins/60,mins%60);
    canvas.text(time,19,198,width-19,228,21,canvas.ink,true,Align::Center);
    canvas.text(date(st,nullptr),19,231,width-19,255,13,canvas.muted,false,Align::Center);
    canvas.text(translate(L"로컬 시간 대비")+L"  "+off,19,256,width-19,282,12,canvas.muted,false,Align::Center);
    const float x=width/2,y=112,r=66;
    canvas.b->SetColor(D2D1::ColorF(0xEEEEEF));ctx->FillEllipse(D2D1::Ellipse({x,y},r+10,r+10),canvas.b.Get());for(int i=0;i<12;++i){double a=i*pi/6;
        float co=float(std::cos(a)),si=float(std::sin(a));canvas.line(x+(r-3)*co,y+(r-3)*si,x+r*co,y+r*si,i%3?D2D1::ColorF(0xB1B1B4):D2D1::ColorF(0x323235),i%3?2.3f:4.f);}
    auto hand=[&](double t,float length,float thick,D2D1_COLOR_F col){double a=t*2*pi-pi/2;canvas.line(x,y,x+length*float(std::cos(a)),y+length*float(std::sin(a)),col,thick);};
    hand((st.wHour%12+st.wMinute/60.)/12.,30,7,D2D1::ColorF(0x171719));hand(st.wMinute/60.,52,4.5f,D2D1::ColorF(0x56AAC5));
    canvas.b->SetColor(D2D1::ColorF(0x55ABC8));ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x,y),4,4),canvas.b.Get());
}

void BarWidgets::DrawStudioTimer(auto& canvas, const float& width, auto& translate, auto& hero, auto& row) {
    const auto minutes=GetTickCount64()/60000; canvas.head("timer",translate(L"시스템 가동 시간"));
    hero(std::to_wstring(minutes/60)+L"h  "+std::to_wstring(minutes%60)+L"m",39,width-20);
    FILETIME now{};GetSystemTimeAsFileTime(&now);ULARGE_INTEGER n{};n.LowPart=now.dwLowDateTime;n.HighPart=now.dwHighDateTime;
    n.QuadPart-=GetTickCount64()*10000ull;FILETIME boot{n.LowPart,n.HighPart},local{};SYSTEMTIME st{};
    if(FileTimeToLocalFileTime(&boot,&local)&&FileTimeToSystemTime(&local,&st)){canvas.rule(92);wchar_t t[20]{};swprintf(t,20,L"%02d:%02d",st.wHour,st.wMinute);row(translate(L"부팅 시각"),date(st,L"MMM d")+L"  "+t,103);}
}

void BarWidgets::DrawStudioAiUsage(ID2D1DeviceContext* ctx, auto& canvas, float w, auto& translate) {
    canvas.head("sparkle",translate(L"AI 사용량"));
    auto list = ai_usage::Snapshot();
    if(list.empty()){
        canvas.text(translate(L"설치된 AI 서비스 없음"),19,50,w-19,82,13,canvas.muted);
        return;
    }
    float y = 44.f;
    for (const auto& entry : list) {
        D2D1_COLOR_F dot = D2D1::ColorF(entry.color, 1.f);
        if (canvas.b) {
            canvas.b->SetColor(dot);
            ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(24.f, y + 11.f), 4.5f, 4.5f), canvas.b.Get());
        }
        canvas.text(entry.name, 36.f, y, w - 19.f, y + 22.f, 13.5f, canvas.ink, true);
        canvas.text(entry.detail.empty() ? L"5h" : entry.detail, 19.f, y + 22.f, w - 66.f, y + 38.f, 11.f, canvas.muted);
        canvas.text(entry.summary, w - 66.f, y + 22.f, w - 19.f, y + 38.f, 11.5f, dot, true, Align::Trailing);
        canvas.meter(19.f, y + 40.f, w - 38.f, double(entry.usedPercent) / 100.0, dot);
        std::wstring wSum = entry.weeklySummary.empty() ? (std::to_wstring(entry.weeklyPercent) + L"%") : entry.weeklySummary;
        std::wstring wDet = entry.weeklyDetail.empty() ? std::wstring(translate(L"주간 한도")) : entry.weeklyDetail;
        canvas.text(wDet, 19.f, y + 52.f, w - 66.f, y + 68.f, 11.f, canvas.muted);
        canvas.text(wSum, w - 66.f, y + 52.f, w - 19.f, y + 68.f, 11.5f, dot, true, Align::Trailing);
        canvas.meter(19.f, y + 70.f, w - 38.f, double(entry.weeklyPercent) / 100.0, dot);
        y += 92.f;
    }
}

void BarWidgets::DrawStudioReminders(ID2D1DeviceContext* ctx, auto& canvas, float w, auto& translate) {
    canvas.head("clipboard", google_tasks::Connected() ? translate(L"리마인더 · Google") : translate(L"리마인더"));
    if (google_tasks::Connected()) {
        canvas.rect(w - 134.f, 11.f, 54.f, 22.f, 11.f, canvas.field);
        canvas.text(translate(L"동기화"), w - 134.f, 11.f, w - 80.f, 33.f, 11.f, canvas.muted, true, Align::Center);
    }
    canvas.rect(w - 72.f, 11.f, 54.f, 22.f, 11.f, D2D1::ColorF(canvas.accent.r, canvas.accent.g, canvas.accent.b, 0.22f));
    canvas.text(L"+ 추가", w - 72.f, 11.f, w - 18.f, 33.f, 11.f, canvas.accent, true, Align::Center);
    auto items = google_tasks::List();
    if (items.empty()) {
        canvas.text(translate(L"예정된 리마인더가 없습니다"), 19.f, 50.f, w - 19.f, 76.f, 12.5f, canvas.muted);
        return;
    }
    float y = 46.f;
    size_t shown = std::min<size_t>(items.size(), 6);
    for (size_t i = 0; i < shown; ++i) {
        const auto& item = items[i];
        if (canvas.b) {
            canvas.b->SetColor(canvas.muted);
            ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(26.f, y + 14.f), 6.5f, 6.5f), canvas.b.Get(), 1.4f);
        }
        std::wstring due = (item.dueIso.size() >= 10 && item.dueIso[4] == L'-') ? item.dueIso.substr(5, 2) + L"/" + item.dueIso.substr(8, 2) : item.dueIso;
        float titleEnd = due.empty() ? w - 19.f : w - 62.f;
        canvas.text(item.title, 40.f, y + 2.f, titleEnd, y + 26.f, 12.5f, canvas.ink, false);
        if (!due.empty()) canvas.text(due, titleEnd + 2.f, y + 4.f, w - 19.f, y + 24.f, 10.5f, canvas.muted, false, Align::Trailing);
        if (i + 1 < shown) canvas.rule(y + 30.f);
        y += 32.f;
    }
}

void BarWidgets::DrawStudioMedia(ID2D1DeviceContext* ctx, auto& canvas, float w, auto& translate) {
    const auto& m=Media(); canvas.head("play",translate(L"미디어"));if(!m.active){canvas.text(translate(L"재생 중인 미디어 없음"),19,48,w-19,91,16,canvas.muted);return;}
    float x=19;Com<ID2D1Bitmap> art;if(m.cover)ctx->CreateBitmapFromWicBitmap(m.cover.Get(),nullptr,art.Put());
    if(art){draw::Cover(ctx,art.Get(),D2D1::RectF(19,42,75,98),9);x=88;}
    canvas.text(m.title,x,41,w-19,68,17,canvas.ink,true);canvas.text(m.artist,x,69,w-44,93,12,canvas.muted);
    if(m.canPlay)glyphs::Draw(ctx,m.playing?"pause":"play",canvas.ink,D2D1::Point2F(w-28,93),15);
    if(m.duration>0)canvas.meter(19,110,w-38,m.Current()/m.duration,canvas.accent);
}

void BarWidgets::DrawStudioDetails(ID2D1DeviceContext*& ctx, const std::string& kind, auto& canvas, const float& w,
    const float& height, auto& translate) {
    auto hero=[&](const std::wstring& t,float y=36,float width=195){canvas.text(t,19,y,width,y+43,31,canvas.ink,true);};
    auto row=[&](std::wstring a,std::wstring b,float y){canvas.text(a,19,y,w*.50f,y+23,12.5f,canvas.muted);canvas.text(b,w*.42f,y,w-19,y+23,13,canvas.ink,true,Align::Trailing);};
    if(kind!="media" && kind!="focus" && kind!="world" && kind!="reminders" && kind!="ai-usage")glyphs::Draw(ctx,"chevron",canvas.muted,D2D1::Point2F(w-23,23),10);
    if (kind == "system") {
        canvas.head("task-manager",translate(L"시스템")); hero(cpuHistory.empty()?L"—":percent(cpu));
        DrawStudioHistory(canvas, w, translate, row);
    }else if(kind=="weather"){
        WeatherReport r;bool known=ReadForecast(r);const auto& place=studioPlace;
        canvas.head("internet",place.empty()?translate(L"날씨"):place);
        if(!known){const auto& issue=studioIssue;canvas.text(issue.empty()?translate(L"날씨를 읽는 중"):issue,19,42,w-19,88,14,canvas.muted);return;}
        hero(degree(r.temperature),35,109);canvas.text(r.summary,110,38,w-18,81,13,canvas.ink);
        if(r.rainKnown)canvas.text(translate(L"강수 확률")+L"  "+std::to_wstring(r.rainPercent)+L"%",110,69,w-19,89,11.5f,canvas.muted);
        DrawStudioForecast(ctx, canvas, w, translate, r);
    }else if(kind=="world"){
        SYSTEMTIME st{};double diff=0;auto known=ReadWorld(st,diff);canvas.head("internet",zoneLabel);canvas.text(L"도시 변경 ›",w-94,9,w-18,35,11.5f,canvas.muted,false,Align::Trailing);if(!known){hero(L"—");return;}
        DrawStudioClock(ctx, canvas, w, translate, st, diff);
    }else if(kind=="focus"){
        activity::Item f;bool active=activity::oriel::CurrentCountdown(f);
        DrawStudioFocus(canvas, w, translate, hero, f, active);
        canvas.rule(135);glyphs::Draw(ctx,active&&f.running?"pause":"play",canvas.ink,D2D1::Point2F(28,155),13);
        canvas.text(active?(f.seconds<=0?(pomodoroMode?L"집중 시작":L"휴식 시작"):(f.running?translate(L"일시정지"):translate(L"재개"))):translate(L"시작"),46,139,w-19,171,14,canvas.ink,true);
        DrawStudioNames(canvas, height, w, active);
    }else if(kind=="media"){
        DrawStudioMedia(ctx, canvas, w, translate);
    }else if(kind=="ai-usage"){
        DrawStudioAiUsage(ctx, canvas, w, translate);
    }else if(kind=="reminders"){
        DrawStudioReminders(ctx, canvas, w, translate);
    }else if(kind=="battery"||kind=="storage"){
        bool disk=kind=="storage",valid=disk?diskTotal!=0:battery>=0;double n=disk?(diskTotal?100.*(diskTotal-diskFree)/diskTotal:0.):battery;
        canvas.head(disk?"folder":"battery-plain",disk?translate(L"시스템 드라이브"):translate(L"배터리"));hero(valid?percent(n):L"—");
        if (DrawStudioBattery(canvas, w, translate, row, valid, disk, n)) return;
    }else{
        DrawStudioTimer(canvas, w, translate, hero, row);
    }
}

void BarWidgets::StudioContent(ID2D1DeviceContext* ctx,const std::string& kind){
    const auto ink = Ink(size_t(opened), 1.f);
    if (reference_local::Handles(kind)) {
        reference_local::Draw(ctx, kind, studioWidth, studioHeight, ink);
        return;
    }
    Canvas v(ctx, studioWidth, ink);
    if (!v.b) return;
    const auto w=studioWidth,h=studioHeight;
    (void)h;
    const auto tr=[](const wchar_t* k){return loc::T(k);};
    return DrawStudioDetails(ctx, kind, v, w, h, tr);
}
} // namespace otb
