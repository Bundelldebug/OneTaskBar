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
    auto load=[&](const std::string& windows,std::int64_t stamp=1798761600) {
        return detail::Decode("claude", "{\"schema\":\"OneTaskBar.ClaudeStatusLine/1\",\"observedAt\":"+
            std::to_string(stamp)+",\"rate_limits\":"+windows+"}",now);
    };
    constexpr auto limits=R"({"five_hour":{"used_percentage":0,"resets_at":1798761700},"seven_day":{"used_percentage":100,"resets_at":1798762500}})";
    const auto valid=load(limits);
    check("Claude status line: real zero, exhausted and reset preserved",valid.observed==now && valid.session.used==0 && valid.week.used==100 && valid.session.reset==now+100);
    check("Claude status line: permits only one available window",
          load(R"({"five_hour":{"used_percentage":25.5,"resets_at":1798761700}})").session.used==25.5 &&
          load(R"({"seven_day":{"used_percentage":25.5,"resets_at":1798761700}})").session.used<0);
    check("Claude status line: stale timestamp, expired and future rejected",load(limits,now-901).stale &&
          !load(limits,now-86401).observed && !load(limits,now+61).observed);
    check("Claude status line: missing, passed or implausible resets not read",
          !load(R"({"five_hour":{"used_percentage":23},"seven_day":{"used_percentage":10,"resets_at":1798761599}})").observed &&
          !load(R"({"five_hour":{"used_percentage":25,"resets_at":1798799999}})").observed);
    check("Claude status line: wrong value types and unused fields not reflected",
          !load(R"({"five_hour":{"used_percentage":101,"resets_at":1798761700},"seven_day":{"used_percentage":"30","resets_at":1798761700}})").observed &&
          !load(R"({"spend_limit":{"used_percentage":60,"resets_at":1798761700}})").observed);
    check("Claude status line: blank and old manually imported schemas ignored",!load("{}").observed &&
          !detail::Decode("claude",R"({"schema":"OneTaskBar.AIUsage/1","service":"claude","observedAt":1798761600,"session":{"usedPercent":15}})",now).observed &&
          !detail::Decode("claude",std::string(16385,'x'),now).observed);
    check("AI catalog: opt-in Claude only, Codex/aggregate import-only keys removed",
          Handles("claude") && !Handles("codex") && !Handles("ai_limits") && !Handles("system") &&
          CompactText(Data{},"claude").find(L"0%")==std::wstring::npos);
    return ok;
}
} // namespace otb::reference_ai
