#include "dock/ReferenceAiWidgets.internal.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <shellapi.h>
#include "core/Json.h"
#include "shell/Pins.h"

namespace otb::reference_ai {
namespace {
constexpr size_t kMaxBytes=16384;
constexpr std::int64_t kMaxNumber=1000000000000000LL;
std::int64_t Count(const Json& j) {
    const double n=j.Number(-1);
    return std::isfinite(n) && n>=0 && n<=double(kMaxNumber) && std::floor(n)==n ? static_cast<std::int64_t>(n) : -1;
}
double Pct(const Json& j) {
    const double n=j.Number(-1);
    return std::isfinite(n) && n>=0 && n<=100 ? n : -1;
}
Window ReadWindow(const Json& node,const char* amount,const char* reset,std::int64_t now) {
    Window out;
    out.used=Pct(node[amount]);
    if (out.used<0) return {};
    if (!node[reset].IsNull()) {
        out.reset=Count(node[reset]);
        if(out.reset<=now || out.reset>now+8*86400) return {}; // A passed reset is not evidence of a full allowance.
    }
    return out;
}
bool LocalDrive(const std::wstring& s) {
    if(s.size()<3 || s[1]!=L':' || (s[2]!=L'\\' && s[2]!=L'/')) return false;
    const auto drive=s.substr(0,3);
    return GetDriveTypeW(drive.c_str())==DRIVE_FIXED;
}
bool SafeDir(const std::wstring& base) {
    if(!LocalDrive(base)) return false;
    // Do not traverse a symlink/junction to an unrelated or network location.
    std::filesystem::path cursor=std::filesystem::path(base).root_path();
    for(const auto& part:std::filesystem::path(base).relative_path()) {
        if(part==L".." || part==L".") return false;
        cursor/=part;
        const DWORD a=GetFileAttributesW(cursor.c_str());
        if(a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY) || (a&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    }
    return true;
}
std::string Read(const std::wstring& path) {
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(h==INVALID_HANDLE_VALUE)return {};
    BY_HANDLE_FILE_INFORMATION info{};
    std::string result;
    if(GetFileType(h)==FILE_TYPE_DISK && GetFileInformationByHandle(h,&info) &&
       !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) && info.nNumberOfLinks==1 &&
       !info.nFileSizeHigh && info.nFileSizeLow>0 && info.nFileSizeLow<=kMaxBytes) {
        result.resize(info.nFileSizeLow);
        DWORD got=0;
        if(!ReadFile(h,result.data(),info.nFileSizeLow,&got,nullptr) || got!=info.nFileSizeLow)result.clear();
    }
    CloseHandle(h);
    return result;
}
bool EmptyOrKnownPlan(const std::wstring& s) {
    for(const auto* p:{L"Free",L"Go",L"Plus",L"Pro",L"Max",L"Max 5x",L"Max 20x",L"Team",L"Business",L"Enterprise",L"Edu",L"Ultra"}) {
        if(!_wcsicmp(s.c_str(),p))return true;
    }
    return false;
}
}
namespace detail {
std::wstring Day(std::int64_t time) {
    std::time_t t=static_cast<std::time_t>(time);
    std::tm tm{};
    wchar_t result[16]{};
    return localtime_s(&tm,&t)==0 && std::wcsftime(result,16,L"%Y-%m-%d",&tm) ? result : L"";
}
bool IsLocalFolder(const std::wstring& folder){return SafeDir(folder);}
Service Decode(const std::string& id,const std::string& bytes,std::int64_t now) {
    Service s;
    if(bytes.empty() || bytes.size()>kMaxBytes || (id!="codex" && id!="claude" && id!="deepseek"))return s;
    const auto doc=Json::Parse(bytes);
    if(doc["schema"].String()!=L"OneTaskBar.AIUsage/1" || doc["service"].String()!=std::wstring(id.begin(),id.end()))return s;
    const auto stamp=Count(doc["observedAt"]);
    if(stamp<=0 || stamp>now+60 || now-stamp>24*3600)return s;
    s.observed=stamp;
    s.stale=now-stamp>15*60;
    if(id=="deepseek"){
        const double n=doc["balance"].Number(-1);
        const auto currency=doc["currency"].String();
        if(std::isfinite(n) && n>=0 && n<=1e10 && (currency==L"USD" || currency==L"CNY")){
            s.balance=n;
            s.currency=currency;
        }
        return s;
    }
    auto plan=doc["plan"].String();
    if(EmptyOrKnownPlan(plan))s.plan=std::move(plan);
    s.session=ReadWindow(doc["session"],"usedPercent","resetAt",now);
    s.week=ReadWindow(doc["week"],"usedPercent","resetAt",now);
    // Optional *projected* official provider fields: don't look through a full session or status-line payload.
    if(id=="claude"){
        const auto& r=doc["rate_limits"];
        if(doc["session"].IsNull())s.session=ReadWindow(r["five_hour"],"used_percentage","resets_at",now);
        if(doc["week"].IsNull())s.week=ReadWindow(r["seven_day"],"used_percentage","resets_at",now);
    }
    if(id=="codex"){
        const auto& r=doc["rateLimits"];
        if(doc["session"].IsNull() && Count(r["primary"]["windowDurationMins"])==300)
            s.session=ReadWindow(r["primary"],"usedPercent","resetsAt",now);
        if(doc["week"].IsNull() && Count(r["secondary"]["windowDurationMins"])==10080)
            s.week=ReadWindow(r["secondary"],"usedPercent","resetsAt",now);
    }
    const auto day=Day(now);
    const auto& today=doc["today"];
    if(id=="codex" && !day.empty() && today["date"].String()==day){
        s.today.sessions=Count(today["sessions"]);
        s.today.input=Count(today["input"]);
        s.today.cached=Count(today["cachedInput"]);
        s.today.output=Count(today["output"]);
        if(s.today.input<0 || s.today.cached>s.today.input)s.today.cached=-1;
    }
    const auto& history=doc["daily"];
    if(id=="claude" && !day.empty() && history["endingOn"].String()==day && history["percentOfWeek"].Items().size()==7){
        for(size_t i=0;i<7;++i)s.daily[i]=Pct(history["percentOfWeek"].Items()[i]);
    }
    return s;
}
}
std::wstring SourceFolder() {return LegacyDataFolder()+L"\\AIUsage";}
bool Handles(const std::string& k){return k=="codex" || k=="claude" || k=="ai_limits";}
void Refresh(Data& out){
    static Data data;
    static ULONGLONG last=0;
    const auto tick=GetTickCount64();
    if(!last || tick-last>=5000){
        last=tick;
        data={};
        data.now=std::time(nullptr);
        const auto dir=SourceFolder();
        if(SafeDir(dir)){
            data.codex=detail::Decode("codex",Read(dir+L"\\codex.json"),data.now);
            data.claude=detail::Decode("claude",Read(dir+L"\\claude.json"),data.now);
            data.deepseek=detail::Decode("deepseek",Read(dir+L"\\deepseek.json"),data.now);
        }
    }
    out=data;
}
bool OpenSetup() {
    const auto parent=LegacyDataFolder(), dir=SourceFolder();
    if(!SafeDir(parent))return false;
    if(!CreateDirectoryW(dir.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    if(!SafeDir(dir))return false;
    const auto path=dir+L"\\AI-usage-setup.txt";
    // Never replace an edited guide or follow links. This is the only writing path, and is user-initiated.
    HANDLE h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h!=INVALID_HANDLE_VALUE){
        static constexpr char guide[]=R"OTB(One TaskBar | AI usage / AI 사용량 연결

이 폴더의 codex.json, claude.json, deepseek.json 파일만 읽습니다. 로그인 정보, 채팅 기록, API 키는 넣지 마세요.
아래 형식으로 본인이 확인한 최신 수치만 내보내세요. 파일을 삭제하면 연결이 해제됩니다.
All sources are optional, local-only snapshots. No automatic sign-in, API calls, keys or chat logs.
Every file needs schema="OneTaskBar.AIUsage/1", service (codex, claude, deepseek), and observedAt (Unix UTC seconds).
Use the timestamp of the actual measurement, NOT the file-copy time. No facts? Omit that field. No sample numbers are installed.
Values over 15 minutes old are marked stale; data over 24 hours old disappear. Expired windows do not become 0%.

Codex / Claude: export session and week objects with usedPercent (0..100) and optional resetAt (UTC seconds).
Example PowerShell for a value YOU read in the provider's usage panel just now:
  $usage = [double](Read-Host 'Claude : percent USED for this session')
  @{schema='OneTaskBar.AIUsage/1';service='claude';observedAt=[DateTimeOffset]::UtcNow.ToUnixTimeSeconds();session=@{usedPercent=$usage}} | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 -LiteralPath .\claude.json
For Codex, use 'codex' and .\codex.json. Never translate context-window %, token count, or API RPM into plan quota.

Optional authorized producers:
- Claude Code status line: from an existing opt-in status line export ONLY rate_limits.five_hour and rate_limits.seven_day
  (used_percentage, resets_at), under rate_limits in the wrapper above. Do not export the full input or reconfigure the status line.
  https://code.claude.com/docs/en/statusline
- Codex app-server: if your own client already receives rateLimits, export ONLY primary/secondary with usedPercent, resetsAt,
  and windowDurationMins (300 or 10080). No session files or auth.json are read by One TaskBar.
  https://developers.openai.com/codex/app-server/
- Codex today (optional): today={date:'YYYY-MM-DD', sessions:count, input:count, cachedInput:count, output:count}.
  Use local date; input must INCLUDE cachedInput; total is input+output. Only export counts, never prompts.
- Claude daily (optional): daily={endingOn:'YYYY-MM-DD',percentOfWeek:[...]}. Seven local days oldest-first, last=today.
  Each number is that day's measured consumption as % of the SAME weekly allocation. Use null for missing days.
- DeepSeek (optional, ONLY if you have an authorized balance): export balance and currency ("USD" or "CNY").
  An explicit zero is valid; absent data never imply zero. No currency conversion, automatic payment, or API lookup.
- Optional plan labels include Pro, Plus, Max, etc. Other text is not shown.
Write a temporary JSON file then replace the final file atomically. Max 16 KiB per local regular file.
)OTB";
        static constexpr unsigned char bom[]={0xef,0xbb,0xbf};
        DWORD n=0;
        const bool ok=WriteFile(h,bom,sizeof(bom),&n,nullptr) && n==sizeof(bom) &&
                      WriteFile(h,guide,DWORD(sizeof(guide)-1),&n,nullptr) && n==sizeof(guide)-1;
        CloseHandle(h);
        if(!ok)return false;
    }else if(GetLastError()!=ERROR_FILE_EXISTS)return false;
    return INT_PTR(ShellExecuteW(nullptr,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
}
} // namespace otb::reference_ai
#include "dock/ReferenceAiWidgets.draw.inl"
