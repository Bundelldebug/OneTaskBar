#include "dock/ReferenceAiWidgets.internal.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <shellapi.h>
#include <string_view>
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
#include "dock/ReferenceAiSyncClaude.inl"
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
    if(bytes.empty() || bytes.size()>kMaxBytes || id!="claude")return s;
    if(!BoundedJson(bytes))return s;
    const auto doc=Json::Parse(bytes);
    if(doc["schema"].String()!=L"OneTaskBar.ClaudeStatusLine/1")return s;
    const auto stamp=Count(doc["observedAt"]);
    if(stamp<=0 || stamp>now+60 || now-stamp>24*3600)return s;
    s.observed=stamp;
    s.stale=now-stamp>15*60;
    const auto& r=doc["rate_limits"];
    s.session=ReadWindow(r["five_hour"],"used_percentage","resets_at",now);
    s.week=ReadWindow(r["seven_day"],"used_percentage","resets_at",now);
    if(s.session.reset<=now || s.session.reset>now+18120)s.session={};
    if(s.week.reset<=now || s.week.reset>now+604920)s.week={};
    if(s.session.used<0 && s.week.used<0)return {};
    return s;
}
}
int ClaudeStatusLine(){
    std::string bytes,label;
    if(!ReadStatusLine(bytes))return 0;
    const auto doc=ClaudeProjection(bytes,std::time(nullptr),label);
    if(doc.IsNull() || !WriteStatusLine(SourceFolder(),doc.Serialize()))return 0;
    label+="\r\n";
    DWORD n=0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),label.data(),DWORD(label.size()),&n,nullptr);
    return 0;
}
std::wstring SourceFolder() {return LegacyDataFolder()+L"\\AIUsage";}
bool Handles(const std::string& k){return k=="claude";}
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
            data.claude=detail::Decode("claude",Read(dir+L"\\claude-statusline-v1.json"),data.now);
        }
    }
    out=data;
}
bool OpenSetup() {
    const auto parent=LegacyDataFolder(), dir=SourceFolder();
    if(!SafeDir(parent))return false;
    if(!CreateDirectoryW(dir.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    if(!SafeDir(dir))return false;
    auto create=[&](const wchar_t* name,const std::string& bytes){
        const auto path=dir+L"\\"+name;
        const HANDLE h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_EXISTS;
        DWORD n=0;
        const bool ok=WriteFile(h,bytes.data(),DWORD(bytes.size()),&n,nullptr) && n==bytes.size();
        CloseHandle(h);
        if(!ok)DeleteFileW(path.c_str());
        return ok;
    };
    wchar_t exe[32768]{};
    const auto length=GetModuleFileNameW(nullptr,exe,DWORD(std::size(exe)));
    if(!length || length>=std::size(exe))return false;
    const std::wstring escaped(exe,length);
    if(escaped.find_first_of(L"\"'%!&|<>^$\n\r")!=std::wstring::npos)return false;
    Json command=Json::Object();
    command.Set("type",Json::Of(std::wstring(L"command")));
    command.Set("command",Json::Of(L"\""+escaped+L"\" --claude-statusline"));
    Json settings=Json::Object();
    settings.Set("statusLine",command);
    std::string guide=R"GUIDE(Claude Code live quota

This is a one-time opt-in. No pasted usage data, browser sign-in, keys, or session files.
Merge the statusLine field below into your user
Claude Code settings (~/.claude/settings.json). Never replace the whole settings file.

If you already have a statusLine, do NOT overwrite it. Extend your existing script instead:
read the original stdin once, and pass the unchanged input to the One TaskBar command below
as stdin in addition to your existing formatting. Discard helper stdout if you want to
keep the original appearance. This app never modifies Claude Code settings automatically.

Reopen Claude Code. After its first API response (where supported), the status line
automatically refreshes quota. Either window can be absent. No quota or plan is estimated.
Remove the configured command to disconnect. An old observation displays as stale
after 15 minutes and clears at reset or 24 hours.

https://code.claude.com/docs/en/statusline

)GUIDE";
    guide+=settings.Serialize();
    guide+="\r\n";
    if(!create(L"Claude-Code-connection-v1.txt","\xef\xbb\xbf"+guide))return false;
    return INT_PTR(ShellExecuteW(nullptr,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
}
} // namespace otb::reference_ai
#include "dock/ReferenceAiWidgets.draw.inl"
