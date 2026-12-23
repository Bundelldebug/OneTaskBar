#include "settings/SettingsArt.h"
#include "system/SoftwareUpdate.h"

#include <algorithm>
#include <map>
#include <string_view>

#include "settings/SettingsPaint.h"
#include "ui/BatteryPill.h"
#include "ui/Draw.h"
#include "ui/Fluid.h"
#include "ui/Glyphs.h"
#include "ui/Text.h"

namespace otb::settings {

namespace {

ULONGLONG chargeStarted = 0;

D2D1_COLOR_F Hex(UINT32 argb) { return Rgb(argb & 0xFFFFFF, float(argb >> 24) / 255.f); }

D2D1_RECT_F Box(float x, float y, float width, float height) { return D2D1::RectF(x, y, x + width, y + height); }

// A soft lamp inside the rounded `box`: `color` at (u, v) of the box fading out over radii .75 and .6 of it.
void Lamp(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float u, float v, D2D1_COLOR_F color) {
    D2D1_COLOR_F clear = color;
    clear.a = 0;
    D2D1_GRADIENT_STOP stops[] = {{0, color}, {1, clear}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    if (FAILED(context->CreateGradientStopCollection(stops, 2, collection.Put()))) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    if (FAILED(context->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(box.left + u * w, box.top + v * h), D2D1::Point2F(0, 0), .75f * w, .6f * h),
            collection.Get(), brush.Put())))
        return;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

}  // namespace

D2D1_COLOR_F BadgeColor(const char* icon) {
    if (!icon) return Rgb(0x2F7CF6);
    const std::string_view id(icon);
    if (id == "home" || id == "settings") return Rgb(0x2F7CF6);
    if (id == "desktops" || id == "window") return Rgb(0x0EA5A4);
    if (id == "photo") return Rgb(0x8B5CF6);
    if (id == "motion" || id == "sparkle") return Rgb(0xEC4899);
    if (id == "apps" || id == "search") return Rgb(0x4F46E5);
    if (id == "quick" || id == "brightness") return Rgb(0x0284C7);
    if (id == "notification") return Rgb(0xF97316);
    if (id == "play" || id == "music" || id == "volume") return Rgb(0xEF4444);
    if (id == "battery" || id == "bolt") return Rgb(0x10B981);
    if (id == "calendar" || id == "timer" || id == "focus") return Rgb(0xF59E0B);
    if (id == "wifi" || id == "internet" || id == "bluetooth") return Rgb(0x06B6D4);
    if (id == "shield" || id == "lock") return Rgb(0x475569);
    if (id == "info" || id == "windows-update") return Rgb(0x2563EB);
    if (id == "folder" || id == "pin") return Rgb(0x14B8A6);
    if (id == "task-manager") return Rgb(0x6366F1);
    return Rgb(0x3B82F6);
}

void DrawColorBadge(ID2D1DeviceContext* context, const char* icon, D2D1_POINT_2F center, float size, bool filled) {
    if (!context || !icon || size < 8.f) return;
    const float half = size * .5f;
    const D2D1_RECT_F box = D2D1::RectF(center.x - half, center.y - half, center.x + half, center.y + half);
    const float radius = size * .32f;
    const D2D1_COLOR_F base = BadgeColor(icon);
    if (filled) {
        D2D1_COLOR_F top = D2D1::ColorF(std::min(1.f, base.r * 1.14f + .05f), std::min(1.f, base.g * 1.14f + .05f),
                                        std::min(1.f, base.b * 1.14f + .05f), 1.f);
        D2D1_COLOR_F bot = D2D1::ColorF(base.r * .86f, base.g * .86f, base.b * .86f, 1.f);
        Gradient(context, box, radius, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom), top, bot);
        glyphs::Draw(context, icon, Rgb(0xFFFFFF, .98f), center, size * .54f);
    } else {
        D2D1_COLOR_F tint = base;
        tint.a = .24f;
        Fill(context, box, radius, tint);
        D2D1_COLOR_F fg = D2D1::ColorF(std::min(1.f, base.r * .78f + .22f), std::min(1.f, base.g * .78f + .22f),
                                       std::min(1.f, base.b * .78f + .22f), 1.f);
        glyphs::Draw(context, icon, fg, center, size * .58f);
    }
}

