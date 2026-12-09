#include "dock/ReferenceServiceSync.h"
#include "dock/ReferenceServiceWidgets.h"
#include "ui/Loc.h"
#include <winhttp.h>
#include <wincred.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <mutex>
#include <map>
#include <thread>
#include <string_view>
#include <ctime>
#include <chrono>
#include <optional>
namespace otb::reference_service::sync {
namespace {
struct Request {
    std::wstring host,path,keyHeader,keyPrefix,method=L"GET";
    std::string body;
};
Json Card(std::wstring value,std::wstring subtitle) {
    Json j=Json::Object();
    j.Set("version",Json::Of(1.)); j.Set("value",Json::Of(value)); j.Set("subtitle",Json::Of(subtitle));j.Set("rows",Json::Array());return j;
}
void Row(Json& card,std::wstring label,std::wstring value,std::wstring detail={}) {
    Json r=Json::Object();r.Set("label",Json::Of(label));r.Set("value",Json::Of(value));r.Set("detail",Json::Of(detail));card.MutableMember("rows").Push(std::move(r));
}
std::wstring Text(const Json& j,size_t max=96) {
    auto s=j.String(); if(s.size()>max)s.resize(max);
    for(auto& c:s)if(c<32 || (c>=0x7f && c<=0x9f) || (c>=0x202a&&c<=0x202e) || (c>=0x2066&&c<=0x2069))c=L' ';
    return s;
}
std::wstring Integer(const Json& j) {
    double n=j.Number(-1);if(!std::isfinite(n)||n<0||n>9007199254740991.||std::floor(n)!=n)return {};return std::to_wstring(static_cast<long long>(n));
}
#include "dock/ReferenceBillingProviders.inl"
#include "dock/ReferenceAnalyticsProviders.inl"
bool Part(std::wstring_view v,size_t lim,bool dots=false){
    if(v.empty()||v.size()>lim||v==L"."||v==L"..")return false;
    return std::all_of(v.begin(),v.end(),[&](wchar_t c){return (c>=L'A'&&c<=L'Z')||(c>=L'a'&&c<=L'z')||(c>=L'0'&&c<=L'9')||c==L'-'||(dots&&(c==L'_'||c==L'.'));});
}
bool Build(std::string_view id,const std::wstring& s,Request& q){
    if(id=="github"){
        auto slash=s.find(L'/'); if(slash==s.npos||!Part(s.substr(0,slash),39)||!Part(s.substr(slash+1),100,true))return false;
        q.host=L"api.github.com";q.path=L"/repos/"+s+L"/pulls?state=open&sort=updated&direction=desc&per_page=6";return true;
    }
    if(id=="coins"){
        size_t start=0,count=0;
        for(;;){auto end=s.find(L',',start);if(!Part(s.substr(start,end==s.npos?s.size()-start:end-start),64)||++count>10)return false;if(end==s.npos)break;start=end+1;}
        q.host=L"api.coingecko.com";q.path=L"/api/v3/coins/markets?vs_currency=usd&ids="+s+L"&per_page=10&sparkline=false";q.keyHeader=L"x-cg-demo-api-key";return true;
    }
    return BillingRequest(id,s,q)||AnalyticsRequest(id,s,q);
}
Json Project(std::string_view id,const Json& j){
    if(id=="github"){
        if(j.Type()!=Json::Kind::Array)return {};
        if(j.Items().empty())return Card(L"0 open PRs",L"No open pull requests in this public repository");
        Json card=Card(L"Open pull requests",L"Up to 6 most recently updated 쨌 public repository");
        for(auto& v:j.Items()){
            auto n=Integer(v["number"]),title=Text(v["title"]),date=Text(v["updated_at"],10);
            if(n.empty()||title.empty()||v["state"].String()!=L"open")continue;
            Row(card,title,L"#"+n,date);if(card["rows"].Items().size()==1)card.Set("compact",Json::Of(L"PR #"+n));
            if(card["rows"].Items().size()>=6)break;
        }
        return card["rows"].Items().empty()?Json{}:card;
    }
    if(id=="coins"){
        if(j.Type()!=Json::Kind::Array||j.Items().empty())return {};
        Json card=Card(L"Coin prices",L"USD quotes 쨌 CoinGecko");
        for(auto& v:j.Items()){
            auto name=Text(v["name"],32);double p=v["current_price"].Number(-1);
            if(name.empty()||!std::isfinite(p)||p<0||p>1.e15)continue;
            wchar_t price[64]{},delta[40]{};swprintf(price,64,p>0&&p<.01?L"$%.7g":L"$%.2f",p);
            auto& d=v["price_change_percentage_24h"];
            if(d.Type()==Json::Kind::Number&&std::isfinite(d.Number())&&std::abs(d.Number())<1.e8)swprintf(delta,40,L"24h %+.2f%%",d.Number());
            Row(card,name,price,delta);if(card["rows"].Items().size()==1)card.Set("compact",Json::Of(name+L" "+price));
            if(card["rows"].Items().size()>=10)break;
        }
        return card["rows"].Items().empty()?Json{}:card;
    }
    auto bill=BillingProject(id,j);return !bill.IsNull()?bill:AnalyticsProject(id,j);
}
bool Isolated(){
    // Some native QA modes do not set a data folder. Never read live provider credentials in those runs.
    static const bool probe=[]{
        const std::wstring cmd=GetCommandLineW();
        const auto flags=cmd.find(L" --");if(flags==cmd.npos)return false;
        const auto args=cmd.substr(flags);
        return args.find(L"-test")!=args.npos||args.find(L"-probe")!=args.npos||args.find(L"--probe")!=args.npos
            ||args.find(L"-shot")!=args.npos||args.find(L"--shot")!=args.npos;
    }();
    return probe||GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0)
        ||GetEnvironmentVariableW(L"ONETASKBAR_TEST",nullptr,0)||GetEnvironmentVariableW(L"ONETASKBAR_SHOT",nullptr,0)
        ||GetEnvironmentVariableW(L"ONETASKBAR_PROBE",nullptr,0);
}
std::wstring Canonical(const std::string& id){
    auto s=id.substr(0,id.find("-chart"));return {s.begin(),s.end()};
}
const wchar_t* const SettingsKey=L"Software\\OneTaskBar\\WidgetConnections";
std::wstring CredTarget(const std::string& id){return L"OneTaskBar:Widget:"+Canonical(id);}
struct Config { bool enabled=false; std::wstring selector; };
Config GetConfig(const std::string& id){
    if(Isolated())return {};
    wchar_t buf[320]{};DWORD cb=sizeof(buf);
    if(RegGetValueW(HKEY_CURRENT_USER,SettingsKey,Canonical(id).c_str(),RRF_RT_REG_SZ,nullptr,buf,&cb)!=ERROR_SUCCESS)return {};
    return {true,buf};
}
bool KeyOkay(std::wstring_view k){return k.size()>=1&&k.size()<=1000&&std::all_of(k.begin(),k.end(),[](wchar_t c){return c>32&&c<127;});}
bool ServiceKey(const std::string& id,const std::wstring& k){
    return KeyOkay(k)&&((id!="stripe"&&id!="stripe-chart")||k.starts_with(L"rk_live_")||k.starts_with(L"rk_test_"));
}
void Wipe(std::wstring& s){if(!s.empty())SecureZeroMemory(s.data(),s.size()*sizeof(wchar_t));s.clear();}
bool ReadKey(const std::string& id,std::wstring& key){
    PCREDENTIALW c=nullptr;if(!CredReadW(CredTarget(id).c_str(),CRED_TYPE_GENERIC,0,&c))return false;
    if(c->CredentialBlob && c->CredentialBlobSize>0 && c->CredentialBlobSize<=2000 && !(c->CredentialBlobSize%sizeof(wchar_t)))
        key.assign(reinterpret_cast<const wchar_t*>(c->CredentialBlob),c->CredentialBlobSize/sizeof(wchar_t));
    if(c->CredentialBlob)SecureZeroMemory(c->CredentialBlob,c->CredentialBlobSize);CredFree(c);return ServiceKey(id,key);
}
struct Internet {HINTERNET h{};~Internet(){if(h)WinHttpCloseHandle(h);}};
struct Outcome {Json value;unsigned status=0,retrySeconds=0;};
Outcome Fetch(const std::string& id,const Request& q){
    Outcome result;
    Internet ses{WinHttpOpen(L"OneTaskBar/1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)};if(!ses.h)return result;
    if(!WinHttpSetTimeouts(ses.h,4000,4500,5000,6000))return result;
    Internet conn{WinHttpConnect(ses.h,q.host.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0)};if(!conn.h)return result;
    Internet req{WinHttpOpenRequest(conn.h,q.method.c_str(),q.path.c_str(),nullptr,nullptr,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};if(!req.h)return result;
    DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
    if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))return result;
    bool stripeTest=false;
    std::wstring headers=L"Accept: application/json\r\n";
    if(!q.body.empty())headers+=L"Content-Type: application/json\r\n";
    if(!q.keyHeader.empty()){
        std::wstring key;if(!ReadKey(id,key)){Wipe(key);result.status=401;return result;}
        stripeTest=id=="stripe-chart"&&key.starts_with(L"rk_test_");
        headers.reserve(headers.size()+q.keyHeader.size()+q.keyPrefix.size()+key.size()+8);
        headers+=q.keyHeader;headers+=L": ";headers+=q.keyPrefix;headers+=key;headers+=L"\r\n";Wipe(key);
    }
    const bool sent=WinHttpSendRequest(req.h,headers.c_str(),DWORD(headers.size()),q.body.empty()?WINHTTP_NO_REQUEST_DATA:const_cast<char*>(q.body.data()),DWORD(q.body.size()),DWORD(q.body.size()),0);
    Wipe(headers);
    if(!sent||!WinHttpReceiveResponse(req.h,nullptr))return result;
    DWORD code=0,size=sizeof(code);
    if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&size,nullptr))return result;
    result.status=code;
    if(code!=200){
        DWORD retry=0;size=sizeof(retry);
        if(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_RETRY_AFTER|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&retry,&size,nullptr))result.retrySeconds=retry;
        else{
            SYSTEMTIME target{};size=sizeof(target);
            if(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_RETRY_AFTER|WINHTTP_QUERY_FLAG_SYSTEMTIME,nullptr,&target,&size,nullptr)){
                FILETIME due{},now{};GetSystemTimeAsFileTime(&now);
                auto ticks=[](const FILETIME& v){return (ULONGLONG(v.dwHighDateTime)<<32)|v.dwLowDateTime;};
                if(SystemTimeToFileTime(&target,&due)&&ticks(due)>ticks(now))
                    result.retrySeconds=unsigned(std::min<ULONGLONG>((ticks(due)-ticks(now)+9999999)/10000000,0xffffffffULL));
            }
        }
        if(id=="github"&&code==403&&!result.retrySeconds){
            DWORD left=1,until=0;size=sizeof(left);
            if(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_CUSTOM|WINHTTP_QUERY_FLAG_NUMBER,L"X-RateLimit-Remaining",&left,&size,nullptr)&&!left){
                size=sizeof(until);const auto now=std::time(nullptr);
                if(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_CUSTOM|WINHTTP_QUERY_FLAG_NUMBER,L"X-RateLimit-Reset",&until,&size,nullptr)&&now>=0&&until>now)
                    result.retrySeconds=unsigned(until-now);
            }
        }
        return result;
    }
    std::string bytes;char block[16384];DWORD got=0;const auto start=GetTickCount64();
    while(WinHttpReadData(req.h,block,sizeof(block),&got)){
        if(!got){result.value=Project(id,Json::Parse(bytes));
            if(stripeTest&&!result.value.IsNull()){
                auto value=result.value["value"].String();result.value.Set("value",Json::Of(L"Test · "+value));
                result.value.Set("compact",Json::Of(L"Test · "+value));
            }break;}
        if(bytes.size()+got>1024*1024||GetTickCount64()-start>12000)break;
        bytes.append(block,got);
    }
    return result;
}
#include "dock/ReferenceServiceScheduler.inl"
#include "dock/ReferenceServiceConnect.inl"
} // namespace
bool Enabled(const std::string& source){return !Isolated()&&Find(source)&&GetConfig(source).enabled;}
bool Configure(const std::string& source,HWND parent){return !Isolated()&&Find(source)&&ShowConnect(source,parent);}
Json Poll(const std::string& id){return CachedPoll(id);}
bool Check(std::string& report){
    bool good=true;auto test=[&](bool b,const char* what){report+=(b?"PASS ":"FAIL ")+std::string(what)+"\n";good&=b;};Request q;
    test(Build("github",L"octocat/Hello-World",q)&&q.host==L"api.github.com"&&q.keyHeader.empty(),"Public GitHub is anonymous on a fixed host");
    test(!Build("github",L"zz/../r",q)&&!Build("github",L"somewhere.example/a",q)&&!Build("coins",L"x&api_key=wrong",q),"Repository and coin selectors cannot inject hosts or parameters");
    const auto github=Project("github",Json::Parse(R"([{"state":"open","title":"Test change","number":42,"updated_at":"2026-01-02"}])"));
    test(github["compact"].String()==L"PR #42" && Project("github",Json::Array())["value"].String()==L"0 open PRs","GitHub PR and empty list are distinct from errors");
    test(Project("coins",Json::Parse(R"([{"name":"Bitcoin","current_price":120.45,"price_change_percentage_24h":0}])"))["compact"].String()==L"Bitcoin $120.45","CoinGecko real prices; zero change retained");
    test(Backoff(1,0)>=60000&&Backoff(3,0)>Backoff(1,0)&&Backoff(1,900)>=900000,"Backoff grows; provider Retry-After honored");
    Slot flow;constexpr ULONGLONG at=1000000;
    Apply(flow,{Card(L"Observed",L"Test") ,200,0},at,"github");
    test(flow.goodAt==at && flow.due==at+120000 && !flow.view["as_of"].String().empty(),"First-party success schedules normal refresh");
    Apply(flow,{{},429,600},at+120000,"github");
    test(flow.view["stale"].Bool()&&flow.goodAt==at&&flow.due>=at+720000,"Quota cooldown shows stale last success");
    Apply(flow,{{},401,0},at+180000,"github");
    test(!flow.goodAt&&flow.view["value"].IsNull(),"Revoking provider access clears last private value");
    test(!ServiceKey("stripe",L"sk_test_mock")&&ServiceKey("stripe",L"rk_test_mock"),"Reject unrestricted Stripe keys");
    bool b=BillingCheck(report);bool a=AnalyticsCheck(report);return good&&b&&a;
}
}
