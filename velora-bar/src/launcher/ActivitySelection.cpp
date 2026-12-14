#include "launcher/ActivityChips.h"

#include <algorithm>
#include "ui/GlassMenu.h"

namespace otb {
void ActivityChips::OpenAny(int index) {
    const auto all = Ordered();
    if (index < 0 || index >= int(all.size())) return;
    OpenKey(activity::Key(all[size_t(index)]));
}

void ActivityChips::OpenKey(const std::wstring& key) {
    const auto all = Ordered();
    if (std::none_of(all.begin(), all.end(), [&](const auto& item) { return activity::Key(item) == key; })) return;
    preferredKey = key;
    if (stack) selected = mediaPresent && mediaPresent() ? 1 : 0;
    Refresh();
    for (size_t i = 0; i < items.size(); ++i) {
        if (activity::Key(items[i]) != key) continue;
        Open(int(i));
        return;
    }
}

void ActivityChips::ShowList() {
    std::vector<GlassMenuItem> entries;
    std::vector<std::wstring> keys;
    for (const auto& item : Ordered()) {
        const auto title = item.notice ? item.notice->app : activity::Title(item.kind);
        entries.push_back({int(entries.size() + 1), title + L" · " + activity::Text(item)});
        keys.push_back(activity::Key(item));
    }
    if (entries.empty()) return;
    POINT at{};
    GetCursorPos(&at);
    const int selected = glass_menu::Run(entries, at) - 1;
    if (selected < 0 || selected >= int(keys.size())) return;
    OpenKey(keys[size_t(selected)]);
}
}  // namespace otb