const char* InferRowIcon(const std::wstring& title, const char* fallback) {
    auto has = [&](const wchar_t* w) { return title.find(w) != std::wstring::npos; };
    if (has(L"알림") || has(L"배너")) return "notification";
    if (has(L"배터리") || has(L"충전") || has(L"전원")) return "battery";
    if (has(L"미디어") || has(L"음악") || has(L"앨범") || has(L"플레이어")) return "play";
    if (has(L"볼륨") || has(L"사운드") || has(L"오디오") || has(L"소리")) return "volume";
    if (has(L"검색") || has(L"찾기")) return "search";
    if (has(L"시작") || has(L"앱 ") || has(L"폴더")) return "apps";
    if (has(L"애니메이션") || has(L"모션") || has(L"속도") || has(L"Fluid") || has(L"플루이드")) return "motion";
    if (has(L"테마") || has(L"색") || has(L"배경") || has(L"블러") || has(L"유리") || has(L"글로우") || has(L"아이콘")) return "photo";
    if (has(L"달력") || has(L"시계") || has(L"날짜") || has(L"초 ") || has(L"리마인더") || has(L"일정")) return "calendar";
    if (has(L"날씨") || has(L"위치") || has(L"Wi-Fi") || has(L"와이파이")) return "internet";
    if (has(L"블루투스") || has(L"버즈")) return "bluetooth";
    if (has(L"관리자") || has(L"보안") || has(L"권한")) return "shield";
    if (has(L"업데이트") || has(L"버전") || has(L"정보")) return "windows-update";
    if (has(L"독") || has(L"작업 표시줄") || has(L"상단바") || has(L"전체화면") || has(L"모니터") || has(L"위젯")) return "desktops";
    if (has(L"빠른 설정") || has(L"토글") || has(L"밝기")) return "brightness";
    if (has(L"호버") || has(L"확대") || has(L"표시")) return "sparkle";
    if (has(L"라이브") || has(L"아일랜드") || has(L"나우 바")) return "sparkle";
    return fallback && *fallback ? fallback : "settings";
}

// Explanatory diagrams, not controls. All geometry is local and uses the active settings palette.
static void DrawSectionSketch(ID2D1DeviceContext* c, std::string_view id, float x, float y, D2D1_COLOR_F badge, const Palette& p) {
    D2D1_COLOR_F soft = badge;
    soft.a = .20f;
    auto bar = [&](float dx, float dy, float w, float h, D2D1_COLOR_F color) {
        Fill(c, Box(x + dx, y + dy, w, h), std::min(5.f, h / 2), color);
    };
    if (id == "desktops" || id == "apps") {
        bar(8, 6, 64, 5, badge);
        bar(10, 15, 27, 13, soft);
        bar(41, 15, 29, 13, p.accentLight);
        bar(19, 32, 42, 4, badge);
    } else if (id == "notification") {
        for (int i = 0; i < 2; i++) {
            bar(8, 5 + i * 16, 64, 13, i ? p.surface : soft);
            Disc(c, x + 16, y + 11.5f + i * 16, 3.5f, i ? p.muted : badge);
            bar(23, 10 + i * 16, i ? 28 : 40, 2.5f, i ? p.muted : badge);
        }
    } else if (id == "play" || id == "music") {
        bar(8, 7, 21, 21, badge);
        bar(34, 9, 36, 4, p.text);
        bar(34, 17, 24, 3, p.muted);
        bar(8, 32, 64, 3.5f, p.stroke);
        bar(8, 32, 42, 3.5f, badge);
    } else if (id == "battery") {
        Stroke(c, Box(x + 12, y + 9, 50, 22), 6, badge, 1.6f);
        bar(64, 15, 3.5f, 10, badge);
        bar(16, 13, 34, 14, badge);
    } else if (id == "photo" || id == "motion") {
        bar(8, 8, 24, 22, soft);
        bar(26, 10, 24, 22, p.accentLight);
        bar(45, 12, 27, 22, badge);
    } else {
        for (int i = 0; i < 2; i++) {
            bar(10, 10 + i * 15, 28, 3.5f, p.muted);
            bar(48, 6 + i * 15, 22, 11, i ? p.off : badge);
            Disc(c, x + (i ? 54 : 64), y + 11.5f + i * 15, 3.5f, p.white);
        }
    }
}

