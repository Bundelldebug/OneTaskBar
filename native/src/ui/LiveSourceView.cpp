#include "ui/LiveActivityView.h"

#include <algorithm>
#include "custom/LiveSources.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"

namespace otb::live_view {
std::wstring Title(const activity::Item& item) {
    if (item.notice) return item.notice->app;
    if (!item.title.empty()) return item.title;
    if (!item.label.empty()) return item.label;
    return loc::T(activity::Title(item.kind));
}

static void DrawSourceActions(auto& item, auto& buttons) {
    using K = activity::Kind;
    if (item.kind == K::Call) {
        buttons = {{Action::Mute, "microphone", custom::DiscordMuted()}, {Action::Deafen, "headphones", custom::DiscordDeafened()}, {Action::Leave, "call", true}};
    } else if (item.kind == K::Privacy) {
        auto named = [&](std::initializer_list<const wchar_t*> names) {
            for (const auto* name : names) if (item.title.find(name) != std::wstring::npos) return true;
            return false;
        };
        const bool camera = named({L"카메라", L"amera", L"カメラ", L"摄像头"});
        const bool microphone = named({L"마이크", L"Microphone", L"マイク", L"麦克风"});
        if (microphone) buttons.push_back({Action::Microphone, "microphone", custom::MicrophoneMuted()});
        if (camera) buttons.push_back({Action::Camera, "camera-share", custom::CameraBlocked()});
    } else if (custom::CanKeepLive(item.kind)) {
        buttons.push_back({Action::Keep, "pin", custom::LiveKept(item.kind)});
    } else if (item.kind != K::Focus) {
        buttons.push_back({Action::Open, item.kind == K::Quiet ? "notification" : "apps"});
    }
}

static void DrawSourceBar(ID2D1DeviceContext*& context, auto& item, const D2D1_RECT_F& box, const D2D1_COLOR_F& ink) {
    Com<ID2D1SolidColorBrush> brush;
    auto track = ink;
    track.a = .18f;
    context->CreateSolidColorBrush(track, brush.Put());
    const auto bar = D2D1::RectF(box.left + 16, box.top + 68, box.right - 16, box.top + 72);
    if (brush) {
        context->FillRoundedRectangle(D2D1::RoundedRect(bar, 2, 2), brush.Get());
        brush->SetColor(ink);
        const float right = bar.left + (bar.right - bar.left) * float(std::clamp(item.progress, 0.0, 1.0));
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left, bar.top, right, bar.bottom), 2, 2), brush.Get());
    }
}

void SourceCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box,
                const std::function<void(const D2D1_RECT_F&, Action)>& key) {
    const auto ink = Ink(item);
    Icon(context, item, D2D1::RectF(box.left + 15, box.top + 15, box.left + 47, box.top + 47));
    draw::Label(context, Title(item), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(box.left + 58, box.top + 10, box.right - 15, box.top + 34), ink, false);
    auto secondary = ink;
    secondary.a = .72f;
    draw::Label(context, activity::Text(item), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(box.left + 58, box.top + 33, box.right - 15, box.top + 57), secondary, false);
    if (item.progress >= 0) {
        DrawSourceBar(context, item, box, ink);
    }
    struct Button { Action action; const char* glyph; bool active = false; };
    std::vector<Button> buttons;
    DrawSourceActions(item, buttons);
    buttons.push_back({Action::Close, "close"});
    const float pitch = 50, first = (box.left + box.right) / 2 - float(buttons.size() - 1) * pitch / 2;
    const float y = box.bottom - 31;
    for (size_t i = 0; i < buttons.size(); ++i) {
        const auto& button = buttons[i];
        const float x = first + float(i) * pitch;
        const auto rect = D2D1::RectF(x - 20, y - 20, x + 20, y + 20);
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(button.active ? D2D1::ColorF(0xD93B4B, .9f) : D2D1::ColorF(1, 1, 1, .18f), brush.Put());
        if (brush) context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 20, 20), brush.Get());
        glyphs::Draw(context, button.glyph, ink, D2D1::Point2F(x, y), 17);
        key(rect, button.action);
    }
}

void Invoke(const activity::Item& item, Action action) {
    if (item.key.rfind(L"dummy|", 0) == 0) return;
    if (action == Action::Open) activity::OpenItem(item);
    else if (action == Action::Close) activity::DismissItem(item);
    else if (action == Action::Keep) custom::KeepLive(item.kind, !custom::LiveKept(item.kind));
    else custom::RunLive(action == Action::Mute ? custom::LiveAction::DiscordMute : action == Action::Deafen ? custom::LiveAction::DiscordDeafen :
                         action == Action::Leave ? custom::LiveAction::DiscordLeave : action == Action::Microphone ? custom::LiveAction::Microphone : custom::LiveAction::Camera);
}
}  // namespace otb::live_view
