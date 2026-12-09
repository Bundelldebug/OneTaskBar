#include "dock/ReferenceServiceWidgets.h"

#include "shell/Pins.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace otb::reference_service {
namespace {
using Layout=Descriptor::Layout;
constexpr ULONGLONG MaxBytes=192*1024;
constexpr size_t MaxRows=80;
constexpr float Left=18,Foot=53;

const Json empty;
std::wstring Directory() { return LegacyDataFolder()+L"\\widget-data"; }
std::wstring Widen(const char* value) {return std::wstring(value,value+std::char_traits<char>::length(value));}
std::wstring File(const Descriptor& info) {return Directory()+L"\\"+Widen(info.source)+L".json";}
const wchar_t* Name(const wchar_t* ko,const wchar_t* en,const wchar_t* jp,const wchar_t* cn) { return loc::Say(ko,en,jp,cn); }

std::wstring Plain(const Json& j,size_t cap=96) {
    std::wstring s=j.String();
    if(j.Type()==Json::Kind::Number){
        const double n=j.Number();
        if(std::isfinite(n) && std::abs(n)<1.e14){
            wchar_t number[48]{};
            swprintf(number,48,std::trunc(n)==n?L"%.0f":L"%.2f",n);
            s=number;
        }
    }
    if(s.size()>cap)s.resize(cap);
    for(auto& c:s)if(c<32)c=L' ';
    return s;
}
bool Valid(const Json& j) {
    // A version and an actual headline distinguish a proper data export from a blank or unrelated file.
    return j.Type()==Json::Kind::Object && j["version"].Number()==1 && !Plain(j["value"]).empty();
}

Json Load(const std::wstring& path) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)return {};
    BY_HANDLE_FILE_INFORMATION flags{};
    LARGE_INTEGER size{};
    if(!GetFileInformationByHandle(file,&flags) || (flags.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
       !GetFileSizeEx(file,&size) || size.QuadPart<=0 || size.QuadPart>MaxBytes) {
        CloseHandle(file);
        return {};
    }
    std::string bytes(size_t(size.QuadPart),'\0');
    DWORD n=0;
    const bool read=ReadFile(file,bytes.data(),DWORD(bytes.size()),&n,nullptr)!=FALSE && n==bytes.size();
    CloseHandle(file);
    if(!read)return {};
    if(bytes.starts_with("\xEF\xBB\xBF"))bytes.erase(0,3);
    // Guard the generic parser: imported data cannot force arbitrarily nested recursion.
    bool inString=false,escaped=false;
    int depth=0;
    for(char c:bytes){
        if(inString){if(escaped)escaped=false;else if(c=='\\')escaped=true;else if(c=='"')inString=false;continue;}
        if(c=='"')inString=true;
        else if(c=='{' || c=='['){if(++depth>24)return {};}
        else if(c=='}' || c==']'){if(--depth<0)return {};}
    }
    if(depth!=0 || inString)return {};
    auto result=Json::Parse(bytes);
    return Valid(result)?result:Json{};
}

const Json& Selected(const Json& j,const View& state) {
    const Json& modes=state.mode==1?j["test"]:state.mode==2?j["sandbox"]:j;
    const auto& actual=Valid(modes)?modes:j;
    return state.currency==1 && Valid(actual["eur"])?actual["eur"]:actual;
}
const Json& Period(const Json& j,const View& state) {
    const char* key=state.period==1?"week":state.period==2?"month":"today";
    const auto& p=j["periods"][key];
    return !Plain(p["value"]).empty()?p:j;
}

struct Row {
    std::wstring label,value,detail;
    int status=0;
    double ratio=-1;
};

