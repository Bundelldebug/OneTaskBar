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
};
}  // namespace otb