void SectionPreview(ID2D1DeviceContext* c, const char* icon, const D2D1_RECT_F& b, const Palette& p) {
    if (!c || !icon) return;
    const std::string_view id(icon);
    const float x = b.left, y = b.top;
    const D2D1_COLOR_F badge = BadgeColor(icon);
    Fill(c, b, 12, p.card);
    Stroke(c, b, 12, p.stroke, 1);
    DrawSectionSketch(c, id, x, y, badge, p);
}

static const wchar_t* PageHint(std::string_view id) {
    if (id == "desktops") return L"하단 독 · 상단바 · 위젯 배치 미리보기";
    if (id == "apps" || id == "search") return L"시작 메뉴 · 앱 서랍 · 빠른 검색 전환";
    if (id == "photo" || id == "motion") return L"테마 · 투명도 · 플루이드 모션 스타일";
    if (id == "notification") return L"알림 배너 · 스택 · 라이브 액티비티";
    if (id == "play" || id == "music") return L"미디어 카드 · 전체화면 · 라이브 제어";
    if (id == "battery") return L"배터리 상태 · 전원 옵션 · 업데이트";
    return L"핵심 기능을 한눈에 확인하고 빠르게 설정하세요";
}

static D2D1_COLOR_F MockDot(int index) {
    constexpr UINT colors[] = {0x38BDF8, 0xF97316, 0x22C55E, 0xA855F7, 0xF43F5E};
    return Rgb(colors[index % 5]);
}

static void DrawDesktopMock(ID2D1DeviceContext* c, float mx, float my, float mw, float mh) {
    // Top status pills + floating dock with colorful app icons.
    Fill(c, Box(mx + 12, my + 8, 38, 10), 5, Hex(0xCCFFFFFF));
    Fill(c, Box(mx + mw / 2 - 22, my + 8, 44, 10), 5, Hex(0xE6FFFFFF));
    Fill(c, Box(mx + mw - 50, my + 8, 38, 10), 5, Hex(0xCCFFFFFF));
    Fill(c, Box(mx + 22, my + mh - 23, mw - 44, 16), 8, Hex(0xD91E2430));
    for (int i = 0; i < 5; ++i) Fill(c, Box(mx + 34 + i * 27, my + mh - 20, 11, 11), 3.5f, MockDot(i));
}

static void DrawLauncherMock(ID2D1DeviceContext* c, float mx, float my, float mw, float mh) {
    // Search pill at top + 4x2 app icon grid.
    Fill(c, Box(mx + 30, my + 10, mw - 60, 14), 7, Hex(0xEBFFFFFF));
    Disc(c, mx + 39, my + 17, 3.2f, Rgb(0x4F46E5));
    Fill(c, Box(mx + 22, my + 29, mw - 44, 41), 9, Hex(0x33FFFFFF));
    for (int r = 0; r < 2; ++r)
        for (int col = 0; col < 5; ++col)
            Fill(c, Box(mx + 32 + col * 27, my + 34 + r * 17, 12, 12), 4, MockDot(r * 2 + col));
}

static void DrawPlayerMock(ID2D1DeviceContext* c, float mx, float my, float mw, float mh) {
    // Live activity pill + rich media player card with album art and progress bar.
    Fill(c, Box(mx + 14, my + 12, mw - 28, 54), 12, Hex(0xCC141923));
    Gradient(c, Box(mx + 22, my + 20, 36, 36), 8, D2D1::Point2F(mx + 22, my + 20), D2D1::Point2F(mx + 58, my + 56), Rgb(0xF43F5E), Rgb(0xFB923C));
    Fill(c, Box(mx + 66, my + 23, 76, 6), 3, Hex(0xEBFFFFFF));
    Fill(c, Box(mx + 66, my + 34, 52, 4), 2, Hex(0x99FFFFFF));
    Fill(c, Box(mx + 66, my + 48, 102, 4), 2, Hex(0x44FFFFFF));
    Fill(c, Box(mx + 66, my + 48, 66, 4), 2, Rgb(0xFB7185));
}