std::vector<Row> Rows(const Json& j) {
    std::vector<Row> out;
    for(const auto& v:j.Items()){
        if(out.size()>=MaxRows)break;
        auto label=Plain(v["label"]);
        if(label.empty())continue;
        const int status=int(std::clamp(v["status"].Number(),-1.,1.));
        const double ratio=v["fraction"].Type()==Json::Kind::Number?std::clamp(v["fraction"].Number(),0.,1.):-1.;
        out.push_back({std::move(label),Plain(v["value"]),Plain(v["detail"]),status,ratio});
    }
    return out;
}
std::vector<Row> ListRows(const Json& j) {
    auto out=Rows(j["rows"]);
    for(const auto& section:j["sections"].Items()){
        if(out.size()>=MaxRows)break;
        if(auto title=Plain(section["title"]);!title.empty())out.push_back({std::move(title),L"",L"",-2});
        auto next=Rows(section["rows"]);
        if(next.size()>MaxRows-out.size())next.resize(MaxRows-out.size());
        out.insert(out.end(),next.begin(),next.end());
    }
    return out;
}
std::vector<double> Values(const Json& j,size_t cap=45) {
    std::vector<double> out;
    for(const auto& v:j.Items()){
        if(out.size()>=cap)break;
        if(v.Type()==Json::Kind::Number && std::isfinite(v.Number()))out.push_back(std::clamp(v.Number(),-1.e12,1.e12));
    }
    return out;
}

struct Face {
    ID2D1DeviceContext* dc;
    Com<ID2D1SolidColorBrush> brush;
    D2D1_COLOR_F accent;
    explicit Face(ID2D1DeviceContext* c,unsigned color):dc(c),accent(D2D1::ColorF(color)){
        dc->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF),brush.Put());
    }
    void Box(float x,float y,float w,float h,float radius,D2D1_COLOR_F color) {
        if(!brush || w<=0 || h<=0)return;
        brush->SetColor(color);
        dc->FillRoundedRectangle(D2D1::RoundedRect({x,y,x+w,y+h},radius,radius),brush.Get());
    }
    void Line(D2D1_POINT_2F a,D2D1_POINT_2F b,float width,D2D1_COLOR_F color){
        if(!brush)return;
        brush->SetColor(color);
        dc->DrawLine(a,b,brush.Get(),width);
    }
    void Label(const std::wstring& v,float size,D2D1_RECT_F box,float opacity=1,bool strong=false,Align align=Align::Leading){
        if(v.empty()||box.left>=box.right||box.top>=box.bottom)return;
        draw::Label(dc,v,size,strong?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,align,box,D2D1::ColorF(0xFFFFFF,opacity),false);
    }
    void Chart(const std::vector<double>& points,D2D1_RECT_F box,bool bars) {
        if(points.empty())return;
        Box(box.left,box.top,box.right-box.left,box.bottom-box.top,10,D2D1::ColorF(0xFFFFFF,.065f));
        const auto [lo,hi]=std::minmax_element(points.begin(),points.end());
        const double low=bars?std::min(*lo,0.):*lo;
        const double span=std::max(.0001,*hi-low);
        const float width=box.right-box.left-16;
        const float height=box.bottom-box.top-15;
        if(bars){
            const float dx=width/points.size(),zero=box.bottom-6-float((0-low)/span)*height;
            for(size_t i=0;i<points.size();++i){
                const float y=box.bottom-6-float((points[i]-low)/span)*height;
                Box(box.left+8+dx*i,std::min(zero,y),std::max(1.f,dx-2),std::max(1.f,std::abs(y-zero)),2,accent);
            }
        }else if(points.size()>1){
            auto point=[&](size_t i){return D2D1::Point2F(box.left+8+width*i/(points.size()-1),box.bottom-7-float((points[i]-low)/span)*height);};
            for(size_t i=1;i<points.size();++i)Line(point(i-1),point(i),2,accent);
        }else Box(box.left+8,box.top+height/2,width,2,1,accent);
    }
    void Stats(const Json& j,float y,float w){
        auto stats=Rows(j["stats"]);
        if(stats.empty())return;
        const size_t n=std::min<size_t>(3,stats.size());
        for(size_t i=0;i<n;++i){
            const float dx=(w-2*Left-6*(n-1))/n,x=Left+i*(dx+6);
            Box(x,y,dx,50,10,D2D1::ColorF(0xFFFFFF,.06f));
            Label(stats[i].value,16,{x+9,y+4,x+dx-7,y+27},1,true);
            Label(stats[i].label,11,{x+9,y+26,x+dx-7,y+46},.62f);
        }
    }
};

