#pragma once
#include "activity/Activities.h"
#include "ui/LiveActivityView.h"
#include "ui/Loc.h"
#include <algorithm>

namespace otb::companion {
struct Row {
    std::wstring key, title, detail;
    std::string glyph;
    double progress = -1;
    int source = -1;
};

// No device or application polling: system power broadcasts and the host's existing heartbeat refresh this snapshot.
inline std::vector<Row> Rows(const std::vector<activity::Item>& active, const SYSTEM_POWER_STATUS* power) {
    std::vector<Row> out;
    if (power && power->ACLineStatus == 0 && power->BatteryFlag != 255 && !(power->BatteryFlag & 128)) {
        if (power->BatteryLifePercent <= 20) {
            out.push_back({L"power:low",loc::T(L"배터리 부족"),std::to_wstring(power->BatteryLifePercent) + L"%","battery-plain",power->BatteryLifePercent / 100.});
        }
        if (power->SystemStatusFlag == 1)
            out.push_back({L"power:saver", loc::T(L"에너지 절약 모드"), loc::T(L"전력 사용량을 줄이는 중"), "bolt"});
    }
    for (size_t i = 0; i < active.size(); ++i) {
        const auto& item = active[i];
        auto key = activity::Key(item);
        if (std::any_of(out.begin(), out.end(), [&](const Row& r){ return r.key == key; })) continue;
        // The dashboard shows the existence, not the contents, of private codes or notifications.
        if (item.kind == activity::Kind::LoginCode) out.push_back({key, loc::T(L"인증 코드"),loc::T(L"알림"),"notification",-1,int(i)});
        else out.push_back({key, live_view::Title(item), item.notice ? loc::T(L"알림") : live_view::CompactText(item),item.symbol.empty() ? (item.kind==activity::Kind::Timer || item.kind==activity::Kind::Countdown ? "timer" : item.kind==activity::Kind::Transfer ? "folder" : item.kind==activity::Kind::Recording ? "record" : "notification") : item.symbol,item.progress,int(i)});
    }
    return out;
}
// One shared, transient signal from existing Windows endpoint-change events. No extra watcher or history on disk.
inline std::wstring changedOutput;
inline ULONGLONG outputUntil=0;
inline bool OutputChanged(const std::wstring& oldName,const std::wstring& newName,ULONGLONG now){
    if(oldName.empty()||newName.empty()||oldName==newName)return false;
    changedOutput=newName;outputUntil=now+10000;return true;
}
inline bool HasOutput(ULONGLONG now){return !changedOutput.empty()&&now<outputUntil;}
inline std::vector<Row> Current(const std::vector<activity::Item>& active) {
    SYSTEM_POWER_STATUS s{};
    auto rows=Rows(active, GetSystemPowerStatus(&s) ? &s : nullptr);
    const auto now=GetTickCount64();
    if(HasOutput(now))rows.insert(rows.begin(),{L"@audio",loc::T(L"오디오 출력 변경"),changedOutput,"volume",1.-double(outputUntil-now)/10000.});
    return rows;
}
inline size_t Find(const std::vector<Row>& rows,const std::wstring& key) {
    auto it=std::find_if(rows.begin(),rows.end(),[&](const Row& r){return r.key==key;});
    return it==rows.end()?0:size_t(it-rows.begin());
}
}
