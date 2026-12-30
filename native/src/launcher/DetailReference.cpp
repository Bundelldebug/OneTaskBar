#include "gfx/FrameClock.h"
#include "gfx/Colours.h"
#include "launcher/DetailPanel.h"

#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

bool DetailPanel::ReferenceConnection() const {
    return Reference95() && Wireless();
}

void DetailPanel::DrawRescanControl(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink) {
    draw::Label(context, Title(), 28, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                D2D1::RectF(45, 80, width - 45, 150), ink, false);
    D2D1_RECT_F rescan = D2D1::RectF(width - 52, 96, width - 20, 132);
    Press(context, kRescan, rescan, [&] {
        D2D1_MATRIX_3X2_F outer;
        context->GetTransform(&outer);
        float angle = scanning ? float(std::fmod(FrameClock::Milliseconds() - spinStart, kSpinMs) / kSpinMs * 360) : 0;
        context->SetTransform(D2D1::Matrix3x2F::Rotation(angle, D2D1::Point2F(width - 36, 114)) * outer);
        draw::Label(context, L"↻", 22, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, rescan, material::Muted(), false);
        context->SetTransform(outer);
    });
}

D2D1_RECT_F DetailPanel::DrawReferenceConnection(ID2D1DeviceContext* context) {
    auto ink = material::Text();
    D2D1_RECT_F group = D2D1::RectF(20, 208, width - 20, height - 68);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kGlassCard, .22f), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(group, 32, 32), brush.Get());
    RevealRow(context, 0, [&] {
        DrawRescanControl(context, ink);
    });
    bool on = radio.known ? page == L"wifi" ? radio.wifiOn : radio.bluetoothOn : page == L"wifi";
    D2D1_RECT_F radioKey = D2D1::RectF(group.left + 16, group.top + 4, group.right - 16, group.top + 48);
    Press(context, kRadio, radioKey, [&] {
        draw::Label(context, on ? L"사용 중" : L"사용 안 함", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(group.left + 28, radioKey.top, group.right - 70, radioKey.bottom), ink, false);
        float x = group.right - 34, y = (radioKey.top + radioKey.bottom) / 2;
        if (!brush) return;
        brush->SetColor(on ? D2D1::ColorF(colour::kSwitchOn) : D2D1::ColorF(colour::kSwitchOff));
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x - 16, y - 9, x + 16, y + 9), 9, 9), brush.Get());
        brush->SetColor(D2D1::ColorF(colour::kWhite));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + (on ? 7.f : -7.f), y), 7, 7), brush.Get());
    });
    float center = width / 2, bottom = group.bottom;
    D2D1_RECT_F details = D2D1::RectF(group.left + 12, bottom - 45, center - 5, bottom - 7);
    D2D1_RECT_F done = D2D1::RectF(center + 5, bottom - 45, group.right - 12, bottom - 7);
    if (brush) {
        brush->SetColor(material::Wash(.2f));
        context->DrawLine(D2D1::Point2F(center, bottom - 34), D2D1::Point2F(center, bottom - 18), brush.Get(), 1);
    }
    Press(context, kSystemSettings, details, [&] {
        draw::Label(context, L"상세 설정", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, details, ink, false);
    });
    Press(context, kBack, done, [&] {
        draw::Label(context, L"완료", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, done, ink, false);
    });
    return D2D1::RectF(group.left + 12, group.top + 56, group.right - 12, group.bottom - 48);
}

}  // namespace otb