static void DrawNoticeMock(ID2D1DeviceContext* c, float mx, float my, float mw, float mh) {
    // Stacked glass notification cards with colored app dots.
    for (int i = 0; i < 3; ++i) {
        float ry = my + 9 + i * 21;
        Fill(c, Box(mx + 14, ry, mw - 28, 17), 7, Hex(i == 0 ? 0xEBFFFFFF : 0xB8FFFFFF));
        Disc(c, mx + 25, ry + 8.5f, 4.5f, MockDot(i));
        Fill(c, Box(mx + 35, ry + 5, 84 - i * 14, 3.5f), 1.7f, Rgb(0x1E293B, .8f));
        Fill(c, Box(mx + 35, ry + 11, 56, 2.5f), 1.2f, Rgb(0x64748B, .7f));
    }
}

static void DrawControlsMock(ID2D1DeviceContext* c, float mx, float my, float mw, D2D1_COLOR_F accent) {
    // Quick Settings / Appearance / General mini cards & toggle switches.
    Fill(c, Box(mx + 12, my + 11, 82, 24), 10, Hex(0xE6FFFFFF));
    Fill(c, Box(mx + 102, my + 11, 82, 24), 10, Hex(0x55FFFFFF));
    Disc(c, mx + 25, my + 23, 6.5f, accent);
    Fill(c, Box(mx + 37, my + 20, 44, 5), 2.5f, Rgb(0x1E293B, .8f));
    Fill(c, Box(mx + 12, my + 43, mw - 24, 24), 10, Hex(0xCC1E2430));
    Fill(c, Box(mx + 22, my + 52, 104, 6), 3, Hex(0x44FFFFFF));
    Fill(c, Box(mx + 22, my + 52, 72, 6), 3, accent);
    Disc(c, mx + 94, my + 55, 5.5f, Rgb(0xFFFFFF));
    Fill(c, Box(mx + 144, my + 49, 28, 12), 6, Rgb(0x10B981));
    Disc(c, mx + 165, my + 55, 4.5f, Rgb(0xFFFFFF));
}

float PageHeroPreview(ID2D1DeviceContext* c, const char* icon, const std::wstring& pageName, const D2D1_RECT_F& b, const Palette& p) {
    constexpr float kHeroH = 104.f;
    if (!c) return kHeroH;
    const float x = b.left, y = b.top, w = b.right - b.left, h = kHeroH;
    const D2D1_RECT_F card = Box(x, y, w, h);
    const D2D1_COLOR_F accent = BadgeColor(icon);
    D2D1_COLOR_F gradA = accent;
    gradA.a = .16f;
    D2D1_COLOR_F gradB = p.card;
    Fill(c, card, 22, p.card);
    Gradient(c, card, 22, D2D1::Point2F(x, y), D2D1::Point2F(x + w * .65f, y + h), gradA, gradB);
    Stroke(c, card, 22, p.stroke, 1.f);

    // Left: Large colorful badge + clear contextual caption.
    DrawColorBadge(c, icon, D2D1::Point2F(x + 40, y + h * .5f), 46.f, true);
    const float textW = std::max(80.f, w - 304.f);
    Words(c, pageName, 17, DWRITE_FONT_WEIGHT_BOLD, Align::Leading, Box(x + 76, y + 22, textW, 26), p.text);
    const std::string_view id(icon ? icon : "");
    Words(c, PageHint(id), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, Box(x + 76, y + 50, textW, 30), p.muted);

    // Right: Crisp miniature visual mockup illustration (196 x 78) tailored to the page category.
    const float mx = x + w - 214, my = y + 13, mw = 196, mh = 78;
    const D2D1_RECT_F mock = Box(mx, my, mw, mh);
    D2D1_COLOR_F skyA = accent;
    skyA.a = .85f;
    D2D1_COLOR_F skyB = Rgb(0x1E293B, .92f);
    Gradient(c, mock, 14, D2D1::Point2F(mx, my), D2D1::Point2F(mx + mw, my + mh), skyA, skyB);
    if (id == "desktops" || id == "home" || id == "settings") DrawDesktopMock(c, mx, my, mw, mh);
    else if (id == "apps" || id == "search") DrawLauncherMock(c, mx, my, mw, mh);
    else if (id == "play" || id == "music") DrawPlayerMock(c, mx, my, mw, mh);
    else if (id == "notification") DrawNoticeMock(c, mx, my, mw, mh);
    else DrawControlsMock(c, mx, my, mw, accent);
    return kHeroH;
}