int RowCount(float top,float height) {return std::max(1,int((height-Foot-top)/33));}
void PaintRows(Face& f,const std::vector<Row>& rows,int scroll,float start,float w,float h,bool ranked){
    const int count=RowCount(start,h);
    const int offset=std::clamp(scroll,0,std::max(0,int(rows.size())-count));
    for(int i=0;i<count && offset+i<int(rows.size());++i){
        const auto& item=rows[offset+i];
        const float y=start+i*33,tone=item.status==-2?.54f:.94f;
        if(ranked && item.ratio>=0)f.Box(Left,y,(w-2*Left)*float(item.ratio),30,7,D2D1::ColorF(0xFFFFFF,.065f));
        f.Label(item.label,item.status==-2?11.5f:14.f,{Left+3,y,w-112,y+(item.detail.empty()?31:20)},tone,true);
        f.Label(item.detail,11,{Left+3,y+18,w-112,y+33},.61f);
        if(item.status==1 || item.status==-1){
            f.Box(w-93,y+12,7,7,3.5f,D2D1::ColorF(item.status>0?0x6ED49A:0xF18C86));
        }
        f.Label(item.value,13,{w-105,y,w-Left-3,y+31},.94f,true,Align::Trailing);
    }
    if(rows.size()>size_t(count)){
        const auto text=std::to_wstring(offset+1)+L"–"+std::to_wstring(std::min(offset+count,int(rows.size())))+L" / "+std::to_wstring(rows.size());
        f.Label(text,10.5f,{w-119,h-46,w-Left,h-15},.57f,false,Align::Trailing);
    }
}

float Tabs(Face& f,const Json& j,const View& view,float y){
    const wchar_t* labels[]={Name(L"오늘",L"Today",L"今日",L"今天"),Name(L"이번 주",L"This week",L"今週",L"本周"),
                             Name(L"30일",L"30 days",L"30日間",L"30 天")};
    const char* keys[]={"today","week","month"};
    if(j["periods"].Type()!=Json::Kind::Object)return y;
    for(int i=0;i<3;++i){
        const float x=Left+71*i;
        const bool valid=!Plain(j["periods"][keys[i]]["value"]).empty();
        if(i==view.period)f.Box(x,y,64,25,12,D2D1::ColorF(0xFFFFFF,.14f));
        f.Label(labels[i],11.5f,{x,y,x+64,y+25},valid?(i==view.period?1.f:.67f):.33f,true,Align::Center);
    }
    return y+34;
}

float ChartStart(const Descriptor& d,const Json& data,const View& view) {
    const auto& j=Selected(data,view);
    float y=104;
    if(((d.layout==Layout::Series && !d.chartOnly)||d.layout==Layout::Analytics) && j["periods"].Type()==Json::Kind::Object)y+=34;
    if((d.layout==Layout::Series || d.layout==Layout::Video || d.layout==Layout::Api || d.layout==Layout::Analytics) && !Rows(j["stats"]).empty())y+=62;
    const auto& p=Period(j,view);
    if(d.layout!=Layout::Lists && d.layout!=Layout::Revenue && d.layout!=Layout::Quotes && (!Values(p["series"]).empty() || !Values(j["series"]).empty()))y+=110;
    return y;
}
} // namespace

