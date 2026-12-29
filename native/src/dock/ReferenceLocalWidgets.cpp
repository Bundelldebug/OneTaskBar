#include "dock/ReferenceLocalWidgets.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include <tlhelp32.h>
#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cwchar>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace otb::reference_local {
namespace {
using std::wstring;using std::vector;
constexpr wchar_t AgendaFile[]=L"reference-agenda.json",TodoFile[]=L"fullscreen-todo.json",DoneFile[]=L"reference-completed-tasks.json",UsageFile[]=L"reference-screen-time.json";
constexpr ULONGLONG second=10000000ull,day=86400*second;
ULONGLONG bits(FILETIME f){return (ULONGLONG(f.dwHighDateTime)<<32)|f.dwLowDateTime;}
FILETIME file(ULONGLONG n){return {DWORD(n),DWORD(n>>32)};}
SYSTEMTIME today(){SYSTEMTIME t{};GetLocalTime(&t);return t;}
int key(SYSTEMTIME t){return t.wYear*10000+t.wMonth*100+t.wDay;}
SYSTEMTIME date(int k){SYSTEMTIME t{};t.wYear=WORD(k/10000);t.wMonth=WORD(k/100%100);t.wDay=WORD(k%100);FILETIME v{};if(SystemTimeToFileTime(&t,&v))FileTimeToSystemTime(&v,&t);return t;}
int shift(int d,int delta){FILETIME t{};auto st=date(d);if(!SystemTimeToFileTime(&st,&t))return d;auto f=file(bits(t)+LONGLONG(delta)*LONGLONG(day));FileTimeToSystemTime(&f,&st);return key(st);}
wstring fmt(SYSTEMTIME t,const wchar_t* pattern){wchar_t out[100]{};return GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&t,pattern,out,100,nullptr)?out:L"";}
wstring hh(int m){wchar_t b[20]{};swprintf(b,20,L"%02d:%02d",m/60,m%60);return b;}
wstring span(int seconds){if(seconds<60)return std::to_wstring(std::max(0,seconds))+L"초";int m=seconds/60;return (m>=60?std::to_wstring(m/60)+L"시간 ":L"")+std::to_wstring(m%60)+L"분";}
wstring trim(wstring s,size_t limit=120){size_t a=s.find_first_not_of(L" \t\r\n"),z=s.find_last_not_of(L" \t\r\n");return a==wstring::npos?L"":s.substr(a,std::min(limit,z-a+1));}
bool validDate(int d){auto t=date(d);FILETIME f{};return d>=19700101&&d<=20991231&&SystemTimeToFileTime(&t,&f)&&key(t)==d;}
struct Agenda {int day=0, minute=0, end=-1;wstring title;bool all=false;};
struct Done {wstring text;int day=0,minute=0;};
vector<Agenda> events;vector<wstring> tasks;vector<Done> done;
int selected=0,agendaPage=0,taskPage=0,appPage=0,linePage=0;bool showDone=false,usageLoaded=false;
ULONGLONG lastDocs=0;wstring uiError;ULONGLONG errorUntil=0;
void Note(const wstring& text){uiError=text;errorUntil=GetTickCount64()+6000;}
int chosen(){return selected?selected:key(today());}
void sortAgenda(vector<Agenda>& a){std::stable_sort(a.begin(),a.end(),[](auto& x,auto& y){return x.day!=y.day?x.day<y.day:x.all!=y.all?x.all>y.all:x.minute<y.minute;});}
bool LoadAgenda(){Json j;if(!data::Load(AgendaFile,j)||(!j.IsNull()&&j.Type()!=Json::Kind::Array))return false;vector<Agenda> next;
    for(const auto& r:j.Items()){Agenda x{int(r["day"].Number()),int(r["minute"].Number()),int(r["end"].Number(-1)),trim(r["title"].String()),r["all"].Bool()};if(validDate(x.day)&&x.minute>=0&&x.minute<1440&&!x.title.empty()&&next.size()<1000)next.push_back(x);}
    sortAgenda(next);events=std::move(next);return true;}