static void DrawVersionCard(ID2D1DeviceContext*& context, bool& fluidUi, bool& glass, bool& modern,
    D2D1_MATRIX_3X2_F& before) {
    D2D1_COLOR_F card = Hex(fluidUi ? 0x66F4EEF8 : glass ? 0x589BA6B1 : 0x747E878C);
    D2D1_COLOR_F rim = fluidUi ? fluid::Pale(176) : Hex(0x78FFFFFF);
    float rimWidth = fluidUi ? .9f : .7f;
    auto piece = [&](const D2D1_RECT_F& box, float radius) {
        Fill(context, box, radius, card);
        if (!glass) return;
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(rim, brush.Put());
        context->DrawRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get(), rimWidth);
    };
    float round = fluidUi ? 12.f : 12.f;
    for (float x : {9.f, 69.f}) {
        piece(Box(x, 11, 52, 24), round);
        Disc(context, x + 12, 23, 8, Rgb(0xF4F8F5));
        Fill(context, Box(x + 25, 20, 18, 3), 1.5f, Hex(0xDAFFFFFF));
    }
    piece(Box(9, 41, 112, 25), 12);
    for (int i = 0; i < 4; ++i) Disc(context, 25 + float(i) * 27, 53.5f, 7.5f, Hex(0x70FFFFFF));
    for (int i = 0; i < 2; ++i) {
        float top = 72 + float(i) * 21;
        piece(Box(9, top, modern ? 88.f : 112.f, 16), 8);
        Fill(context, Box(9, top, i == 0 ? 58.f : 31.f, 16), 8, Rgb(0xF4F8F5));
        if (modern) Disc(context, 113, top + 8, 8, Hex(0x90FFFFFF));
        else Disc(context, 110, top + 8, 5, Hex(0x90FFFFFF));
    }
    piece(Box(9, 114, 112, 9), 4.5f);
    if (fluidUi) {
        D2D1_RECT_F tag = Box(80, 2, 46, 13);
        Fill(context, tag, 6.5f, Rgb(update::Beta() ? 0xFF8A3D : 0x3B82F6));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Rgb(0xFFFFFF), brush.Put());
        Text::Draw(context, update::Beta() ? L"BETA" : L"10.0", Text::Format(8.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center), tag, brush.Get());
    }
    context->SetTransform(before);
}

void VersionPreview(ID2D1DeviceContext* context, int version, const D2D1_RECT_F& at) {
    if (!context) return;
    bool glass = version >= 95, modern = version >= 90, fluidUi = version >= 100;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(at.left, at.top) * before);
    Fill(context, Box(0, 0, 130, 132), 16, Rgb(glass ? 0x456A7A : 0x454B50));
    if (glass) {
        D2D1_RECT_F glow = Box(4, 4, 122, 124);
        D2D1_COLOR_F light = fluid::Glow(255);
        if (fluidUi) Gradient(context, glow, 13, D2D1::Point2F(34, 4), D2D1::Point2F(96, 128), Rgb(0x7C5CB8), light.a > 0 ? light : Rgb(0x586A9A));
        else Gradient(context, glow, 13, D2D1::Point2F(4, 4), D2D1::Point2F(126, 90), Rgb(0x008080), Rgb(0x6495ED));
        if (fluidUi) {
            Lamp(context, glow, 13, .15f, .04f, D2D1::ColorF(1, 1, 1, 150 / 255.f));
            Lamp(context, glow, 13, .92f, 1, fluid::Glow(190));
        }
    }
    DrawVersionCard(context, fluidUi, glass, modern, before);
}

