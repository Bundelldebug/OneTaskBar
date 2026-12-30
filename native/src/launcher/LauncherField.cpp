#include "launcher/LauncherField.h"
#include "gfx/Colours.h"

#include "ui/Draw.h"
#include "ui/FluidLook.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr UINT_PTR kBlinkTimer = 77;
}

LauncherField::LauncherField() : field(120) {
    field.changed = [this] {
        if (!field.Composing() && !field.Committed().empty() && handOver) {
            std::wstring text = field.Committed();
            field.Clear();
            handOver(text);
        }
    };
    field.redraw = [this] {
        if (redraw) redraw();
    };
}

void LauncherField::Reset(HWND window) {
    owner = window;
    field.Clear();
    field.Focus(window, true);
    SetTimer(window, kBlinkTimer, TextField::BlinkMilliseconds(), nullptr);
}

void LauncherField::DrawSearchText(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, double& arrived, bool& compact,
    float& height, auto& brush) {
    if (compact) {
        D2D1_COLOR_F ink = style::Dark() ? material::Text() : D2D1::ColorF(colour::kFieldInk);
        D2D1_COLOR_F muted = ink;
        muted.a = .58f;
        brush->SetColor(style::Dark() ? D2D1::ColorF(colour::kFieldDark) : D2D1::ColorF(colour::kWhite, .94f));
        context->FillRoundedRectangle(D2D1::RoundedRect(box, height / 2, height / 2), brush.Get());
        glyphs::Draw(context, "search", muted, D2D1::Point2F(box.left + 18, box.top + height / 2), 14);
        field.Draw(context, D2D1::RectF(box.left + 32, box.top, box.right - 12, box.bottom), 12, ink, L"검색", muted);
        return;
    }
    D2D1_RECT_F shown = box;
    if (style::FluidMotion() && arrived < .5) shown = fluid_look::Typing(box, arrived);
    bool growing = shown.right < box.right - .5f;
    float round = std::min(22.f, (shown.right - shown.left) / 2);
    if (style::Fluid()) {
        brush->SetColor(fluid_look::Card());
        context->FillRoundedRectangle(D2D1::RoundedRect(shown, round, round), brush.Get());
        fluid_look::Rim(context, shown, round, 1.6f, .08f, field.Focused() ? 1.f : .6f);
    } else {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 22, 22), brush.Get());
        brush->SetColor(field.Focused() ? D2D1::ColorF(colour::kFieldFocus) : D2D1::ColorF(colour::kFieldEdge, 0x50 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(box, .5f, .5f), 21.5f, 21.5f), brush.Get(), 1);
    }
    if (growing) {
        context->PushAxisAlignedClip(D2D1::RectF(shown.left + 4, shown.top, shown.right - 12, shown.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
        brush->SetColor(material::Text());
    }
    glyphs::Draw(context, "search", material::Text(), D2D1::Point2F(box.left + 14 + 13, box.top + height / 2), 18);
    field.Draw(context, D2D1::RectF(box.left + 14 + 26 + 6, box.top, box.right - 10 - 30, box.bottom), 14, material::Text(), L"앱, 설정 및 파일 검색",
               material::Muted());
    if (growing) {
        context->PopAxisAlignedClip();
        // The caret runs at the growing end.
        float x = shown.right - std::min(13.f, (shown.right - shown.left) / 2);
        context->FillRectangle(D2D1::RectF(x - 1, shown.top + 13, x + 1, shown.bottom - 13), brush.Get());
    }
}

void LauncherField::Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box, double arrived, bool compact) {
    float height = box.bottom - box.top;
    drawn = box;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(material::Wash(0x20 / 255.f), brush.Put());
    return DrawSearchText(context, box, arrived, compact, height, brush);
}

bool LauncherField::Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_TIMER && w == kBlinkTimer) {
        if (IsWindowVisible(window) && field.Focused() && redraw) redraw();
        else if (!IsWindowVisible(window)) KillTimer(window, kBlinkTimer);
        return true;
    }
    return field.Message(window, message, w, l, result);
}

}  // namespace otb
