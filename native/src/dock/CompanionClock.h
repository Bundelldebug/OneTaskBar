#pragma once
#include <algorithm>
#include <string>
#include "ui/Draw.h"
#include "ui/Loc.h"

namespace otb::companion_clock {
constexpr float kTimeSize=14.f,kDateSize=12.5f;
inline std::wstring Time(const SYSTEMTIME& now) {
    wchar_t value[48]{};
    GetTimeFormatEx(loc::Locale(),0,&now,L"HH':'mm':'ss",value,48);
    return value;
}
inline std::wstring Date(const SYSTEMTIME& now) {
    wchar_t value[96]{};
    GetDateFormatEx(loc::Locale(),0,&now,L"yyyy'-'MM'-'dd ddd",value,96,nullptr);
    return value;
}
inline float TimeWidth() {
    static const float width=draw::TextWidth(L"88:88:88",kTimeSize,DWRITE_FONT_WEIGHT_SEMI_BOLD);
    return width;
}
inline float DateWidth() {
    // Reserve the widest local weekday once, so the real status part doesn't shift at midnight.
    static int language=-1;
    static float width=0;
    if(language!=loc::Which()) {
        language=loc::Which();
        float weekday=0;
        for(WORD day=1;day<=7;++day) {
            SYSTEMTIME sample{};
            sample.wYear=2088;sample.wMonth=8;sample.wDay=day;
            wchar_t name[64]{};
            GetDateFormatEx(loc::Locale(),0,&sample,L"ddd",name,64,nullptr);
            weekday=std::max(weekday,draw::TextWidth(name,kDateSize,DWRITE_FONT_WEIGHT_SEMI_BOLD));
        }
        width=draw::TextWidth(L"8888-88-88 ",kDateSize,DWRITE_FONT_WEIGHT_SEMI_BOLD)+weekday+10.f;
    }
    return width;
}
}  // namespace otb::companion_clock
