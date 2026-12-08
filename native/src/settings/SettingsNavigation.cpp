#include "settings/SettingsWindow.h"
#include "settings/SettingsLayout.h"
#include "settings/SettingsArt.h"
#include "search/SearchText.h"
#include "system/SoftwareUpdate.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"

#include <algorithm>
#include <sstream>

namespace otb {
using namespace settings;
using namespace settings::layout;
namespace {

constexpr UINT32 colors[] = {0x3478FD, 0x7868CF, 0x36956E, 0xC67729};

void AddWords(const std::wstring& source, std::wstring& text) {
    text += L'\n' + source + L'\n' + loc::T(source);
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
        AddWords(section.summary, words);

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
            std::wstring place = loc::T(section.name) + (group.empty() || group == title ? L"" : L"  ›  " + loc::T(group));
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

void SettingsWindow::RefreshMatches() {
    matching.clear();
    settingMatches.clear();
    if (query.empty()) {
        for (int index = 0; index < int(sections.size()); ++index)
            if (SectionShown(index))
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
                            entry.title.find(term) != std::wstring::npos || entry.canonicalTitle.find(term) != std::wstring::npos ? 1 :
                            entry.keywords.find(term) != std::wstring::npos ? 2 :
                            entry.words.find(term) != std::wstring::npos ? 3 :
                            entry.initials.find(term) != std::wstring::npos ? 4 : 100;
                rank = std::max(rank, found);
            }
            best = std::min(best, rank);
        }
        if (entry.title == whole || entry.canonicalTitle == whole)
            best = 0;
        if (best < 100)
            ranked.emplace_back(best, index);
    }
    std::stable_sort(ranked.begin(), ranked.end());
    for (const auto& [rank, index] : ranked)
        matching.push_back(index);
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
        if (best < 100) hits.emplace_back(best, index);
    }
    std::stable_sort(hits.begin(), hits.end());
    for (const auto& [rank, index] : hits) {
        if (settingMatches.size() >= 40) break;
        settingMatches.push_back(index);
    }
}

void SettingsWindow::Jump(const SettingHit& hit) {
    if (hit.expander) view.expanded.insert(hit.expander);
    const Block* target = hit.expander && !hit.block->title.empty() ? hit.block : hit.block;
    Choose(hit.section);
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
        if (!query.empty() && !matching.empty() && page != matching.front()) {
            Choose(matching.front());
            return;
        }
    }
    Render();
}

