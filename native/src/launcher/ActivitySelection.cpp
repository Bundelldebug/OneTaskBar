#include "launcher/ActivityChips.h"

#include "ui/GlassMenu.h"

namespace otb {
void ActivityChips::OpenAny(int index) {
    if (index < 0 || index >= int(items.size())) return;
    const auto selected = activity::Key(items[index]);
    preferredKey = selected;
    Refresh();
    if (!items.empty() && activity::Key(items.front()) == selected) Open(0);
}

void ActivityChips::ShowList() {
    std::vector<GlassMenuItem> entries;
    std::vector<std::wstring> keys;
    for (const auto& item : items) {
        const auto title = item.notice ? item.notice->app : activity::Title(item.kind);
        entries.push_back({int(entries.size() + 1), title + L" · " + activity::Text(item)});
        keys.push_back(activity::Key(item));
    }
    if (entries.empty()) return;
    POINT at{};
    GetCursorPos(&at);
    const int selected = glass_menu::Run(entries, at) - 1;
    if (selected < 0 || selected >= int(keys.size())) return;
    Refresh();
    for (size_t i = 0; i < items.size(); ++i) {
        if (activity::Key(items[i]) == keys[size_t(selected)]) {
            OpenAny(int(i));
            return;
        }
    }
}
}  // namespace otb