void DesktopStylePreview(ID2D1DeviceContext* context, int style, const D2D1_RECT_F& at) {
    if (!context) return;
    const float w = 190, h = 112;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale((at.right - at.left) / w, (at.bottom - at.top) / h) *
                          D2D1::Matrix3x2F::Translation(at.left, at.top) * before);
    Gradient(context, Box(0, 0, w, h), 11, D2D1::Point2F(0, 0), D2D1::Point2F(w, h), Rgb(0x6C8DF2), Rgb(0xB07CE8));
    Fill(context, Box(46, style <= 0 ? 16.f : 24.f, 98, 52), 7, Hex(0xD9FFFFFF));
    const D2D1_COLOR_F apps[] = {Rgb(0xEF741D), Rgb(0x55AF39), Rgb(0x7868CF), Rgb(0xDA9B20)};
    if (style == 2) {
        Fill(context, Box(0, h - 13, w, 13), 0, Hex(0x59FFFFFF));
        Fill(context, Box(w / 2 - 42, h - 10, 28, 7), 3.5f, Hex(0xCCFFFFFF));
        for (int i = 0; i < 4; ++i) Fill(context, Box(w / 2 - 8 + float(i) * 11, h - 10, 7, 7), 2, apps[i]);
        for (int i = 0; i < 3; ++i) Fill(context, Box(w - 28 + float(i) * 8, h - 8, 3, 3), 1.5f, Hex(0xE6FFFFFF));
        Fill(context, Box(5, 3, 26, 3), 1.5f, Hex(0xE6FFFFFF));
        Fill(context, Box(w - 44, 2, 39, 5), 2.5f, Hex(0xB3FFFFFF));
    } else {
        Fill(context, Box(w / 2 - 52, h - 20, 104, 16), 4, Hex(0xCC1B1C22));
        Disc(context, w / 2 - 41, h - 12, 4, Rgb(0xE9EDF5));
        for (int i = 0; i < 4; ++i) Fill(context, Box(w / 2 - 30 + float(i) * 13, h - 16, 8, 8), 2.5f, apps[i]);
        Fill(context, Box(w - 42, h - 16, 30, 8), 4, Hex(0x99FFFFFF));
    }
    if (style < 0) {
        for (float y : {24.f, 36.f, 48.f}) Fill(context, Box(58, y, 74, 4), 2, Hex(0xB3FFFFFF));
        Disc(context, 89, 26, 5, Rgb(0x3478FD));
        Disc(context, 73, 38, 5, Rgb(0x3478FD));
        Disc(context, 113, 50, 5, Rgb(0x3478FD));
    }
    if (style == 1) Fill(context, Box(w / 2 - 26, 5, 52, 13), 6.5f, Rgb(0x111114));
    context->SetTransform(before);
}

void ChargePreviewStart() { chargeStarted = GetTickCount64(); }

bool ChargePreviewRunning() { return chargeStarted && GetTickCount64() - chargeStarted < 3900; }

void ChargePreview(ID2D1DeviceContext* context, float x, float middle) {
    if (!context) return;
    bool connected = false;
    int level = BatteryLevel(connected);
    if (level < 0) level = 72;
    BatteryCharge charge;
    bool running = chargeStarted && ChargeAt(double(GetTickCount64() - chargeStarted) / 1000, charge);
    // The capsule here grows from 56 to 90, to the right, keeping its left edge.
    float width = 56 + (running ? 34 * charge.morph : 0);
    charge.morph = 0;
    DrawBatteryPill(context, D2D1::RectF(x, middle - 12, x + width, middle + 12), level, running, running ? &charge : nullptr);
}

void Picture(ID2D1DeviceContext* context, const std::wstring& path, const D2D1_RECT_F& box, float radius) {
    static std::map<std::wstring, Com<ID2D1Bitmap>> cache;
    if (!context) return;
    auto found = cache.find(path);
    if (found == cache.end()) {
        if (cache.size() >= 4) cache.clear();
        found = cache.emplace(path, Com<ID2D1Bitmap>()).first;
        auto* wic = Graphics::Instance().Wic();
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        Com<IWICBitmapScaler> scaler;
        Com<IWICFormatConverter> converter;
        UINT w = 0, h = 0;
        if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) &&
            SUCCEEDED(decoder->GetFrame(0, frame.Put())) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h &&
            SUCCEEDED(wic->CreateBitmapScaler(scaler.Put())) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), std::min(w, 600u), std::max(1u, UINT(double(std::min(w, 600u)) * h / w)),
                                         WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(wic->CreateFormatConverter(converter.Put())) &&
            SUCCEEDED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                            WICBitmapPaletteTypeCustom)))
            context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(found->second.Put()));
    }
    if (found->second) draw::Cover(context, found->second.Get(), box, radius);
}

D2D1_COLOR_F WallpaperAccent() { return fluid::WallpaperLight(); }

}  // namespace otb::settings