void SettingsWindow::Left(ID2D1DeviceContext* context) {
    D2D1_RECT_F area = D2D1::RectF(kLeft, kListTop, kListRight + 2, kListBottom);
    float right = listExtent > kListBottom - kListTop ? 319.f : 323.f;
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    BlockPainter painter(context, palette, view, spots, area);
    float y = kListTop - listScroll.value;
    // While searching the list is the results: the pages first (few, and the place to browse), then single settings.
    if (!query.empty() && !matching.empty()) {
        Words(context, L"카테고리", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(43, y, right, y + 19), palette.muted);
        y += 24;
    }
    if (query.empty()) {
    Words(context, L"UI 버전", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(43, y, right, y + 19), palette.muted);
    y += 26;
    int version = update::EffectiveUi(prefs.Int("UIVersion", 85));
    int chosen = VersionIndex(version);
    float note = versionPreview ? Paragraph(nullptr, kVersionNotes[chosen], 12, 0, 0, right - 195, palette.text) : 0;
    float tall = 68 + (versionPreview ? std::max(132.f, note + 24) + 14 : 0);
    Fill(context, D2D1::RectF(kLeft, y, right, y + tall), 24, palette.card);
    D2D1_RECT_F combo = D2D1::RectF(47, y + 12, right - 74, y + 56);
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
        VersionPreview(context, version, D2D1::RectF(47, y + 68, 177, 0));
        Words(context, L"미리보기", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(195, y + 68, right - 18, y + 87), palette.muted);
        Paragraph(context, kVersionNotes[chosen], 12, 195, y + 92, right - 195, palette.text);
    }
    y += tall + 12;
    }

    auto entry = [&](int index, float top) {
        const Section& section = sections[size_t(index)];
        int color = index % 4;
        D2D1_RECT_F shade = D2D1::RectF(kLeft + 8, top + 2, right - 6, top + kEntry - 2);
        Key key{&kEntryKey, index + 1};
        painter.Button(D2D1::RectF(kLeft + 4, top, right - 4, top + kEntry), key, [&] {
            if (index == page || hover == key)
                Fill(context, shade, 17, palette.accentLight);
            float cx = shade.left + 19, cy = top + kEntry / 2;
            Disc(context, cx, cy, 14, Rgb(colors[color]));
            glyphs::Draw(context, section.icon, palette.white, D2D1::Point2F(cx, cy), 17);
            Words(context, section.name, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                  D2D1::RectF(shade.left + 43, top + 4, right - 12, top + 24), palette.text);
            Words(context, section.summary, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(shade.left + 43, top + 25, right - 12, top + 39), palette.muted);
        }, [this, index] { Choose(index); });
    };
    if (!matching.empty()) {
        Fill(context, D2D1::RectF(kLeft, y, right, y + matching.size() * kEntry + 8), 24, palette.card);
        y += 4;
        for (int index : matching) {
            entry(index, y);
            y += kEntry;
        }
        y += 12;
    } else if (settingMatches.empty()) {
        Words(context, L"검색 결과가 없습니다", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
              D2D1::RectF(kLeft, y + 16, right, y + 48), palette.muted);
        y += 64;
    }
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
                if (hover == key || slot == 0) Fill(context, shade, 17, palette.accentLight);
                Words(context, hit.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                      D2D1::RectF(shade.left + 14, top + 5, right - 12, top + 24), palette.text);
                Words(context, hit.place, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(shade.left + 14, top + 25, right - 12, top + 39), palette.muted);
            }, [this, hit] { Jump(hit); });
            y += kEntry;
        }
        y += 16;
    }
    if (query.empty()) {
        D2D1_RECT_F exit = D2D1::RectF(kLeft, y + 8, right, y + 64);
        painter.Button(exit, {&kExitKey, 2}, [&] {
            Fill(context, exit, 20, hover == Key{&kExitKey, 2} ? palette.accentLight : palette.card);
            glyphs::Draw(context, "power", palette.red, D2D1::Point2F(exit.left + 29, exit.top + 28), 21);
            Words(context, L"One TaskBar 종료", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                  D2D1::RectF(exit.left + 51, exit.top + 8, exit.right - 10, exit.top + 29), palette.red);
            Words(context, L"Windows 작업표시줄을 복원합니다", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(exit.left + 51, exit.top + 30, exit.right - 10, exit.bottom - 5), palette.muted);
        }, [] { PostQuitMessage(0); });
        y += 64;
    }
    listExtent = y + listScroll.value - kListTop;
    context->PopAxisAlignedClip();
    Edges(context, D2D1::RectF(kLeft, kListTop, right, kListBottom), listScroll.value, listExtent);

    // The search at the top of the column, where it is looked for first.
    D2D1_RECT_F pill = D2D1::RectF(kLeft, kBody, 323, kSearchBottom);
    const float mid = (pill.top + pill.bottom) / 2;
    Fill(context, pill, 23, palette.card);
    Stroke(context, pill, 23, focused == &search ? palette.accent : palette.stroke, focused == &search ? 1.4f : .7f);
    glyphs::Draw(context, "search", palette.muted, D2D1::Point2F(pill.left + 30, mid), 18);
    search.Draw(context, D2D1::RectF(77, mid - 10, query.empty() ? 310.f : 284.f, mid + 11), 15, palette.text,
                L"설정 검색 (Ctrl+F)", palette.muted);
    BlockPainter foot(context, palette, view, spots, D2D1::RectF(0, 0, kWidth, kHeight));
    Spot spot{pill, {&kSearchKey, 1}, nullptr};
    spot.field = &search;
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

}  // namespace otb
