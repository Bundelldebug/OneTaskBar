#pragma once
#include <cstdint>
#include <string>

namespace otb {
struct LiveNotification {
    enum class Kind { None, Progress, Alarm, Reminder, Call };
    Kind kind = Kind::None;
    double progress = -1;
    std::wstring title, status;
    std::uint64_t revision = 0;
    bool Ongoing() const { return kind != Kind::None; }
    static LiveNotification Parse(const std::wstring& xml);

private:
    static void ReadLiveProgress(auto& live, auto& reader, bool& complete);
    static LiveNotification ReadToastName(const std::wstring& xml, auto& live, auto& reader);
};
}  // namespace otb
