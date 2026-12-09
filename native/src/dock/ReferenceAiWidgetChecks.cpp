#include "dock/ReferenceAiWidgets.internal.h"
#include "core/Json.h"
#include <shellapi.h>
#include <algorithm>
#include <ctime>

namespace otb::reference_ai {
namespace {
Data Demo(std::int64_t now) {
    Data d;
    d.now=now;
    d.sample=true;
    d.codex.observed=d.claude.observed=d.deepseek.observed=now;
    d.codex.plan=L"Plus";
    d.codex.session={23,now+6720};d.codex.week={49,now+205200};
    d.codex.today={4,62100,17300,12400};
    d.claude.plan=L"Pro";
    d.claude.session={18,now+9900};d.claude.week={64,now+82400};
    d.claude.daily={9,11,8,14,6,12,4};
    d.deepseek.balance=3.72;d.deepseek.currency=L"USD";
    return d;
}
}
bool Fixture(Data& d){
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return false;
    int n=0;
    auto args=CommandLineToArgvW(GetCommandLineW(),&n);
    bool allowed=false;
    if(args){
        for(int i=1;i<n;i++){
            const std::wstring s=args[i];
            if(s.starts_with(L"--") && (s.ends_with(L"-test") || s.ends_with(L"-shot") || s.ends_with(L"-probe"))){allowed=true;break;}
        }
        LocalFree(args);
    }
    if(allowed)d=Demo(std::time(nullptr));
    return allowed;
}
bool Check(std::string& report){
    bool ok=true;
    auto check=[&](const char* name,bool pass) {
        if(!report.empty() && report.back()!='\n')report+='\n';
        report+=pass?"PASS ":"FAIL ";
        report+=name;
        report+='\n';
        ok=ok&&pass;
    };
    const std::int64_t now=1798761600;
    auto doc=[&](const std::string& id,const std::string& fields,std::int64_t stamp=1798761600){
        return "{\"schema\":\"OneTaskBar.AIUsage/1\",\"service\":\""+id+"\",\"observedAt\":"+std::to_string(stamp)+fields+"}";
    };
    auto load=[&](const std::string& id,const std::string& fields,std::int64_t stamp=1798761600){return detail::Decode(id,doc(id,fields,stamp),now);};
    auto primary=load("codex",R"(,"session":{"usedPercent":0},"week":{"usedPercent":100},"plan":"Plus")");
    check("AI quota: real zeros, exhausted versus unknown",primary.observed==now && primary.session.used==0 && primary.week.used==100 && primary.plan==L"Plus" && primary.balance<0);
    check("AI quota: absent data never becomes 0%",load("claude","").week.used<0 && load("claude","").session.used<0);
    check("AI quota: no credential/service fallback",!detail::Decode("codex",doc("claude",""),now).observed &&
          !detail::Decode("codex",R"({"session":{"usedPercent":20}})",now).observed && !detail::Decode("codex",std::string(16385,'x'),now).observed);
    check("AI quota: stale timestamp indicated, expired and future rejected",load("claude","",now-901).stale &&
          !load("claude","",now-86401).observed && !load("claude","",now+61).observed);
    check("AI quota: passed reset not assumed to refill",load("codex",R"(,"week":{"usedPercent":20,"resetAt":1798761599})").week.used<0);
    check("AI quota: out-of-range and nonnumeric values absent",load("codex",R"(,"session":{"usedPercent":101},"week":{"usedPercent":"30"})").week.used<0 &&
          load("codex",R"(,"session":{"usedPercent":101})").session.used<0);
    const auto c=load("claude",R"(,"rate_limits":{"five_hour":{"used_percentage":25.5,"resets_at":1798761700},"seven_day":{"used_percentage":63}})");
    check("Claude: supports selectively exported status line",c.session.used==25.5 && c.week.used==63 && c.session.reset==now+100);
    auto x=load("codex",R"(,"rateLimits":{"primary":{"usedPercent":5,"windowDurationMins":300},"secondary":{"usedPercent":21,"windowDurationMins":10080}})");
    check("Codex: exact 5-hour and weekly provider windows",x.session.used==5 && x.week.used==21 &&
          load("codex",R"(,"rateLimits":{"primary":{"usedPercent":10,"windowDurationMins":15}})").session.used<0);
    const auto day=detail::Day(now);std::string today(day.begin(),day.end());
    auto t=load("codex",",\"today\":{\"date\":\""+today+"\",\"sessions\":0,\"input\":40,\"cachedInput\":10,\"output\":7}").today;
    check("Codex: cached tokens included in input, not counted twice",t.sessions==0 && t.input+t.output==47 && (t.input-t.cached)+t.cached+t.output==47);
    check("Codex: invalid cache count not displayed",load("codex",",\"today\":{\"date\":\""+today+"\",\"input\":20,\"cachedInput\":25}").today.cached<0);
    check("Codex: previous day's numbers are not today's usage",load("codex",R"(,"today":{"date":"2020-01-01","sessions":4})").today.sessions<0);
    const auto hist=load("claude",",\"daily\":{\"endingOn\":\""+today+"\",\"percentOfWeek\":[null,0,5,101,20,7,3]}");
    check("Claude: history distinguishes missing from zero",hist.daily[0]<0 && hist.daily[1]==0 && hist.daily[2]==5 && hist.daily[3]<0);
    auto ds=load("deepseek",R"(,"balance":0,"currency":"USD")");
    check("DeepSeek: currency and real zero required",ds.balance==0 && ds.currency==L"USD" && load("deepseek",R"(,"balance":2,"currency":"XYZ")").balance<0 &&
          load("deepseek","").balance<0);
    check("AI limits: unknown free-form plan never shown",load("claude",R"(,"plan":"personal@example.invalid")").plan.empty());
    const auto demo=Demo(now);
    check("AI limits: three independent catalog forms",Handles("claude") && Handles("codex") && Handles("ai_limits") && !Handles("system") &&
          Height("codex")>Height("claude") && CompactText(demo,"codex").find(L"77%")!=std::wstring::npos &&
          CompactText(Data{},"claude").find(L"0%")==std::wstring::npos);
    return ok;
}
} // namespace otb::reference_ai
