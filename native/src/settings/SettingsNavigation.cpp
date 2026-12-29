#include "settings/SettingsWindow.h"
#include "settings/SettingsLayout.h"
#include "settings/SettingsArt.h"
#include "search/SearchText.h"
#include "system/SoftwareUpdate.h"
#include "ui/Glyphs.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"
#include "ui/Loc.h"

#include <algorithm>
#include <sstream>

namespace otb {
using namespace settings;
using namespace settings::layout;
namespace {

void AddWords(const std::wstring& source, std::wstring& text) {
    text += L'\n' + source + L'\n' + loc::T(source);
}

std::wstring Summary(const Section& section) {
    if (section.summaryParts.empty()) return loc::T(section.summary);
    std::wstring summary;
    for (const auto& title : section.summaryParts) {
        if (!summary.empty()) summary += L", ";
        summary += loc::T(title);
    }
    return summary;
}

void BlockWords(const std::vector<Block>& blocks, std::wstring& text) {
    for (const auto& block : blocks) {
        AddWords(block.title, text);
        AddWords(block.detail, text);
        for (const auto& option : block.options)
            AddWords(option, text);
        BlockWords(block.children, text);
    }
}
}

void SettingsWindow::RebuildSearchIndex() {
    searchIndex.clear();
    searchIndex.reserve(sections.size());
    for (const auto& section : sections) {
        std::wstring words;
        AddWords(section.name, words);
        AddWords(Summary(section), words);

        AddWords(PathFor(int(searchIndex.size()), false), words);
        BlockWords(section.blocks, words);
        searchIndex.push_back({searchtext::Fold(loc::T(section.name)), searchtext::Fold(section.name),
                               searchtext::Fold(section.keywords), searchtext::Fold(words), searchtext::Initials(words)});
    }
    settingIndex.clear();
    for (int index = 0; index < int(sections.size()); ++index) {
        const auto& section = sections[size_t(index)];
        std::wstring group;
        auto add = [&](const Block& block, const Block* expander, const std::wstring& title) {
            if (title.empty()) return;
            std::wstring shown = loc::T(title);
            std::wstring place = PathFor(index, true);
            if (!group.empty() && group != section.name && group != title) place += L"  ›  " + loc::T(group);
            if (expander && !expander->title.empty()) place = loc::T(expander->title) + L"  ›  " + place;
            std::wstring words = title + L" " + shown;
            settingIndex.push_back({index, &block, expander, shown, place, searchtext::Fold(words),
                                    searchtext::Fold(place + L" " + section.name + L" " + group + L" " + block.detail + L" " + loc::T(block.detail)),
                                    searchtext::Initials(words)});
        };
        for (const auto& block : section.blocks) {
            if (block.kind == Kind::Heading) {
                group = block.title;
                add(block, nullptr, block.title);
                continue;
            }
            if (block.kind == Kind::Note || block.kind == Kind::Info) continue;
            add(block, nullptr, block.title);
            for (const auto& child : block.children)
                if (child.kind != Kind::Note && child.kind != Kind::Heading) add(child, &block, child.title);
        }
    }
}

void SettingsWindow::MatchSearchTerm(auto& variants) {
    std::vector<std::pair<int, int>> ranked;
    std::wstring whole = searchtext::Fold(query);
    for (int index = 0; index < int(searchIndex.size()); ++index) {
        if (!SectionShown(index))
            continue;
        const auto& entry = searchIndex[size_t(index)];
        int best = 100;
        for (const auto& terms : variants) {
            int rank = 0;
            for (const auto& term : terms) {
                int found = entry.title == term || entry.canonicalTitle == term ? 0 :
                            entry.title.starts_with(term) || entry.canonicalTitle.starts_with(term) ? 1 :
                            entry.title.find(term) != std::wstring::npos || entry.canonicalTitle.find(term) != std::wstring::npos ? 2 :
                            entry.keywords.find(term) != std::wstring::npos ? 3 :
                            entry.words.find(term) != std::wstring::npos ? 4 :
                            entry.initials.find(term) != std::wstring::npos ? 5 : 100;
                rank = std::max(rank, found);
            }
            best = std::min(best, rank);
        }
        if (entry.title == whole || entry.canonicalTitle == whole)
            best = 0;
        if (best < 100) {
            // Equally good title prefixes prefer a category over a more specialised leaf.
            int depth = 0;
            for (int ancestor = sections[size_t(index)].parent; ancestor >= 0; ancestor = sections[size_t(ancestor)].parent)
                ++depth;
            ranked.emplace_back(best * 16 + depth, index);
        }
    }
    std::stable_sort(ranked.begin(), ranked.end());
    for (const auto& [rank, index] : ranked)
        matching.push_back(index);
}

void SettingsWindow::AddSearchHit(auto& variants) {
    // Single settings: every word in the title (best), the title with its page and group, or the title's initials.
    std::vector<std::pair<int, int>> hits;
    for (int index = 0; index < int(settingIndex.size()); ++index) {
        const auto& hit = settingIndex[size_t(index)];
        if (!SectionShown(hit.section)) continue;
        if (hit.block->visible && !hit.block->visible()) continue;
        if (hit.expander && hit.expander->visible && !hit.expander->visible()) continue;
        int best = 100;
        for (const auto& terms : variants) {
            int rank = 0;
            for (const auto& term : terms) {
                int found = hit.folded == term ? 0 : hit.folded.find(term) != std::wstring::npos ? 1 :
                            hit.foldedPlace.find(term) != std::wstring::npos ? 3 :
                            term.size() > 1 && hit.initials.find(term) != std::wstring::npos ? 4 : 100;
                rank = std::max(rank, found);
            }
            best = std::min(best, rank);
        }
        // A monitor override can use the same title as the global setting.
        // A query naming the monitor still matches its own group.
        if (best < 100) hits.emplace_back(2 * best + (hit.expander ? 1 : 0), index);
    }
    std::stable_sort(hits.begin(), hits.end());
    for (const auto& [rank, index] : hits) {
        if (settingMatches.size() >= 40) break;
        settingMatches.push_back(index);
    }
}

void SettingsWindow::RefreshMatches() {
    matching.clear();
    settingMatches.clear();
    if (query.empty()) {
        for (int index = 0; index < int(sections.size()); ++index)
            if (SectionShown(index) && sections[size_t(index)].parent < 0)
                matching.push_back(index);
        return;
    }
    std::vector<std::vector<std::wstring>> variants;
    for (const auto& variant : searchtext::Variants(query)) {
        std::wistringstream words(variant);
        std::vector<std::wstring> terms;
        std::wstring term;
        while (words >> term)
            terms.push_back(searchtext::Fold(term));
        if (!terms.empty())
            variants.push_back(std::move(terms));
    }
    MatchSearchTerm(variants);
    AddSearchHit(variants);
}

void SettingsWindow::Jump(const SettingHit& hit) {
    if (hit.expander) view.expanded.insert(hit.expander);
    const Block* target = hit.block;
    Navigate(hit.section);
    view.locate = target;
    view.locatedTop = view.locatedBottom = -1;
    view.flash = target;
    view.flashTime = 0;
    locating = true;
    locateTries = 0;
    Animate();
}

const std::vector<int>& SettingsWindow::Matches() const {
    return matching;
}

void SettingsWindow::Search() {
    std::wstring next = search.Shown();
    while (!next.empty() && next.front() == L' ')
        next.erase(next.begin());
    while (!next.empty() && next.back() == L' ')
        next.pop_back();
    if (next != query) {
        query = std::move(next);
        listScroll = Tween{};
        RefreshMatches();

    }
    Render();
}

void SettingsWindow::DrawNavigationRow(ID2D1DeviceContext*& context, float& right, auto& painter, float& y) {
    auto entry = [&](int index, float top) {
        const Section& section = sections[size_t(index)];
        const bool active = query.empty() && RootOf(page) == index;
        const auto row = D2D1::RectF(kLeft + 5, top, right - 5, top + kEntry);
        const Key key{&kEntryKey, index + 1};
        painter.Button(row, key, [&] {
            if (active || hover == key)
                Fill(context, D2D1::RectF(row.left, row.top + 2, row.right, row.bottom - 2), 15, palette.accentLight);
            if (active)
                Fill(context, D2D1::RectF(row.left + 2, row.top + 13, row.left + 5.5f, row.bottom - 13), 2.f, BadgeColor(section.icon));
            const float cx = row.left + 25, cy = top + kEntry / 2;
            DrawColorBadge(context, section.icon, D2D1::Point2F(cx, cy), 30.f);
            Words(context, section.name, 14.5f, active ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                  D2D1::RectF(row.left + 48, top + 6, row.right - 10, top + 28), palette.text);
            const auto subtitle = query.empty() ? Summary(section)
                : section.parent < 0 ? Summary(section) : PathFor(index, false);
            Words(context, subtitle, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(row.left + 48, top + 29, row.right - 10, top + 48), palette.muted);
        }, [this, index] { Navigate(index); });
    };
    if (!matching.empty()) {
        const size_t count = query.empty() ? matching.size() : std::min(matching.size(), size_t(3));
        Fill(context, D2D1::RectF(kLeft, y, right, y + count * kEntry + 8), 22, palette.card);
        y += 4;
        for (size_t slot = 0; slot < count; ++slot) {
            const int index = matching[slot];
            entry(index, y);
            y += kEntry;
        }
        y += 12;
    } else if (settingMatches.empty()) {
        Words(context, L"검색 결과가 없습니다", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
              D2D1::RectF(kLeft, y + 16, right, y + 48), palette.muted);
        y += 64;
    }
}

void SettingsWindow::DrawPaletteSearch(ID2D1DeviceContext*& context) {
    // The search at the top of the column, where it is looked for first.
    D2D1_RECT_F pill = D2D1::RectF(kLeft, kBody, 323, kSearchBottom);
    const float mid = (pill.top + pill.bottom) / 2;
    Fill(context, pill, 23, palette.card);
    Stroke(context, pill, 23, focused == &search ? palette.accent : palette.stroke, focused == &search ? 1.4f : .7f);
    glyphs::Draw(context, "search", palette.muted, D2D1::Point2F(pill.left + 30, mid), 18);
    search.Draw(context, D2D1::RectF(77, mid - 10, query.empty() ? 310.f : 284.f, mid + 11), 15, palette.text,
                L"설정 검색 (Ctrl+F)", palette.muted);
    BlockPainter foot(context, palette, view, spots, D2D1::RectF(0, 0, windowWidth, windowHeight));
    Spot spot{pill, {&kSearchKey, 1}, nullptr};
    spot.field = &search;
    spot.name = loc::T(L"설정 검색 (Ctrl+F)");
    foot.AddSpot(spot);
    if (!query.empty()) {
        foot.Button(D2D1::RectF(287, mid - 14, 315, mid + 14), {&kSearchKey, 2}, [&] {
            glyphs::Draw(context, "close", palette.muted, D2D1::Point2F(301, mid), 15);
        }, [this] {
            search.SetText(L"");
            Search();
        });
    }
}

void SettingsWindow::Left(ID2D1DeviceContext* context) {
    const float listBottom = ListBottom();
    D2D1_RECT_F area = D2D1::RectF(kLeft, kListTop, kListRight + 2, listBottom);
    float right = listExtent > listBottom - kListTop ? 319.f : 323.f;
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    BlockPainter painter(context, palette, view, spots, area);
    float y = kListTop - listScroll.value;
    // While searching the list is the results: the pages first (few, and the place to browse), then single settings.
    if (!query.empty() && !matching.empty()) {
        Words(context, L"카테고리", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(43, y, right, y + 19), palette.muted);
        y += 24;
    }

    DrawNavigationRow(context, right, painter, y);
    if (!query.empty() && !settingMatches.empty()) {
        Words(context, L"설정 항목", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(43, y, right, y + 19), palette.muted);
        y += 24;
        Fill(context, D2D1::RectF(kLeft, y, right, y + settingMatches.size() * kEntry + 8), 24, palette.card);
        y += 4;
        for (int slot = 0; slot < int(settingMatches.size()); ++slot) {
            const SettingHit& hit = settingIndex[size_t(settingMatches[size_t(slot)])];
            const float top = y;
            Key key{&kEntryKey, 1000 + slot};
            D2D1_RECT_F shade = D2D1::RectF(kLeft + 8, top + 2, right - 6, top + kEntry - 2);
            painter.Button(D2D1::RectF(kLeft + 4, top, right - 4, top + kEntry), key, [&] {
                if (hover == key) Fill(context, shade, 17, palette.accentLight);
                Words(context, hit.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                      D2D1::RectF(shade.left + 14, top + 5, right - 12, top + 24), palette.text);
                Words(context, hit.place, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(shade.left + 14, top + 29, right - 12, top + 48), palette.muted);
            }, [this, hit] { Jump(hit); });
            y += kEntry;
        }
        y += 16;
    }
    listExtent = y + listScroll.value - kListTop;
    context->PopAxisAlignedClip();
    Edges(context, D2D1::RectF(kLeft, kListTop, right, listBottom), listScroll.value, listExtent);

    DrawPaletteSearch(context);
}

void SettingsWindow::DrawDestinationRow(ID2D1DeviceContext*& context, auto& section, float& y, const float& rowHeight,
    auto& visible, const D2D1_RECT_F& box, auto& painter) {
    Fill(context, box, 24, palette.card);
    y += 6;
    bool first = true;
    for (int index : section.destinations) {
        if (!visible(index)) continue;
        const Section& child = sections[size_t(index)];
        const auto row = D2D1::RectF(box.left + 8, y, box.right - 8, y + rowHeight);
        if (!first) Fill(context, D2D1::RectF(row.left + 14, y, row.right - 14, y + 1), 0, palette.stroke);
        const Key key{&kDestinationKey, index + 1};
        const float mid = y + rowHeight / 2;
        painter.Button(row, key, [&] {
            if (hover == key)
                Fill(context, D2D1::RectF(row.left, row.top + 3, row.right, row.bottom - 3), 14, palette.accentLight);
            DrawColorBadge(context, child.icon, D2D1::Point2F(row.left + 30, mid), 34.f);
            const auto left = row.left + 58;
            const auto textRight = row.right - 42;
            const auto summary = Summary(child);
            if (summary.empty()) {
                Words(context, child.name, 15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                      D2D1::RectF(left, y, textRight, row.bottom), palette.text);
            } else {
                Words(context, child.name, 15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                      D2D1::RectF(left, y + 11, textRight, y + 35), palette.text);
                Words(context, summary, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(left, y + 36, textRight, y + 55), palette.muted);
            }
            glyphs::Draw(context, "chevron", palette.muted, D2D1::Point2F(row.right - 20, mid), 16);
        }, [this, index] { Navigate(index); });
        y += rowHeight;
        first = false;
    }
}

float SettingsWindow::Destinations(ID2D1DeviceContext* context, const Section& section, float y, float right,
                                   std::vector<Spot>& into) {
    if (section.destinations.empty()) return y;
    constexpr float rowHeight = 66;
    const auto visible = [this](int item) { return SectionShown(item); };
    const auto count = std::count_if(section.destinations.begin(), section.destinations.end(), visible);
    if (!count) return y;
    const auto area = D2D1::RectF(kPageLeft, kBody, right, BodyBottom());
    const auto box = D2D1::RectF(kPageLeft, y, right, y + float(count) * rowHeight + 12);
    const auto end = box.bottom + 16;
    if (box.bottom < area.top || box.top > area.bottom) return end;
    BlockPainter painter(context, palette, view, into, area);
    auto body = [&] {
        DrawDestinationRow(context, section, y, rowHeight, visible, box, painter);
    };
    const bool arriving = style::Fluid() && style::Animations() && view.arrival < fluid_look::kArriveSeconds;
    if (arriving) {
        const auto before = into.size();
        fluid_look::Arrive(context, box, 24, view.arrival, body);
        into.resize(before);
    } else {
        body();
    }
    return end;
}

float SettingsWindow::VersionPicker(ID2D1DeviceContext* context, float y, float right, std::vector<Spot>& into) {
    const auto area = D2D1::RectF(kPageLeft, kBody, right, BodyBottom());
    BlockPainter painter(context, palette, view, into, area);
    int version = update::EffectiveUi(prefs.Int("UIVersion", 85));
    int chosen = VersionIndex(version);
    float note = versionPreview ? Paragraph(nullptr, kVersionNotes[chosen], 12, 0, 0, right - kPageLeft - 168, palette.text) : 0;
    float tall = 68 + (versionPreview ? std::max(132.f, note + 24) + 14 : 0);
    Fill(context, D2D1::RectF(kPageLeft, y, right, y + tall), 24, palette.card);
    D2D1_RECT_F combo = D2D1::RectF(kPageLeft + 20, y + 12, right - 74, y + 56);
    std::vector<std::wstring> names(std::begin(kVersionNames), std::begin(kVersionNames) + (update::FluidAvailable() ? 4 : 3));
    painter.ComboBox(combo, &kVersionKey, names, chosen, [this](int index) {
        if (index < 0 || index >= (update::FluidAvailable() ? 4 : 3) || VersionIndex(prefs.Int("UIVersion", 85)) == index)
            return;
        int next = kVersions[index];
        if (!prefs.Edit([next](Json& data) { data.Set("UIVersion", Json::Of(double(next))); })) {
            status = L"설정을 저장하지 못했습니다";
            Render();
            return;
        }
        host.changed("UIVersion");
    });
    D2D1_RECT_F preview = D2D1::RectF(right - 62, y + 12, right - 18, y + 56);
    painter.Button(preview, {&kPreviewKey, 1}, [&] {
        Fill(context, preview, 16, versionPreview || hover == Key{&kPreviewKey, 1} ? palette.accentLight : palette.surface);
        Words(context, versionPreview ? L"접기" : L"보기", 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, preview, palette.text);
    }, [this] {
        versionPreview = !versionPreview;
        listScroll = Tween{};
        Animate();
    });
    if (versionPreview) {
        VersionPreview(context, version, D2D1::RectF(kPageLeft + 20, y + 68, kPageLeft + 150, 0));
        Words(context, L"미리보기", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kPageLeft + 168, y + 68, right - 18, y + 87), palette.muted);
        Paragraph(context, kVersionNotes[chosen], 12, kPageLeft + 168, y + 92, right - kPageLeft - 168, palette.text);
    }
    return y + tall + 16;
}

}  // namespace otb
