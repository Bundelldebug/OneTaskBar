#include "launcher/QuickPanel.h"

#include "gfx/FrameClock.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

void QuickPanel::StartEditorMotion() {
    if (!Reference95() || !surface.Visible() || !style::Animations()) return;
    editorMotion = Tween{};
    editorMotion.value = 0;
    editorMotion.Start(1, .28, 1);
    FrameClock::Instance().Run(&editorMotion, [this](double seconds) {
        editorMotion.Step(seconds);
        if (surface.Visible()) Render();
        return editorMotion.Moving() && surface.Visible();
    });
}

void QuickPanel::DrawReferenceEditor(ID2D1DeviceContext* context) {
    auto ink = material::Text();
    auto soft = material::Muted();
    D2D1_RECT_F setup = D2D1::RectF(20, 20, width - 98, 52);
    Press(context, kHome, setup, [&] {
        material::Card(context, setup, 16);
        glyphs::Draw(context, "home", ink, D2D1::Point2F(37, 36), 15);
        draw::Label(context, L"빠른 설정창 설정", 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(51, 20, setup.right - 10, 52), ink, false);
    });
    D2D1_RECT_F done = D2D1::RectF(width - 82, 20, width - 20, 52);
    Press(context, kEdit, done, [&] {
        material::Card(context, done, 16);
        draw::Label(context, L"완료", 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, done, ink, false);
    });
    draw::Label(context, contents ? L"기능을 길게 눌러 순서를 변경하세요." : L"길게 눌러 이동하거나 모서리로 크기를 조절하세요.",
                11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(20, 58, width - 20, 82), soft, false);
    boardTop = 94;
    boardBottom = height - 65;
    float phase = editorMotion.value;
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), .35f + .65f * phase), nullptr);
    DrawBoard(context);
    context->PopLayer();
    D2D1_RECT_F add = D2D1::RectF(width / 2 - 62, height - 51, width / 2 + 62, height - 17);
    Press(context, kAddItem, add, [&] {
        draw::Label(context, L"⊕", 20, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                    D2D1::RectF(add.left + 6, add.top, add.left + 30, add.bottom), ink, false);
        draw::Label(context, L"항목 추가", 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                    D2D1::RectF(add.left + 26, add.top, add.right, add.bottom), ink, false);
    });
    D2D1_RECT_F reset = D2D1::RectF(19, height - 48, add.left - 8, height - 20);
    Press(context, kResetBoard, reset, [&] {
        draw::Label(context, L"배치 초기화", 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, reset, soft, false);
    });
    if (picking) DrawPicker(context);
}

}  // namespace otb
