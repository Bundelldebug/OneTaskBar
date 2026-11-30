#include "launcher/LauncherField.h"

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

void LauncherField::Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    float height = box.bottom - box.top;
    drawn = box;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0x20 / 255.f), brush.Put());
    if (style::Fluid()) {
        brush->SetColor(fluid_look::Card());
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 22, 22), brush.Get());
        fluid_look::Rim(context, box, 22, 1.6f, .08f, field.Focused() ? 1.f : .6f);
    } else {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 22, 22), brush.Get());
        brush->SetColor(field.Focused() ? D2D1::ColorF(0x8D / 255.f, 0xB7 / 255.f, 1) : D2D1::ColorF(0x7F / 255.f, 0x8B / 255.f, 0x9B / 255.f, 0x50 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(box, .5f, .5f), 21.5f, 21.5f), brush.Get(), 1);
    }
    glyphs::Draw(context, "search", material::Text(), D2D1::Point2F(box.left + 14 + 13, box.top + height / 2), 18);
    field.Draw(context, D2D1::RectF(box.left + 14 + 26 + 6, box.top, box.right - 10 - 30, box.bottom), 14, material::Text(), L"앱, 설정 및 파일 검색",
               material::Muted());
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
