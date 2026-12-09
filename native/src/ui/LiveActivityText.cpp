#include "ui/LiveActivityView.h"

#include <algorithm>
#include <cmath>

namespace otb::live_view {

std::wstring CompactText(const activity::Item& item) {
    using K = activity::Kind;
    if (item.kind == K::Timer || item.kind == K::Stopwatch || item.kind == K::Recording)
        return activity::Text(item);
    if (item.kind == K::Claude || item.kind == K::Antigravity || item.kind == K::ChatGPT || item.kind == K::Gemini ||
        item.kind == K::Strata || item.kind == K::LMStudio || item.kind == K::OpenCode) {
        activity::Item elapsed;
        elapsed.kind = K::Stopwatch;
        elapsed.seconds = std::isfinite(item.seconds) ? std::max(0.0, item.seconds) : 0;
        return activity::Text(elapsed);
    }
    if (item.notice)
        return activity::Text(item);
    if (!item.detail.empty())
        return item.detail;
    if (std::isfinite(item.progress) && item.progress >= 0)
        return std::to_wstring(int(std::lround(std::clamp(item.progress, 0.0, 1.0) * 100))) + L"%";
    return Title(item);
}

}  // namespace otb::live_view
