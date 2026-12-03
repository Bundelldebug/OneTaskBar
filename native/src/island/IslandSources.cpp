#include "island/Island.h"

#include <algorithm>
#include "ui/GlassMenu.h"
#include "ui/Loc.h"
#include "ui/MediaCard.h"
#include "system/AudioWatcher.h"

namespace otb {
Island::Source Island::ItemSource(const activity::Item& item) {
    const auto kind = item.kind == activity::Kind::Recording ? Source::Recording : item.kind == activity::Kind::Timer ? Source::Timer :
                      item.kind == activity::Kind::Stopwatch ? Source::Stopwatch : Source::External;
    return Source(kind, activity::Key(item));
}
const activity::Item* Island::Activity(Source source) const {
    for (const auto& item : activities) {
        const auto kind = item.kind == activity::Kind::Recording ? Source::Recording : item.kind == activity::Kind::Timer ? Source::Timer :
                          item.kind == activity::Kind::Stopwatch ? Source::Stopwatch : Source::External;
        if (kind != source.kind) continue;
        const auto& key = source.Key();
        if (key.empty() || (!item.key.empty() && key == item.key)) return &item;
        // Native probe/recording entries use the same fixed fallback keys as activity::Key, without allocating during paint.
        const wchar_t* native = item.kind == activity::Kind::Recording ? L"native:0" : item.kind == activity::Kind::Timer ? L"native:1" :
                                item.kind == activity::Kind::Stopwatch ? L"native:2" : L"native:3";
        if (item.key.empty() && key == native) return &item;
    }
    return nullptr;
}
bool Island::Present(Source source) const {
    if (source == Source::Media) return media.active && !media.title.empty();
    return Activity(source) != nullptr;
}
std::vector<Island::Source> Island::Ordered() const {
    std::vector<Source> list;
    for (const auto& item : activities) list.push_back(ItemSource(item));
    if (Present(Source::Media)) list.emplace_back(Source::Media);
    return list;
}
std::vector<Island::Source> Island::Sources() const {
    auto list = Ordered();
    const auto selected = std::find_if(list.begin(), list.end(), [&](const auto& source) {
        return source.kind == preferred.kind && (preferred.Key().empty() || preferred.Key() == source.Key());
    });
    if (selected != list.end()) std::rotate(list.begin(), selected, selected + 1);
    return list;
}
void Island::ReadDeck(Source selected) {
    deckSources = Ordered();
    const auto found = std::find(deckSources.begin(), deckSources.end(), selected);
    if (found != deckSources.end()) std::rotate(deckSources.begin(), found, found + 1);
    deckDevice = audio ? audio->DeviceName() : media.title;
    for (auto& cached : deckText) if (!Present(cached.source)) cached = DeckText{};
}
void Island::SelectSource(Source source, bool expanded) {
    if (!Present(source)) return;
    preferred = source;
    if (expanded) Present(Content{Kind::Card, 0, false, source}, 0);
    Rearrange();
}
void Island::StepDeck(int side) {
    const auto list = Ordered();
    if (list.size() < 2) return;
    const auto found = std::find(list.begin(), list.end(), content.source);
    const int at = found == list.end() ? 0 : int(found - list.begin());
    SelectSource(list[size_t((at + side + int(list.size())) % int(list.size()))], true);
}
void Island::SourceList() {
    const auto list = Ordered();
    std::vector<GlassMenuItem> rows;
    for (const auto& source : list) {
        const auto* item = Activity(source);
        const auto label = source == Source::Media ? media.title : item ?
                           (item->notice ? item->notice->app : loc::T(activity::Title(item->kind))) + L" · " + activity::Text(*item) : L"";
        rows.push_back({int(rows.size() + 1), label});
    }
    if (rows.empty()) return;
    POINT point{};
    GetCursorPos(&point);
    const int selected = glass_menu::Run(rows, point) - 1;
    if (selected >= 0 && selected < int(list.size())) SelectSource(list[size_t(selected)], true);
}
void Island::OpenSource(Source source) {
    if (!Present(source)) return;
    if (source == Source::Media) {
        const auto app = media.appId;
        SetExpanded(false);
        if (probeOpenMedia) probeOpenMedia(app);
        else if (!fixedProbe) MediaCard::OpenApp(app);
    } else if (const auto* item = Activity(source)) {
        const auto copy = *item;
        SetExpanded(false);
        if (probeOpenMedia) probeOpenMedia(copy.notice ? copy.notice->appId : L"Microsoft.WindowsAlarms_8wekyb3d8bbwe!App");
        else if (!fixedProbe) activity::OpenItem(copy);
    }
}
}  // namespace otb
