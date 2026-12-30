#include "ui/LiveActivityView.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include "custom/LiveSources.h"
#include "gfx/FrameClock.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"

namespace otb::live_view {
namespace {

bool IsAiActivity(activity::Kind kind) {
    using K = activity::Kind;
    return kind == K::Claude || kind == K::Antigravity || kind == K::ChatGPT || kind == K::Gemini ||
           kind == K::Strata || kind == K::LMStudio || kind == K::OpenCode || kind == K::Bixby;
}

const wchar_t* StatusTag(activity::Kind kind) {
    using K = activity::Kind;
    if (IsAiActivity(kind)) return L"AI 응답 대기";
    switch (kind) {
    case K::Call: return L"음성 통화";
    case K::Phone: return L"휴대폰 통화";
    case K::Privacy: return L"장치 사용 중";
    case K::Transfer: return L"파일 전송";
    case K::Steam: return L"게임 다운로드";
    case K::Focus: return L"집중 모드";
    case K::Quiet: return L"방해 금지";
    case K::Buds: return L"연결됨";
    case K::QuickShare: return L"Quick Share";
    default: return L"진행 중";
    }
}

void DrawAiLoadingBar(ID2D1DeviceContext* context, const D2D1_RECT_F& box, UINT accentHex, const D2D1_COLOR_F& ink) {
    const D2D1_RECT_F bar = D2D1::RectF(box.left + 16, box.top + 68, box.right - 16, box.top + 73);
    const float w = std::max(1.f, bar.right - bar.left);
    Com<ID2D1SolidColorBrush> trackBrush;
    D2D1_COLOR_F track = ink;
    track.a = .16f;
    if (SUCCEEDED(context->CreateSolidColorBrush(track, trackBrush.Put())))
        context->FillRoundedRectangle(D2D1::RoundedRect(bar, 2.5f, 2.5f), trackBrush.Get());

    // Smooth indeterminate glowing bar sweeping left-to-right with breathing width.
    const double phase = std::fmod(FrameClock::Milliseconds() / 1350.0, 1.0);
    const float eased = float(phase < .5 ? 2.0 * phase * phase : 1.0 - std::pow(-2.0 * phase + 2.0, 2.0) / 2.0);
    const float segW = w * (.26f + .16f * std::sin(float(phase) * 3.14159265f));
    const float cx = bar.left - segW * .5f + (w + segW) * eased;
    const float segL = std::max(bar.left, cx - segW * .5f);
    const float segR = std::min(bar.right, cx + segW * .5f);
    if (segR <= segL + 1.f) return;

    D2D1_COLOR_F accent = D2D1::ColorF(accentHex, 1.f);
    D2D1_COLOR_F bright = D2D1::ColorF(std::min(1.f, accent.r * .65f + .35f), std::min(1.f, accent.g * .65f + .35f),
                                       std::min(1.f, accent.b * .65f + .35f), 1.f);
    D2D1_COLOR_F clear = accent;
    clear.a = 0.f;
    D2D1_GRADIENT_STOP stops[] = {{0.f, clear}, {.35f, accent}, {.65f, bright}, {1.f, clear}};
    Com<ID2D1GradientStopCollection> coll;
    Com<ID2D1LinearGradientBrush> glow;
    if ((coll = gradient::Stops(context, stops, 4)) &&
        SUCCEEDED(context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(segL, 0), D2D1::Point2F(segR, 0)), coll.Get(), glow.Put()))) {
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(segL, bar.top, segR, bar.bottom), 2.5f, 2.5f), glow.Get());
    }
}

struct ActionButton {
    Action action;
    const char* glyph;
    const wchar_t* label;
    bool active = false;
    bool danger = false;
    bool primary = false;
};

void CollectPrivacyActions(const activity::Item& item, std::vector<ActionButton>& buttons) {
    auto named = [&](std::initializer_list<const wchar_t*> names) {
        for (const auto* name : names) if (item.title.find(name) != std::wstring::npos) return true;
        return false;
    };
    if (named({L"마이크", L"Microphone", L"マイク", L"麦克风"}))
        buttons.push_back({Action::Microphone, "microphone", custom::MicrophoneMuted() ? L"마이크 켜기" : L"마이크 끄기", custom::MicrophoneMuted()});
    if (named({L"카메라", L"amera", L"カメラ", L"摄像头"}))
        buttons.push_back({Action::Camera, "camera-share", custom::CameraBlocked() ? L"카메라 켜기" : L"카메라 끄기", custom::CameraBlocked()});
    buttons.push_back({Action::Close, "close", L"숨기기"});
}

