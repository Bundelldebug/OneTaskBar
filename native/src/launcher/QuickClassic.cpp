// The UI 8.5 quick settings (QuickWindow with Modern off): grouped sections between the header and footer of
// QuickPanel: the Wi-Fi / Bluetooth pair, the action circles (one row, unfolding to all), brightness with dark mode,
// volume with mute, the condensed media player and two rows of shortcuts, in the order of Data\layout.json.
#include <algorithm>
#include <climits>
#include <cmath>

#include "core/Json.h"
#include "gfx/Colours.h"
#include "launcher/QuickPanel.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/PillSlider.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

D2D1_COLOR_F Card() { return D2D1::ColorF(colour::kWhite, 0x18 / 255.f); }
D2D1_COLOR_F Inactive() { return D2D1::ColorF(colour::kBlack, 0x2A / 255.f); }
D2D1_COLOR_F White() { return D2D1::ColorF(colour::kControlWhite); }
D2D1_COLOR_F OnLight() { return D2D1::ColorF(colour::kDarkInk); }
D2D1_COLOR_F Ink() { return D2D1::ColorF(colour::kWhite); }
D2D1_COLOR_F Soft() { return D2D1::ColorF(colour::kClassicMuted); }

constexpr float kSectionGap = 10, kPairGap = 10;

struct Item {
    const wchar_t* key;
    const char* icon;
    const wchar_t* title;
};
// The action circles of the C# QuickWindow, in its order.
const Item kActions[] = {
    {L"mute", "volume", L"음소거"},          {L"theme", "moon", L"다크 모드"},           {L"dnd", "dnd", L"방해 금지"},
    {L"efficiency", "leaf", L"전력 절약"},   {L"awake", "window", L"화면 유지"},          {L"wifi", "wifi", L"Wi-Fi"},
    {L"bluetooth", "bluetooth", L"블루투스"}, {L"animations", "play", L"독 애니메이션"},   {L"startup", "startup", L"자동 실행"},
    {L"slider-scroll", "scroll", L"스크롤 조절"},
};

// LayoutStore.Arrange: the saved keys first, in their order; the rest keep theirs.
std::vector<std::wstring> Arrange(const Json& saved, const char* scope, std::vector<std::wstring> keys) {
    std::vector<std::wstring> order;
    for (const auto& key : saved[scope].Items()) order.push_back(key.String());
    auto rank = [&](const std::wstring& key) {
        auto at = std::find(order.begin(), order.end(), key);
        return at == order.end() ? INT_MAX : int(at - order.begin());
    };
    std::stable_sort(keys.begin(), keys.end(), [&](const std::wstring& a, const std::wstring& b) { return rank(a) < rank(b); });
    return keys;
}

}  // namespace

void QuickPanel::LoadClassic() {
    Json saved = Json::ReadFile(LegacyDataFolder() + L"\\layout.json");
    sections = Arrange(saved, "quick.sections", {L"connections", L"actions", L"brightness", L"volume", L"media", L"shortcuts", L"utilities"});
    connections = Arrange(saved, "quick.connections", {L"wifi", L"bluetooth"});
    std::vector<std::wstring> actions;
    for (const auto& item : kActions) actions.push_back(item.key);
    circles = Arrange(saved, "quick.actions", actions);
    shortcuts = Arrange(saved, "quick.shortcuts", {L"devices", L"focus"});
    // QuickToggleSize: how many columns and rows show while folded.
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    columns = std::clamp(int(settings["QuickToggleColumns"].Number(4)), 1, 4);
    rows = std::clamp(int(settings["QuickToggleRows"].Number(1)), 1, 5);
    budsShortcut = settings["QuickGalaxyBuds"].Bool(false);
}

void QuickPanel::DrawClassicConnections(ID2D1DeviceContext*& context, auto& fill, auto& disc, auto& action, auto& half,
    float& y) {
    // Connection: a 43 circle (the radio) and the name over its state (the page).
    for (size_t i = 0; i < connections.size() && i < 2; ++i) {
        bool isWifi = connections[i] == L"wifi";
        D2D1_RECT_F card = half(i, y, 62);
        fill(card, 31, Card());
        float cx = card.left + 10 + 21.5f, cy = y + 31;
        D2D1_RECT_F words = D2D1::RectF(card.left + 55, y + 9, card.right - 7, y + 53);
        Press(context, action(connections[i], false), words, [&] {
            std::wstring caption = Caption(connections[i]);
            Label(context, isWifi ? L"Wi-Fi" : L"블루투스", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                  D2D1::RectF(words.left + 7, words.top + 4, words.right, words.top + 24), Ink(), false, true);
            Label(context, caption, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(words.left + 7, words.top + 24, words.right, words.top + 40), Soft(), false, true);
        });
        Press(context, action(connections[i], true), D2D1::RectF(cx - 21.5f, cy - 21.5f, cx + 21.5f, cy + 21.5f), [&] {
            bool on = On(connections[i]);
            disc(cx, cy, 21.5f, on ? White() : Inactive());
            glyphs::Draw(context, isWifi ? "wifi" : "bluetooth", on ? OnLight() : Ink(), D2D1::Point2F(cx, cy), 20);
        });
    }
}

