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
}

void SettingsWindow::RefreshMatches() {
    matching.clear();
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
    D2D1_RECT_F area = D2D1::RectF(kLeft, kBody, kListRight + 2, kListBottom);
    float right = listExtent > kListBottom - kBody ? 319.f : 323.f;
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    BlockPainter painter(context, palette, view, spots, area);
    float y = kBody - listScroll.value;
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
    } else {
        Words(context, L"검색 결과가 없습니다", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
              D2D1::RectF(kLeft, y + 16, right, y + 48), palette.muted);
        y += 64;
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
    listExtent = y + listScroll.value - kBody;
    context->PopAxisAlignedClip();
    Edges(context, D2D1::RectF(kLeft, kBody, right, kListBottom), listScroll.value, listExtent);

    D2D1_RECT_F pill = D2D1::RectF(kLeft, 674, 323, kBodyBottom);
    Fill(context, pill, 23, palette.card);
    Stroke(context, pill, 23, palette.stroke, .7f);
    glyphs::Draw(context, "search", palette.muted, D2D1::Point2F(pill.left + 30, 697), 18);
    search.Draw(context, D2D1::RectF(77, 687, query.empty() ? 310.f : 284.f, 708), 15, palette.text, L"설정 검색", palette.muted);
    BlockPainter foot(context, palette, view, spots, D2D1::RectF(0, 0, kWidth, kHeight));
    Spot spot{pill, {&kSearchKey, 1}, nullptr};
    spot.field = &search;
    foot.AddSpot(spot);
    if (!query.empty()) {
        foot.Button(D2D1::RectF(287, 683, 315, 711), {&kSearchKey, 2}, [&] {
            glyphs::Draw(context, "close", palette.muted, D2D1::Point2F(301, 697), 15);
        }, [this] {
            search.SetText(L"");
            Search();
        });
    }
}

}  // namespace otb