// The source's own way back, for the kinds that have one.
std::optional<ActionButton> OpenAction(activity::Kind kind) {
    using K = activity::Kind;
    if (IsAiActivity(kind)) return ActionButton{Action::Open, "apps", L"대화 보기", false, false, true};
    if (kind == K::Transfer) return ActionButton{Action::Open, "folder", L"다운로드 열기", false, false, true};
    if (kind == K::Steam) return ActionButton{Action::Open, "apps", L"Steam 열기", false, false, true};
    if (kind == K::Phone) return ActionButton{Action::Open, "call", L"통화 열기", false, false, true};
    if (kind == K::Quiet) return ActionButton{Action::Open, "notification", L"방해 금지 끄기", false, false, true};
    if (kind == K::QuickShare) return ActionButton{Action::Open, "apps", L"공유 보기", false, false, true};
    return std::nullopt;
}

void CollectActions(const activity::Item& item, std::vector<ActionButton>& buttons) {
    using K = activity::Kind;
    if (item.kind == K::Call) {
        buttons.push_back({Action::Mute, "microphone", custom::DiscordMuted() ? L"음소거 해제" : L"음소거", custom::DiscordMuted()});
        buttons.push_back({Action::Deafen, "headphones", custom::DiscordDeafened() ? L"소리 켜기" : L"소리 끄기", custom::DiscordDeafened()});
        buttons.push_back({Action::Leave, "call", L"통화 종료", false, true});
        return;
    }
    if (item.kind == K::Privacy) return CollectPrivacyActions(item, buttons);
    if (item.kind == K::Focus) {
        buttons.push_back({Action::Close, "close", L"집중 종료", false, true});
        return;
    }
    if (item.kind == K::Countdown) {
        // Says what a press does: pause a timer, or call off what was planned.
        const bool plan = item.label == L"power";
        if (!plan && item.seconds > 0) buttons.push_back({Action::Open, item.running ? "pause" : "play", item.running ? L"일시정지" : L"계속", false, false, true});
        buttons.push_back({Action::Close, "close", plan ? L"예약 취소" : item.seconds > 0 ? L"취소" : L"숨기기", false, plan});
        return;
    }
    if (auto open = OpenAction(item.kind))
        buttons.push_back(*open);
    else if (custom::CanKeepLive(item.kind))
        buttons.push_back({Action::Keep, "pin", custom::LiveKept(item.kind) ? L"고정 해제" : L"고정", custom::LiveKept(item.kind)});
    else
        buttons.push_back({Action::Open, "apps", L"앱 열기", false, false, true});
    buttons.push_back({Action::Close, "close", L"숨기기"});
}

}  // namespace

std::wstring Title(const activity::Item& item) {
    if (item.notice) return item.notice->app;
    if (!item.title.empty()) return item.title;
    if (!item.label.empty()) return item.label;
    return loc::T(activity::Title(item.kind));
}

static void DrawSourceBar(ID2D1DeviceContext*& context, auto& item, const D2D1_RECT_F& box, const D2D1_COLOR_F& ink) {
    Com<ID2D1SolidColorBrush> brush;
    auto track = ink;
    track.a = .18f;
    context->CreateSolidColorBrush(track, brush.Put());
    const auto bar = D2D1::RectF(box.left + 16, box.top + 68, box.right - 16, box.top + 73);
    if (brush) {
        context->FillRoundedRectangle(D2D1::RoundedRect(bar, 2.5f, 2.5f), brush.Get());
        brush->SetColor(D2D1::ColorF(Accent(item), 1.f));
        const float right = bar.left + (bar.right - bar.left) * float(std::clamp(item.progress, 0.0, 1.0));
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left, bar.top, right, bar.bottom), 2.5f, 2.5f), brush.Get());
    }
}

bool LoadingBar(const activity::Item& item) {
    return item.progress < 0 && IsAiActivity(item.kind);
}