void QuickPanel::DrawClassicVolume(ID2D1DeviceContext*& context, float& inner, float& left, auto& fill, auto& disc,
    auto& action, float& actionHeight, float& y) {
    float cardWidth = expanded ? inner : inner * columns / 4;
    D2D1_RECT_F card = D2D1::RectF(left, y, left + cardWidth, y + actionHeight);
    fill(card, std::min(34.f, std::min(cardWidth, actionHeight) / 2), Card());
    int perRow = expanded ? 4 : columns;
    size_t count = expanded ? circles.size() : std::min<size_t>(circles.size(), size_t(columns) * rows);
    float gridLeft = card.left + 7, gridWidth = cardWidth - 14, gridTop = y + 7;
    float cellHeight = expanded ? 70.f : (actionHeight - 18) / rows;
    for (size_t i = 0; i < count; ++i) {
        const Item* item = nullptr;
        for (const auto& each : kActions)
            if (circles[i] == each.key) item = &each;
        if (!item) continue;
        float cx = gridLeft + gridWidth / perRow * (i % perRow + .5f);
        float cy = gridTop + cellHeight * (i / perRow) + (expanded ? 22.5f : cellHeight / 2);
        Press(context, action(circles[i], true), D2D1::RectF(cx - 21.5f, cy - 21.5f, cx + 21.5f, cy + 21.5f), [&] {
            bool on = On(circles[i]);
            disc(cx, cy, 21.5f, on ? White() : Inactive());
            std::string glyph = circles[i] == L"mute" && (muted || volume <= 0) ? "mute" : item->icon;
            glyphs::Draw(context, glyph, on ? OnLight() : Ink(), D2D1::Point2F(cx, cy), 20);
        });
        if (expanded)
            Label(context, item->title, 10.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                  D2D1::RectF(cx - gridWidth / 8, cy + 26.5f, cx + gridWidth / 8, cy + 41), Soft(), false, true);
    }
    float mid = (card.left + card.right) / 2;
    D2D1_RECT_F handle = D2D1::RectF(mid - 34, card.bottom - 11, mid + 34, card.bottom);
    Press(context, kExpand, handle, [&] { fill(D2D1::RectF(mid - 14, card.bottom - 7, mid + 14, card.bottom - 4), 1.5f, D2D1::ColorF(colour::kControlWhite, 0x70 / 255.f)); });
}

void QuickPanel::DrawClassicSliderSection(ID2D1DeviceContext*& context, float& left, float& right, auto& fill, auto& disc,
    auto& action, float& y, auto& section) {
    // SliderRow: a card (margin 12 9) with the 44 slider, 8, and a 44 circle in a 52 column.
    bool isVolume = section == L"volume";
    fill(D2D1::RectF(left, y, right, y + 62), 31, Card());
    D2D1_RECT_F slider = D2D1::RectF(left + 12, y + 9, right - 12 - 52 - 8, y + 53);
    sliderRects[isVolume ? 1 : 0] = slider;
    Spot(isVolume ? kVolume : kBrightness, slider);
    const char* glyph = isVolume ? (muted || volume <= 0 ? "mute" : volume <= 33 ? "volume-low" : "volume") : "brightness";
    DrawClassicSlider(context, slider, isVolume ? (muted ? 0 : volume) : std::max(0, light), glyph,
                      isVolume && !muted && volume > 0 && audio ? audio->DeviceName() : std::wstring());
    float cx = right - 12 - 22, cy = y + 31;
    std::wstring key = isVolume ? L"mute" : L"theme";
    Press(context, action(key, true), D2D1::RectF(cx - 22, cy - 22, cx + 22, cy + 22), [&] {
        // The mute circle is white while sound plays; the theme circle while the app is dark.
        bool white = isVolume ? !(muted || volume <= 0) : On(L"theme");
        disc(cx, cy, 22, white ? White() : Inactive());
        glyphs::Draw(context, isVolume ? (white ? "volume" : "mute") : (white ? "moon" : "brightness"), white ? OnLight() : Ink(),
                     D2D1::Point2F(cx, cy), 20);
    });
}

void QuickPanel::DrawClassicDevices(auto& wide, auto& half, float& y) {
    for (size_t i = 0; i < shortcuts.size() && i < 2; ++i) {
        bool devices = shortcuts[i] == L"devices";
        if (devices && budsShortcut) wide(L"buds", "headphones", L"Galaxy Buds", half(i, y, 59));
        else wide(devices ? L"devices" : L"windows", devices ? "devices" : "windows-settings", devices ? L"주변 기기 연결" : L"Windows 설정", half(i, y, 59));
    }
}