const std::vector<Descriptor>& Catalog() {
    static const std::vector<Descriptor> rows={
        {"github","github",L"GitHub","code",L"https://github.com/pulls",0xE2A698,Layout::Lists},
        {"linear","linear",L"Linear","check",L"https://linear.app/",0x9387E8,Layout::Lists},
        {"watchlist","watchlist",L"Watchlist","chart",nullptr,0x6AD19B,Layout::Quotes},
        {"coins","coins",L"Coin prices","chart",nullptr,0x70A7DD,Layout::Quotes},
        {"stripe","stripe",L"Stripe","chart",L"https://dashboard.stripe.com/",0xA496F6,Layout::Series},
        {"stripe-chart","stripe",L"Stripe chart","chart",L"https://dashboard.stripe.com/",0x7664E8,Layout::Series,true},
        {"polar","polar",L"Polar","chart",L"https://polar.sh/dashboard",0x6C96F2,Layout::Series},
        {"polar-chart","polar",L"Polar chart","chart",L"https://polar.sh/dashboard",0xEFC458,Layout::Series,true},
        {"shopify","shopify",L"Shopify","store",L"https://admin.shopify.com/",0xC9CE68,Layout::Series},
        {"dodo","dodo",L"Dodo Payments","chart",L"https://app.dodopayments.com/",0xBED765,Layout::Series},
        {"dodo-chart","dodo",L"Dodo Payments chart","chart",L"https://app.dodopayments.com/",0xDE986F,Layout::Series,true},
        {"gumroad","gumroad",L"Gumroad","store",L"https://gumroad.com/dashboard",0xECCB59,Layout::Series},
        {"paddle","paddle",L"Paddle","chart",L"https://vendors.paddle.com/",0x6DB9CE,Layout::Series},
        {"paddle-chart","paddle",L"Paddle chart","chart",L"https://vendors.paddle.com/",0x8895E2,Layout::Series,true},
        {"lemon","lemon",L"Lemon Squeezy","store",L"https://app.lemonsqueezy.com/",0xD9B967,Layout::Series},
        {"revenue","revenue",L"Total revenue","chart",nullptr,0x79C6DD,Layout::Revenue},
        {"youtube","youtube",L"YouTube","play",L"https://studio.youtube.com/",0xC6D278,Layout::Video},
        {"supabase","supabase",L"Supabase","bolt",L"https://supabase.com/dashboard",0x54D59E,Layout::Api},
        {"plausible","plausible",L"Plausible","chart",L"https://plausible.io/sites",0x9696E9,Layout::Analytics}
    };
    return rows;
}
const Descriptor* Find(const std::string& id) {
    const auto& all=Catalog();
    const auto hit=std::find_if(all.begin(),all.end(),[&](const auto& d){return id==d.id;});
    return hit==all.end()?nullptr:&*hit;
}
void Cache::Refresh(const std::vector<std::string>& visible) {
    std::vector<const Descriptor*> active;
    for(const auto& id:visible)if(auto d=Find(id)) {
        if(std::none_of(active.begin(),active.end(),[&](const auto& v){return std::string_view(v->source)==d->source;}))active.push_back(d);
    }
    std::erase_if(entries,[&](const auto& c){return std::none_of(active.begin(),active.end(),[&](const auto& d){return c.source==d->source;});});
    const auto now=GetTickCount64();
    for(const auto* d:active){
        auto pos=std::find_if(entries.begin(),entries.end(),[&](const auto& c){return c.source==d->source;});
        if(pos==entries.end()){entries.push_back({d->source});pos=entries.end()-1;}
        if(pos->checked && now-pos->checked<5000)continue;
        pos->checked=now;
        const auto path=File(*d);
        WIN32_FILE_ATTRIBUTE_DATA st{};
        if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&st) || (st.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
            pos->value={};pos->modified={};continue;
        }
        if(CompareFileTime(&st.ftLastWriteTime,&pos->modified)==0)continue;
        pos->modified=st.ftLastWriteTime;
        pos->value=Load(path);
    }
}
const Json& Cache::Get(const Descriptor& d) const {
    const auto it=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.source==d.source;});
    return it==entries.end()?empty:it->value;
}
std::wstring Compact(const Descriptor& d,const Json& data) {
    const auto headline=Plain(data["compact"],36);
    if(!headline.empty())return headline;
    const auto value=Plain(data["value"],36);
    return value.empty()?d.title:value;
}
float Width(const Descriptor& d){return d.layout==Layout::Lists || d.layout==Layout::Analytics?406.f:368.f;}
float Height(const Descriptor& d,const Json& data) {
    if(!Valid(data))return 142;
    switch(d.layout){
        case Layout::Lists: return 357;
        case Layout::Quotes: return 302;
        case Layout::Revenue: return 325;
        case Layout::Series: return d.chartOnly?323.f:420.f;
        case Layout::Video: return 342;
        case Layout::Api: return 389;
        case Layout::Analytics: return 463;
    }
    return 240;
}
void Paint(ID2D1DeviceContext* c,const Descriptor& d,const Json& data,const View& view,float w,float h) {
    Face f(c,d.accent);
    if(!f.brush)return;
    f.Label(d.title,13,{Left,8,w-108,35},.68f,true);
    if(data["fixture"].Bool())f.Label(L"Sample data",11,{w-134,8,w-Left,35},.62f,true,Align::Trailing);
    if(!Valid(data)){
        f.Label(Name(L"표시할 데이터가 없어요",L"No data yet",L"データがありません",L"暂无数据"),18,{Left,44,w-Left,74},.96f,true);
        f.Label(Widen(d.source)+L".json",13,{Left,76,w-Left,99},.66f);
        f.Label(Name(L"데이터 폴더 열기",L"Open data folder",L"データフォルダーを開く",L"打开数据文件夹"),13,{Left,104,w-Left,137},.9f,true);
        return;
    }
    const auto& j=Selected(data,view);
    const auto& p=Period(j,view);
    const auto updated=Plain(j["as_of"],23);
    if(!data["fixture"].Bool()&&!updated.empty())f.Label(updated,10.5f,{w-152,8,w-Left,35},.50f,false,Align::Trailing);
    f.Label(Plain(p["value"]),31,{Left,35,w-Left,76},1,true);
    auto subtitle=Plain(p["subtitle"]);
    if(subtitle.empty())subtitle=Plain(j["subtitle"]);
    f.Label(subtitle,12,{Left,75,w-Left,101},.63f);
    float y=104;
    if((d.layout==Layout::Series && !d.chartOnly)||d.layout==Layout::Analytics)y=Tabs(f,j,view,y);
    if(d.layout==Layout::Series || d.layout==Layout::Video || d.layout==Layout::Api || d.layout==Layout::Analytics){
        if(!Rows(j["stats"]).empty()){f.Stats(j,y,w);y+=62;}
    }
    auto samples=Values(p["series"]);
    if(samples.empty())samples=Values(j["series"]);
    if(!samples.empty() && d.layout!=Layout::Lists && d.layout!=Layout::Revenue && d.layout!=Layout::Quotes){
        const bool bars=d.layout!=Layout::Video && d.layout!=Layout::Api && d.layout!=Layout::Quotes;
        f.Chart(samples,{Left,y,w-Left,y+81},bars);
        f.Label(Plain(p["chart_label"].IsNull()?j["chart_label"]:p["chart_label"]),11,{Left,y+82,w-Left,y+103},.6f);
        y+=110;
    }
    if(d.layout==Layout::Revenue && j["fraction"].Type()==Json::Kind::Number){
        const float value=float(std::clamp(j["fraction"].Number(),0.,1.));
        constexpr float pie=6.28318530718f;
        constexpr float x=Left+33;
        const float cy=y+34,rad=27;
        f.brush->SetColor(D2D1::ColorF(0xFFFFFF,.12f));
        c->DrawEllipse(D2D1::Ellipse({x,cy},rad,rad),f.brush.Get(),5);
        const auto at=[&](float a){return D2D1::Point2F(x+rad*std::sin(a*pie),cy-rad*std::cos(a*pie));};
        const int steps=int(std::ceil(value*56));
        for(int i=0;i<steps;++i)f.Line(at(i/56.f),at(std::min(value,(i+1)/56.f)),5,f.accent);
        f.Label(std::to_wstring(int(std::lround(value*100)))+L"%",14,{x-23,cy-22,x+23,cy+22},.96f,true,Align::Center);
        f.Label(Plain(j["goal"]),14,{x+46,y,w-Left,y+66},.83f);
        y+=74;
    }
    const auto rows=ListRows(p.Has("rows")||p.Has("sections")?p:j);
    PaintRows(f,rows,view.scroll,y,w,h,d.layout==Layout::Analytics);
    if(d.layout==Layout::Quotes){
        f.Label(Name(L"가져온 시세 · 실시간 아님",L"Imported quotes · not live",L"取込価格・リアルタイムではありません",L"导入报价 · 非实时"),11,{Left,h-53,w-Left,h-31},.6f);
    }
    float x=Left;
    if(Valid(data["test"])||Valid(data["sandbox"])){
        const bool test=Valid(data["test"]);
        f.Box(x,h-29,96,21,8,D2D1::ColorF(0xFFFFFF,.10f));
        f.Label(view.mode? (test?L"Test":L"Sandbox"):L"Live data",11,{x,h-29,x+96,h-8},.8f,true,Align::Center);
        x+=105;
    }
    if(Valid((view.mode==1?data["test"]:view.mode==2?data["sandbox"]:data)["eur"])){
        f.Box(x,h-29,51,21,8,D2D1::ColorF(0xFFFFFF,.10f));
        f.Label(view.currency?L"EUR":L"USD",11,{x,h-29,x+51,h-8},.82f,true,Align::Center);
        x+=60;
    }
    if(d.url)f.Label(Name(L"대시보드 열기",L"Open dashboard",L"ダッシュボードを開く",L"打开控制台"),11,{x,h-29,w-Left,h-8},.83f,true,Align::Trailing);
}
bool Wheel(const Descriptor& d,const Json& data,View& view,int direction) {
    if(!Valid(data))return false;
    const auto& j=Selected(data,view);const auto& p=Period(j,view);
    const auto rows=ListRows(p.Has("rows")||p.Has("sections")?p:j);
    const float top=ChartStart(d,data,view)+(d.layout==Layout::Revenue && j["fraction"].Type()==Json::Kind::Number?74:0);
    const int max=std::max(0,int(rows.size())-RowCount(top,Height(d,data)));
    if(!max)return false;
    view.scroll=std::clamp(view.scroll+direction,0,max);
    return true;
}
bool Press(const Descriptor& d,const Json& data,View& view,float x,float y,float w,float h,bool probe) {
    if(!Valid(data)){
        if(y>=101 && x>=Left && x<=w-Left && !probe){
            CreateDirectoryW(Directory().c_str(),nullptr);
            shell::Open(Directory());
        }
        return true;
    }
    const auto& j=Selected(data,view);
    if(((d.layout==Layout::Series && !d.chartOnly)||d.layout==Layout::Analytics) && y>=104 && y<131 && x>=Left && x<Left+213){
        const int slot=int((x-Left)/71);
        const char* keys[]={"today","week","month"};
        if(!Plain(j["periods"][keys[slot]]["value"]).empty()){view.period=slot;view.scroll=0;}
        return true;
    }
    if(y>=h-30 && x>=Left){
        float next=Left;
        if(Valid(data["test"])||Valid(data["sandbox"])){
            if(x<next+96){view.mode=view.mode?0:Valid(data["test"])?1:2;view.currency=0;view.period=0;view.scroll=0;return true;}
            next+=105;
        }
        if(Valid((view.mode==1?data["test"]:view.mode==2?data["sandbox"]:data)["eur"])){
            if(x<next+51){view.currency=1-view.currency;view.scroll=0;return true;}
            next+=60;
        }
        if(d.url && x>=std::max(next,w-137) && !probe)shell::Open(d.url);
    }
    return true;
}
bool Check(std::string& report) {
    bool ok=true;
    auto check=[&](bool value,const char* label){
        ok&=value;report+=(value?"PASS ":"FAIL ")+std::string(label)+"\n";
    };
    check(Catalog().size()==19 && !Find("path/escape"),"coverage and exact known source keys");
    check(Find("stripe-chart")->chartOnly && std::string_view(Find("stripe-chart")->source)==Find("stripe")->source,
          "separate chart and full layouts share an actual source");
    const auto demo=Json::Parse(R"({"version":1,"value":"$61.00","series":[0,4,9,1],"rows":[{"label":"one","status":1}],"test":{"version":1,"value":"$1.00"},"periods":{"week":{"value":"$302"}}})");
    const auto& stripe=*Find("stripe");
    View view;view.id="stripe";
    check(Valid(demo)&&Compact(stripe,demo)==L"$61.00","imported actual headline drives the compact reading");
    check(Values(demo["series"]).size()==4 && ListRows(demo).size()==1,"native series and row readers");
    Press(stripe,demo,view,Left+83,116,380,420,true);
    check(view.period==1 && Plain(Period(demo,view)["value"])==L"$302","period tabs select available data");
    Press(stripe,demo,view,Left+4,400,380,420,true);
    check(view.mode==1&&Plain(Selected(demo,view)["value"])==L"$1.00","test mode uses its own valid data");
    check(Compact(stripe,Json{})==L"Stripe" && Height(stripe,empty)==142,"unconnected widget has no fabricated reading");
    return ok;
}
} // namespace otb::reference_service