bool SaveAgenda(const vector<Agenda>& a){Json j=Json::Array();for(const auto& x:a){Json r=Json::Object();r.Set("day",Json::Of(double(x.day)));r.Set("minute",Json::Of(double(x.minute)));r.Set("end",Json::Of(double(x.end)));r.Set("all",Json::Of(x.all));r.Set("title",Json::Of(x.title));j.Push(r);}return data::Save(AgendaFile,j);}
bool LoadTasks(){Json j;if(!data::Load(TodoFile,j)||(!j.IsNull()&&j.Type()!=Json::Kind::Array))return false;
    vector<wstring> next;for(const auto& r:j.Items()){auto t=trim(r.String());if(!t.empty())next.push_back(t);if(next.size()>=50)break;}tasks=std::move(next);
    Json d;if(!data::Load(DoneFile,d)||(!d.IsNull()&&d.Type()!=Json::Kind::Array))return false;vector<Done> ds;
    for(const auto& r:d.Items()){Done item{trim(r["text"].String()),int(r["day"].Number()),int(r["minute"].Number())};if(!item.text.empty()&&ds.size()<100)ds.push_back(item);}done=std::move(ds);return true;}
bool SaveTasks(const vector<wstring>& ts){Json j=Json::Array();for(auto& t:ts)j.Push(Json::Of(t));return data::Save(TodoFile,j);}
bool SaveDone(const vector<Done>& ds){Json j=Json::Array();for(auto& d:ds){Json r=Json::Object();r.Set("text",Json::Of(d.text));r.Set("day",Json::Of(double(d.day)));r.Set("minute",Json::Of(double(d.minute)));j.Push(r);}return data::Save(DoneFile,j);}
vector<const Agenda*> ForDay(int d){vector<const Agenda*> v;for(auto& e:events)if(e.day==d)v.push_back(&e);return v;}
struct CpuRow{wstring app;double percent=0;};
struct Meter{using Hour=std::map<wstring,int>;using Day=std::array<Hour,24>;using Data=std::map<int,Day>;
    std::mutex mx;std::condition_variable cv;std::thread thread;
    bool stop=false,accept=false;ULONGLONG rankUntil=0;Data time;
    std::map<DWORD,std::pair<ULONGLONG,ULONGLONG>> lastPids;ULONGLONG systemTotal=0;vector<CpuRow> rank;double cpu=-1;
    ULONGLONG lastWall=0,lastSave=0;wstring lastApp;
    ~Meter(){ {std::lock_guard lock(mx);stop=true;}cv.notify_all();if(thread.joinable())thread.join();}
    void Launch(){if(!thread.joinable())thread=std::thread([this]{Work();});cv.notify_all();}
    void Load(){
        if(usageLoaded)return;usageLoaded=true;Json j;if(!data::Load(UsageFile,j))return;
        Data initial;const int cutoff=shift(key(today()),-6);
        for(auto& r:j["hours"].Items()){int d=int(r["day"].Number()),h=int(r["hour"].Number()),s=int(r["seconds"].Number());auto n=trim(r["app"].String(),90);
            if(d>=cutoff&&d<=key(today())&&h>=0&&h<24&&s>0&&s<=3600&&!n.empty())initial[d][h][n]=s;}
        {std::lock_guard lock(mx);time=std::move(initial);accept=j["enabled"].Bool();if(accept)Launch();}
    }
    static bool Persist(bool on,const Data& snapshot){Json j=Json::Object(),hours=Json::Array();j.Set("enabled",Json::Of(on));
        for(auto& [d,ds]:snapshot)for(int h=0;h<24;++h)for(auto& [n,s]:ds[h]){
            Json r=Json::Object();r.Set("day",Json::Of(double(d)));r.Set("hour",Json::Of(double(h)));r.Set("seconds",Json::Of(double(s)));r.Set("app",Json::Of(n));hours.Push(r);}
        j.Set("hours",hours);return data::Save(UsageFile,j);}
    std::mutex disk;
    bool Save(){std::lock_guard serial(disk);Data copy;bool on;{std::lock_guard lock(mx);copy=time;on=accept;}return Persist(on,copy);}
    bool Enable(bool on,bool clear){Load();{std::lock_guard lock(mx);accept=on;lastWall=0;lastApp.clear();if(clear)time.clear();if(on)Launch();}
        cv.notify_all();bool saved=Save();if(!saved&&on){std::lock_guard lock(mx);accept=false;}return saved;}
    static wstring Foreground(){
        HDESK desk=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);if(!desk)return {};wchar_t desktopName[96]{};DWORD bytes=0;
        bool interactive=GetUserObjectInformationW(desk,UOI_NAME,desktopName,sizeof(desktopName),&bytes)&&!_wcsicmp(desktopName,L"Default");CloseDesktop(desk);
        if(!interactive)return {};
        LASTINPUTINFO li{sizeof(li)};if(!GetLastInputInfo(&li)||DWORD(GetTickCount()-li.dwTime)>60000)return {};
        HWND win=GetForegroundWindow();DWORD pid=0;if(!win||!GetWindowThreadProcessId(win,&pid)||!pid)return {};
        HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!p)return {};wchar_t buf[520]{};DWORD len=520;
        bool ok=QueryFullProcessImageNameW(p,0,buf,&len);CloseHandle(p);if(!ok)return {};
        wstring n=buf;auto i=n.find_last_of(L"\\/");if(i!=n.npos)n.erase(0,i+1);
        if(n.size()>4 && !_wcsicmp(n.c_str()+n.size()-4,L".exe"))n.resize(n.size()-4);
        if(!_wcsicmp(n.c_str(),L"LockApp")||!_wcsicmp(n.c_str(),L"LogonUI")||!_wcsicmp(n.c_str(),L"Idle"))return {};return trim(n,90);}
    void Cpu(){
        FILETIME idle{},kernel{},user{};if(!GetSystemTimes(&idle,&kernel,&user))return;const auto total=bits(kernel)+bits(user);
        HANDLE h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(h==INVALID_HANDLE_VALUE)return;PROCESSENTRY32W pe{sizeof(pe)};
        std::map<DWORD,std::pair<ULONGLONG,ULONGLONG>> seen;std::map<wstring,ULONGLONG> delta;
        if(Process32FirstW(h,&pe))do{if(!pe.th32ProcessID)continue;HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pe.th32ProcessID);if(!p)continue;
            FILETIME born{},end{},k{},u{};bool ok=GetProcessTimes(p,&born,&end,&k,&u);CloseHandle(p);if(!ok)continue;
            const auto ticks=bits(k)+bits(u),start=bits(born);seen[pe.th32ProcessID]={start,ticks};auto old=lastPids.find(pe.th32ProcessID);
            if(old==lastPids.end()||old->second.first!=start||ticks<old->second.second)continue;
            wstring n=pe.szExeFile;if(n.size()>4&&!_wcsicmp(n.c_str()+n.size()-4,L".exe"))n.resize(n.size()-4);delta[n]+=ticks-old->second.second;
        }while(Process32NextW(h,&pe));CloseHandle(h);vector<CpuRow> rows;
        if(systemTotal&&total>systemTotal){for(auto& [n,count]:delta){double f=std::clamp(100.*count/(total-systemTotal),0.,100.);if(f>=.045)rows.push_back({n,f});}
            std::sort(rows.begin(),rows.end(),[](auto& a,auto& b){return a.percent>b.percent;});if(rows.size()>32)rows.resize(32);}
        static ULONGLONG lastIdle=0;double overall=systemTotal&&total>systemTotal&&bits(idle)>=lastIdle?100.*(1.-double(bits(idle)-lastIdle)/(total-systemTotal)):-1;
        systemTotal=total;lastIdle=bits(idle);lastPids=std::move(seen);{std::lock_guard lock(mx);cpu=std::clamp(overall,-1.,100.);rank=std::move(rows);}
    }
    void Work(){
        std::unique_lock lock(mx);
        while(!stop){
            const auto now=GetTickCount64();bool watch=accept,rankOn=now<rankUntil;
            if(!watch&&!rankOn){lastWall=0;lastApp.clear();lastPids.clear();systemTotal=0;cv.wait(lock,[&]{return stop||accept||GetTickCount64()<rankUntil;});continue;}
            lock.unlock();if(rankOn)Cpu();auto app=watch?Foreground():wstring();auto local=today();lock.lock();
            if(watch&&accept){auto elapsed=lastWall&&now>=lastWall?now-lastWall:0;
                if(elapsed>0&&elapsed<=10000&&!app.empty()&&app==lastApp){int seconds=int(elapsed/1000);if(seconds>0)time[key(local)][local.wHour][app]+=seconds;}
                lastWall=now;lastApp=std::move(app);int cutoff=shift(key(local),-6);while(!time.empty()&&time.begin()->first<cutoff)time.erase(time.begin());
                if(now-lastSave>60000){lastSave=now;lock.unlock();Save();lock.lock();}}
            cv.wait_for(lock,std::chrono::seconds(3),[&]{return stop||accept!=watch;});
        }
        bool save=accept;lock.unlock();if(save)Save();
    }
};
Meter& meter(){static Meter value;return value;}
int total(const Meter::Day& d){int n=0;for(auto& hour:d)for(auto& row:hour)n+=row.second;return n;}
struct DialogValue{wstring label,title,value,clock;bool event=false,existing=false,deleted=false,allDay=false;};
INT_PTR CALLBACK EditProc(HWND h,UINT msg,WPARAM w,LPARAM l){
    auto* d=reinterpret_cast<DialogValue*>(GetWindowLongPtrW(h,DWLP_USER));
    if(msg==WM_INITDIALOG){d=reinterpret_cast<DialogValue*>(l);SetWindowLongPtrW(h,DWLP_USER,reinterpret_cast<LONG_PTR>(d));SetWindowTextW(h,d->label.c_str());
        auto child=[&](const wchar_t* cls,const wstring& text,DWORD s,int x,int y,int wi,int he,int id){
            HWND c=CreateWindowExW(!wcscmp(cls,L"EDIT")?WS_EX_CLIENTEDGE:0,cls,text.c_str(),WS_CHILD|WS_VISIBLE|s,x,y,wi,he,h,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
            SendMessageW(c,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),TRUE);return c;};
        child(L"STATIC",d->title,0,14,13,300,18,0);
        HWND edit=child(L"EDIT",d->value,WS_TABSTOP|ES_AUTOHSCROLL,14,34,308,27,101);SendMessageW(edit,EM_SETLIMITTEXT,120,0);
        if(d->event){child(L"STATIC",L"시작 시각 (HH:MM)",0,14,71,143,18,0);child(L"EDIT",d->clock,WS_TABSTOP|ES_AUTOHSCROLL,162,65,78,27,102);}
        int y=d->event?103:74;
        if(d->existing)child(L"BUTTON",L"삭제",WS_TABSTOP,14,y,66,26,104);
        child(L"BUTTON",L"취소",WS_TABSTOP,153,y,80,26,IDCANCEL);child(L"BUTTON",L"저장",WS_TABSTOP|BS_DEFPUSHBUTTON,242,y,80,26,IDOK);
        SetFocus(edit);return FALSE;
    }
    if(msg==WM_CLOSE){EndDialog(h,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND&&d){
        if(LOWORD(w)==104 && d->existing){
            if(MessageBoxW(h,loc::T(L"이 기기의 목록에서 이 일정을 삭제할까요?").c_str(),loc::Fill(L"로컬 일정").c_str(),MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES){d->deleted=true;EndDialog(h,IDOK);}return TRUE;
        }
        if(LOWORD(w)==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}if(LOWORD(w)==IDOK){
        wchar_t t[128]{},b[28]{};GetDlgItemTextW(h,101,t,128);GetDlgItemTextW(h,102,b,28);wstring val=trim(t),tm=trim(b);if(val.empty())return TRUE;
        auto digit=[](wchar_t c){return c>=L'0'&&c<=L'9';};
        if(d->event && !(d->allDay&&tm.empty()) && (tm.size()!=5||tm[2]!=L':'||!digit(tm[0])||!digit(tm[1])||!digit(tm[3])||!digit(tm[4])||std::stoi(tm.substr(0,2))>23||std::stoi(tm.substr(3))>59))return TRUE;
        d->value=val;d->clock=tm;EndDialog(h,IDOK);return TRUE;}}
    return FALSE;
}
bool stamp(const wstring& keyName,const wstring& raw,int& d,int& minute,bool& all){
    all=raw.size()==8;if(!all && raw.size()!=15 && raw.size()!=16)return false;
    if(!all && (raw[8]!=L'T'||(raw.size()==16&&raw.back()!=L'Z')))return false;
    auto num=[&](size_t start,size_t count){int n=0;for(size_t i=start;i<start+count;++i){if(raw[i]<L'0'||raw[i]>L'9')return -1;n=n*10+int(raw[i]-L'0');}return n;};
    d=num(0,8);if(!validDate(d))return false;minute=0;if(all)return true;
    auto dt=date(d);int hour=num(9,2),mm=num(11,2),ss=num(13,2);if(hour<0||hour>=24||mm<0||mm>=60||ss<0||ss>=60)return false;
    dt.wHour=WORD(hour);dt.wMinute=WORD(mm);dt.wSecond=WORD(ss);bool utc=raw.size()==16;
    auto at=keyName.find(L"TZID=");if(at!=wstring::npos){auto id=keyName.substr(at+5);id=id.substr(0,id.find(L';'));if(id.size()>1&&id.front()==L'"'&&id.back()==L'"')id=id.substr(1,id.size()-2);
        static const std::map<wstring,wstring> aliases={{L"Asia/Seoul",L"Korea Standard Time"},{L"Asia/Tokyo",L"Tokyo Standard Time"},{L"Asia/Shanghai",L"China Standard Time"},
            {L"America/Los_Angeles",L"Pacific Standard Time"},{L"America/New_York",L"Eastern Standard Time"},{L"America/Chicago",L"Central Standard Time"},
            {L"Europe/London",L"GMT Standard Time"},{L"Europe/Paris",L"Romance Standard Time"},{L"Etc/UTC",L"UTC"}};
        if(auto it=aliases.find(id);it!=aliases.end())id=it->second;DYNAMIC_TIME_ZONE_INFORMATION zone{};bool ok=false;
        for(DWORD i=0;EnumDynamicTimeZoneInformation(i,&zone)==ERROR_SUCCESS;++i){if(id!=zone.TimeZoneKeyName)continue;SYSTEMTIME converted{};
            if(!TzSpecificLocalTimeToSystemTimeEx(&zone,&dt,&converted))return false;dt=converted;ok=true;break;}
        if(!ok)return false;utc=true;
    }
    if(utc){SYSTEMTIME local{};if(!SystemTimeToTzSpecificLocalTimeEx(nullptr,&dt,&local))return false;dt=local;}
    d=key(dt);minute=dt.wHour*60+dt.wMinute;return true;
}
wstring unescape(const wstring& s){wstring r;for(size_t i=0;i<s.size();++i){if(s[i]==L'\\'&&i+1<s.size()){
    wchar_t c=s[++i];r+=c==L'N'||c==L'n'?L' ':c;
}else r+=s[i];}return trim(r);}
vector<Agenda> parseIcs(const wstring& raw,int& skipped){
    vector<wstring> lines;for(size_t i=0;i<raw.size();){auto end=raw.find(L'\n',i);if(end==wstring::npos)end=raw.size();auto line=raw.substr(i,end-i);if(!line.empty()&&line.back()==L'\r')line.pop_back();
        if(!line.empty()&&(line.front()==L' '||line.front()==L'\t')&&!lines.empty())lines.back()+=line.substr(1);else lines.push_back(std::move(line));i=end+1;}
    vector<Agenda> result;Agenda a;bool inside=false,unsupported=false,dated=false;int nested=0;
    for(auto& line:lines){
        if(line==L"BEGIN:VEVENT"){if(inside){++skipped;}inside=true;unsupported=dated=false;nested=0;a={};continue;}
        if(!inside)continue;
        if(line==L"END:VEVENT"){if(!unsupported&&dated&&!a.title.empty()&&result.size()<1000)result.push_back(a);else ++skipped;inside=false;continue;}
        if(line.starts_with(L"BEGIN:")){++nested;continue;}if(line.starts_with(L"END:")&&nested){--nested;continue;}if(nested)continue;
        auto i=line.find(L':');if(i==wstring::npos)continue;auto k=line.substr(0,i),v=line.substr(i+1),prop=k.substr(0,k.find(L';'));
        if(prop==L"DTSTART")dated=stamp(k,v,a.day,a.minute,a.all);
        else if(prop==L"SUMMARY")a.title=unescape(v);
        else if(prop==L"RRULE"||prop==L"RDATE"||prop==L"RECURRENCE-ID"||(prop==L"STATUS"&&v==L"CANCELLED"))unsupported=true;
        else if(prop==L"DTEND"){int endD=0,m=0;bool all=false;
            if(stamp(k,v,endD,m,all)&&dated&&(endD==a.day||(a.all&&endD==shift(a.day,1))))a.end=m;
            else unsupported=true;}
    }
    return result;
}
void Import(HWND owner){
    wchar_t f[MAX_PATH]{};OPENFILENAMEW opt{sizeof(opt)};opt.hwndOwner=owner;opt.lpstrFilter=L"캘린더 일정 (*.ics)\0*.ics\0\0";opt.lpstrFile=f;opt.nMaxFile=MAX_PATH;opt.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
    if(!GetOpenFileNameW(&opt))return;
    HANDLE h=CreateFileW(f,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE){Note(L"파일을 열 수 없습니다");return;}
    LARGE_INTEGER size{};bool bounded=GetFileSizeEx(h,&size)&&size.QuadPart>0&&size.QuadPart<=2*1024*1024;std::string bytes;DWORD got=0;
    if(bounded){bytes.resize(size_t(size.QuadPart));bounded=ReadFile(h,bytes.data(),DWORD(bytes.size()),&got,nullptr)&&got==bytes.size();}CloseHandle(h);
    if(!bounded){Note(L"2MB 이하의 ICS 파일을 선택해 주세요");return;}
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),nullptr,0);if(n<=0){Note(L"UTF-8 ICS 파일이 아닙니다");return;}
    wstring text(n,0);MultiByteToWideChar(CP_UTF8,0,bytes.data(),int(bytes.size()),text.data(),n);int skipped=0,added=0;auto incoming=parseIcs(text,skipped);
    if(!LoadAgenda()){Note(L"일정 저장소를 읽을 수 없습니다");return;}auto next=events;
    for(const auto& a:incoming){bool dup=std::any_of(next.begin(),next.end(),[&](auto& old){return a.day==old.day&&a.minute==old.minute&&a.title==old.title&&a.all==old.all;});
        if(!dup&&next.size()<1000){next.push_back(a);++added;}}
    if(added&&!SaveAgenda(next)){Note(L"일정을 저장하지 못했습니다");return;}
    if(added){sortAgenda(next);events=std::move(next);selected=incoming.front().day;agendaPage=linePage=0;}
    Note(skipped?loc::Fill(L"{}개 추가 · 반복·미지원 {}개 제외",{std::to_wstring(added),std::to_wstring(skipped)}):loc::Fill(L"{}개 추가",{std::to_wstring(added)}));
}
struct Paint{
    ID2D1DeviceContext* c;float w;Com<ID2D1SolidColorBrush> b;
    D2D1_COLOR_F white{},soft{},line{},cyan{},violet{},mint{};
    bool darkInk=false;
    Paint(ID2D1DeviceContext* ctx,float width,D2D1_COLOR_F foreground):c(ctx),w(width){
        white=soft=line=foreground;
        soft.a=.67f;
        line.a=.18f;
        darkInk=foreground.r+foreground.g+foreground.b < 1.5f;
        const bool light=darkInk;
        cyan=D2D1::ColorF(light?0x1765B5:0x80B9FA);
        violet=cyan;
        mint=D2D1::ColorF(light?0x267857:0x8AC9A8);
        c->CreateSolidColorBrush(white,b.Put());
    }
    void box(float x,float y,float x2,float y2,float rad,D2D1_COLOR_F col){if(!b||x2<=x||y2<=y)return;b->SetColor(col);c->FillRoundedRectangle(D2D1::RoundedRect({x,y,x2,y2},rad,rad),b.Get());}
    void txt(const wstring& text,float x,float y,float x2,float y2,float size,D2D1_COLOR_F col,bool bold=false,Align align=Align::Leading){if(x2>x)draw::Label(c,text,size,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,align,{x,y,x2,y2},col,false);}
    void head(const wchar_t* title,const char* glyph){glyphs::Draw(c,glyph,white,{25,23},16);txt(title,42,9,w-42,37,14,white,true);}
    void icon(const char* label,float x,float y,D2D1_COLOR_F col,float size=14){glyphs::Draw(c,label,col,{x,y},size);}
    void rule(float y){box(16,y,w-16,y+1,0,line);}
    void dot(float x,float y,float radius,D2D1_COLOR_F col){if(!b)return;b->SetColor(col);c->FillEllipse(D2D1::Ellipse({x,y},radius,radius),b.Get());}
    void row(const wstring& text,float y,float x=19){txt(text,x,y,w-18,y+24,13,white);}
};
struct Line{int minute;wstring title,sub;int type;};
vector<Line> Lines(int d){
    vector<Line> v;for(auto* e:ForDay(d))v.push_back({e->all?0:e->minute,e->title,e->all?L"하루 종일":L"로컬 일정",0});
    for(auto& t:done)if(t.day==d)v.push_back({t.minute,t.text,L"완료한 할 일",1});
    auto& m=meter();std::lock_guard lock(m.mx);if(auto it=m.time.find(d);it!=m.time.end())for(int h=0;h<24;++h){
        const auto& cell=it->second[h];int sum=0,best=0;wstring lead;for(auto& [app,sec]:cell){sum+=sec;if(sec>best){best=sec;lead=app;}}
        if(sum>0)v.push_back({h*60,lead,loc::Fill(L"이 시간대 사용 · {}",{span(sum)}),2});
    }
    std::stable_sort(v.begin(),v.end(),[](auto& a,auto& b){return a.minute<b.minute;});return v;
}
bool Prompt(HWND owner,DialogValue& d){
    struct alignas(DWORD) Temp{DLGTEMPLATE dlg;WORD menu,cls,title;} t{};
    t.dlg.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;t.dlg.dwExtendedStyle=WS_EX_DLGMODALFRAME;t.dlg.cx=220;t.dlg.cy=d.event?88:70;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.dlg,owner,EditProc,(LPARAM)&d)==IDOK;
}
}
#include "dock/ReferenceLocalWidgets.views.inc"
#include "dock/ReferenceLocalWidgets.qa.inc"