void QuickPanel::MeasureClassicBoard(ID2D1DeviceContext*& context, float& boardTop, float& boardBottom, auto& heightOf) {
    boardHeight = 0;
    for (const auto& key : sections) boardHeight += heightOf(key);
    viewHeight = boardBottom - boardTop;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, boardHeight - viewHeight));
    context->PushAxisAlignedClip(D2D1::RectF(0, boardTop, width, boardBottom), D2D1_ANTIALIAS_MODE_ALIASED);
}

void QuickPanel::DrawClassicLabel(ID2D1DeviceContext*& context, auto& action, const std::wstring& key, const char*& icon,
    const wchar_t*& title, const D2D1_RECT_F& box) {
    Press(context, action(key, false), box, [&] {
        float words = TextWidth(title, 11, DWRITE_FONT_WEIGHT_NORMAL), start = (box.left + box.right - words - 31) / 2, cy = (box.top + box.bottom) / 2;
        glyphs::Draw(context, icon, Ink(), D2D1::Point2F(start + 11, cy), 22);
        Label(context, title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(start + 31, box.top, box.right, box.bottom), Ink(), false);
    });
}

void QuickPanel::DrawClassicSections(ID2D1DeviceContext*& context, float& boardTop, float& boardBottom, float& inner,
    float& left, float& right, auto& fill, auto& disc, auto& action, float& actionHeight, float& mediaHeight,
    auto& heightOf, auto& wide) {
    float pairWidth = (inner - kPairGap) / 2;
    auto half = [&](size_t index, float top, float height) {
        float x = left + index * (pairWidth + kPairGap);
        return D2D1::RectF(x, top, x + pairWidth, top + height);
    };

    float y = boardTop - scroll;
    for (const auto& section : sections) {
        float next = y + heightOf(section);
        if (next < boardTop || y > boardBottom) {
            y = next;
            continue;
        }
        if (section == L"connections") {
            DrawClassicConnections(context, fill, disc, action, half, y);
        } else if (section == L"actions") {
            DrawClassicVolume(context, inner, left, fill, disc, action, actionHeight, y);
        } else if (section == L"brightness" || section == L"volume") {
            DrawClassicSliderSection(context, left, right, fill, disc, action, y, section);
        } else if (section == L"media") {
            MediaCard::Hooks hooks;
            hooks.press = [&](int id, const D2D1_RECT_F& box, const std::function<void()>& body) { Press(context, id, box, body); };
            hooks.spot = [&](int id, const D2D1_RECT_F& box) { Spot(id, box); };
            player.DrawClassic(context, D2D1::RectF(left, y, right, y + mediaHeight), media, audio ? audio->DeviceName() : L"", hooks);
        } else if (section == L"shortcuts") {
            DrawClassicDevices(wide, half, y);
        } else {
            wide(L"capture", "screenshot", L"화면 캡처", half(0, y + kSectionGap, 59));
            wide(L"manager", "task-manager", L"작업 관리자", half(1, y + kSectionGap, 59));
        }
        y = next;
    }
    context->PopAxisAlignedClip();
}

void QuickPanel::DrawClassic(ID2D1DeviceContext* context, float boardTop, float boardBottom) {
    constexpr float kSide = 18;
    float left = kSide, right = width - kSide, inner = right - left;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Card(), brush.Put());
    auto fill = [&](const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
        brush->SetColor(colour);
        context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    };
    auto disc = [&](float cx, float cy, float r, D2D1_COLOR_F colour) {
        brush->SetColor(colour);
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), brush.Get());
    };
    classicKeys.clear();
    // A hit area that toggles `key` (or opens its page / starts it).
    auto action = [&](const std::wstring& key, bool toggle) {
        classicKeys.emplace_back(key, toggle);
        return kClassic + int(classicKeys.size()) - 1;
    };
    size_t actionRows = (circles.size() + 3) / 4;
    float actionHeight = expanded ? std::max(232.f, 22 + 70.f * actionRows) : 62.f * rows;
    float mediaHeight = media.active ? 152.f : 48.f;
    auto heightOf = [&](const std::wstring& key) {
        if (key == L"connections" || key == L"brightness" || key == L"volume") return 62.f + kSectionGap;
        if (key == L"actions") return actionHeight + kSectionGap;
        if (key == L"media") return mediaHeight + kSectionGap;
        if (key == L"shortcuts") return 59.f;
        return 59.f + 2 * kSectionGap;  // utilities
    };
    MeasureClassicBoard(context, boardTop, boardBottom, heightOf);

    // A WideTile: the 22 glyph, 9, the words at 11, centred in a card with corners of 30.
    auto wide = [&](const std::wstring& key, const char* icon, const wchar_t* title, const D2D1_RECT_F& box) {
        fill(box, std::min(30.f, (box.bottom - box.top) / 2), Card());
        DrawClassicLabel(context, action, key, icon, title, box);
    };
    DrawClassicSections(context, boardTop, boardBottom, inner, left, right, fill, disc, action, actionHeight, mediaHeight, heightOf, wide);
}

}  // namespace otb