static void DrawActionButton(ID2D1DeviceContext* context, const ActionButton& button, const D2D1_RECT_F& rect, UINT accentHex, const D2D1_COLOR_F& ink) {
    Com<ID2D1SolidColorBrush> brush;
    D2D1_COLOR_F fill = button.danger ? D2D1::ColorF(colour::kDangerRed, .92f)
                      : button.active ? D2D1::ColorF(colour::kActiveRed, .85f)
                      : button.primary ? D2D1::ColorF(accentHex, .34f)
                      : D2D1::ColorF(colour::kWhite, .14f);
    if (SUCCEEDED(context->CreateSolidColorBrush(fill, brush.Put())))
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, 16.f, 16.f), brush.Get());
    const std::wstring text = loc::T(button.label);
    const float textW = draw::TextWidth(text, 12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const bool showGlyph = ((rect.right - rect.left) >= textW + 30.f);
    const float cy = (rect.top + rect.bottom) * .5f;
    if (showGlyph) {
        const float totalW = 14.f + 6.f + textW;
        const float startX = (rect.left + rect.right - totalW) * .5f;
        glyphs::Draw(context, button.glyph, ink, D2D1::Point2F(startX + 7.f, cy), 13.f);
        draw::Label(context, text, 12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(startX + 20.f, rect.top, rect.right - 6.f, rect.bottom), ink, false);
    } else {
        draw::Label(context, text, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                    D2D1::RectF(rect.left + 4.f, rect.top, rect.right - 4.f, rect.bottom), ink, false);
    }
}

static void DrawStatusTag(ID2D1DeviceContext* context, const std::wstring& tag, const D2D1_RECT_F& tagBox, UINT accentHex, const D2D1_COLOR_F& ink) {
    Com<ID2D1SolidColorBrush> tagBrush;
    D2D1_COLOR_F tagBg = D2D1::ColorF(accentHex, .22f);
    if (SUCCEEDED(context->CreateSolidColorBrush(tagBg, tagBrush.Put())))
        context->FillRoundedRectangle(D2D1::RoundedRect(tagBox, 9.f, 9.f), tagBrush.Get());
    draw::Label(context, tag, 10.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, tagBox, ink, false);
}

void SourceCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box,
                const std::function<void(const D2D1_RECT_F&, Action)>& key) {
    const auto ink = Ink(item);
    const UINT accentHex = Accent(item);
    Icon(context, item, D2D1::RectF(box.left + 15, box.top + 15, box.left + 49, box.top + 49));
    // Category/status pill badge at top-right.
    const std::wstring tag = loc::T(item.kind == activity::Kind::Countdown && !item.running && item.seconds > 0 ? L"일시정지" : StatusTag(item.kind));
    const float tagW = std::min(110.f, draw::TextWidth(tag, 10.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 16.f);
    const D2D1_RECT_F tagBox = D2D1::RectF(box.right - 14.f - tagW, box.top + 14.f, box.right - 14.f, box.top + 32.f);
    DrawStatusTag(context, tag, tagBox, accentHex, ink);
    const float titleRight = tagBox.left - 8.f;
    draw::Label(context, Title(item), 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(box.left + 58, box.top + 11, titleRight, box.top + 34), ink, false);
    auto secondary = ink;
    secondary.a = .74f;
    draw::Label(context, activity::Text(item), 12.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(box.left + 58, box.top + 34, box.right - 15, box.top + 56), secondary, false);

    if (item.progress >= 0) {
        DrawSourceBar(context, item, box, ink);
    } else if (IsAiActivity(item.kind)) {
        DrawAiLoadingBar(context, box, accentHex, ink);
    }

    // Labeled action pill buttons tailored to the specific live activity.
    std::vector<ActionButton> buttons;
    CollectActions(item, buttons);
    const size_t n = buttons.size();
    const float gap = 8.f;
    const float rowLeft = box.left + 14.f, rowRight = box.right - 14.f;
    const float btnW = (rowRight - rowLeft - gap * float(n > 1 ? n - 1 : 0)) / float(std::max<size_t>(1, n));
    const float btnTop = box.bottom - 44.f, btnBot = box.bottom - 12.f;
    for (size_t i = 0; i < n; ++i) {
        const auto& button = buttons[i];
        const float lx = rowLeft + float(i) * (btnW + gap);
        const D2D1_RECT_F rect = D2D1::RectF(lx, btnTop, lx + btnW, btnBot);
        DrawActionButton(context, button, rect, accentHex, ink);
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
