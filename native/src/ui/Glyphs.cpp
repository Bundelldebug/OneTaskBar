#include "ui/Glyphs.h"
#include "gfx/Colours.h"
#include "ui/Access.h"
#include "ui/OutputIcons.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <utility>

#include "ui/Text.h"

namespace otb {

namespace {

using P = D2D1_POINT_2F;
inline P Pt(float x, float y) { return D2D1::Point2F(x, y); }

ID2D1StrokeStyle* Round() {
    static Com<ID2D1StrokeStyle> style = [] {
        Com<ID2D1StrokeStyle> made;
        auto properties = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                      D2D1_LINE_JOIN_ROUND);
        Graphics::Instance().D2DFactory()->CreateStrokeStyle(properties, nullptr, 0, made.Put());
        return made;
    }();
    return style.Get();
}

// One open or closed figure from points (lines), as Geometry.Parse("M.. L.. ..").
Com<ID2D1PathGeometry> Poly(std::initializer_list<P> points, bool closed) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return {};
    auto it = points.begin();
    sink->BeginFigure(*it, closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    for (++it; it != points.end(); ++it) sink->AddLine(*it);
    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->Close();
    return path;
}

Com<ID2D1PathGeometry> Curve(P start, P control1, P control2, P end) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return {};
    sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(control1, control2, end));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    return path;
}

Com<ID2D1PathGeometry> Quad(P start, P control, P end) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return {};
    sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(control, end));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    return path;
}

static void ReadPathCommand(auto& sink, const char*& at, auto& number, auto& point, char& command, bool& open, auto& finish) {
    switch (command) {
    case 'M': {
        finish(false);
        sink->BeginFigure(point(), D2D1_FIGURE_BEGIN_FILLED);
        open = true;
        command = 'L';  // further pairs are lines
        break;
    }
    case 'L': sink->AddLine(point()); break;
    case 'Q': {
        P control = point();
        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(control, point()));
        break;
    }
    case 'C': {
        P a = point();
        P b = point();
        sink->AddBezier(D2D1::BezierSegment(a, b, point()));
        break;
    }
    case 'A': {
        float rx = number(), ry = number(), rotation = number(), large = number(), sweep = number();
        P end = point();
        sink->AddArc(D2D1::ArcSegment(end, D2D1::SizeF(rx, ry), rotation,
                                      sweep != 0 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                      large != 0 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        break;
    }
    case 'Z':
    case 'z': finish(true); break;
    default: ++at; break;
    }
}

static Com<ID2D1PathGeometry> ReadPathNumber(auto& path, auto& sink, const char*& at) {
    auto skip = [&] {
        while (*at == ' ' || *at == ',') ++at;
    };
    auto number = [&] {
        skip();
        char* end = nullptr;
        float value = std::strtof(at, &end);
        at = end;
        return value;
    };
    auto point = [&] {
        float x = number();
        float y = number();
        return Pt(x, y);
    };
    auto numberNext = [&] {
        skip();
        return (*at >= '0' && *at <= '9') || *at == '-' || *at == '.';
    };
    char command = 0;
    bool open = false;
    auto finish = [&](bool closed) {
        if (!open) return;
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        open = false;
    };
    while (true) {
        skip();
        if (!*at) break;
        if (std::isalpha(static_cast<unsigned char>(*at))) command = *at++;
        else if (!numberNext()) break;
        ReadPathCommand(sink, at, number, point, command, open, finish);
    }
    finish(false);
    sink->Close();
    return path;
}

// A WPF path string ("M2,7 L2,4 Q2,2 4,2 ... A9,8 0 0 1 21,20 Z"), absolute commands M L Q C A Z only, as the C#
// Paint.Icon paths use. Figures are hollow unless closed with Z.
Com<ID2D1PathGeometry> SvgPath(const char* text) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return {};
    const char* at = text;
    return ReadPathNumber(path, sink, at);
}

}  // namespace

Com<ID2D1PathGeometry> glyphs::Path(const char* text) { return SvgPath(text); }

namespace glyphs {
static bool DrawCheckMark(const std::string& kind, auto& stroke) {
    // QuickSettingIcons.
    static const std::pair<const char*, const char*> kPreferenceIcons[] = {
        {"check", "M5,12.5 L10,17.5 19.5,7"},
        {"blur", "M4,5 L4,19 M9,3 L9,21 M14,5 L14,19 M19,8 L19,16"},
        {"charge-motion", "M14,1 L6,13 12,13 10,23 19,10 13,10 Z M3,6 L1,10 M21,14 L23,18"},
        {"hover", "M4,2 L4,19 9,14 13,22 17,20 13,12 21,11 Z"},
        {"running-dots", "M3,3 L21,3 21,17 3,17 Z M6,21 L7,21 M11,21 L12,21 M16,21 L17,21"},
        {"seconds", "M12,2 A10,10 0 1 1 11.9,2 M12,5 L12,12 17,16 M12,2 L12,3"},
        {"notification-popups", "M2,4 L22,4 22,18 14,18 9,22 9,18 2,18 Z M6,9 L18,9 M6,13 L14,13"},
        {"buds-popup", "M3,5 C3,1 9,1 9,5 L9,13 6,17 6,9 M15,5 C15,1 21,1 21,5 L21,13 18,17 18,9 M9,21 L15,21"},
        {"dock-theme", "M12,2 A10,10 0 1 1 11.9,2 M12,2 L12,22 M3,8 L9,8 M2,12 L9,12 M3,16 L9,16"},
        {"solid-dock", "M3,4 L21,4 21,20 3,20 Z M4,5 L20,19 M9,5 L20,14 M4,10 L14,20"},
        {"duo", "M4,17 A9,9 0 1 1 20,17 M8,12 Q12,8 16,12 M10,15 Q12,13 14,15 M8,21 L8.2,21 M12,22 L12.2,22 M16,21 L16.2,21"},
        {"numbers", "M9,2 L5,22 M18,2 L14,22 M3,8 L22,8 M1,16 L20,16"},
        {"window-drop", "M2,4 L22,4 22,21 2,21 Z M12,4 L12,21 M5,10 L8,13 5,16 M19,10 L16,13 19,16"},
        {"cover", "M2,2 L22,2 22,22 2,22 Z M5,18 L10,11 14,15 18,9 21,14 M7,6 A1,1 0 1 1 6.9,6"},
        {"charge-sound", "M9,1 L3,12 8,12 6,22 15,9 10,9 Z M17,8 Q22,12 17,16 M19,4 Q27,12 19,20"},
        {"emergency-exit", "M10,2 L3,2 3,22 10,22 M9,12 L23,12 M18,7 L23,12 18,17"},
        {"native-start", "M2,5 L22,5 22,20 2,20 Z M8,9 L12,9 12,13 8,13 Z M14,9 L18,9 18,13 14,13 Z M8,16 L18,16"},
        {"native-search", "M10,3 A7,7 0 1 1 9.9,3 M15,15 L22,22 M6,7 L13,7 M6,11 L13,11"},
        {"native-switcher", "M2,7 L17,7 17,22 2,22 Z M7,2 L22,2 22,17 M7,12 L12,12 M10,10 L12,12 10,14"},
        {"native-center", "M2,3 L22,3 22,21 2,21 Z M8,3 L8,21 M12,8 L19,8 M12,12 L19,12 M12,16 L16,16"},
        {"native-quick", "M3,3 L9,3 9,9 3,9 Z M15,3 L21,3 21,9 15,9 Z M3,15 L9,15 9,21 3,21 Z M18,14 L18,22 M14,18 L22,18"},
        {"native-button", "M3,3 L10,3 10,10 3,10 Z M14,3 L21,3 21,10 14,10 Z M3,14 L10,14 10,21 3,21 Z M15,14 L15,22 18,19 22,19 Z"},
        // The settings window's own.
        {"info", "M12,2 A10,10 0 1 1 11.9,2 M12,11 L12,17 M12,7 L12,7.2"},
        {"clock", "M12,2 A10,10 0 1 1 11.9,2 M12,6 L12,12 16,14.5"},
        {"weather", "M7,19 A5,5 0 0 1 7,9 A6,6 0 0 1 18.5,10.5 A4.3,4.3 0 0 1 18,19 Z"},
        {"sliders", "M3,6 L13,6 M19,6 L21,6 M16,3 L16,9 M3,12 L5,12 M11,12 L21,12 M8,9 L8,15 M3,18 L13,18 M19,18 L21,18 M16,15 L16,21"},
        {"palette", "M12,2 A10,10 0 1 0 12,22 Q14.5,22 14,19.5 Q13.5,16 17,16 L19,16 Q22,16 22,12 A10,10 0 0 0 12,2 Z M7,13 L7.2,13 M8.5,8 L8.7,8 M14,7 L14.2,7"},
        {"widgets", "M3,3 L10,3 10,13 3,13 Z M14,3 L21,3 21,9 14,9 Z M14,13 L21,13 21,21 14,21 Z M3,17 L10,17 10,21 3,21 Z"},
        {"dock", "M2,4 L22,4 22,20 2,20 Z M7,16 L17,16"},
        {"topbar", "M2,4 L22,4 22,20 2,20 Z M5.5,8 L9,8 M15,8 L18.5,8"},
        {"island", "M2,4 L22,4 22,20 2,20 Z M10,7 L14,7 A1.5,1.5 0 0 1 14,10 L10,10 A1.5,1.5 0 0 1 10,7 Z"},
        {"eye", "M2,12 Q12,1 22,12 Q12,23 2,12 Z M12,9 A3,3 0 1 1 11.9,9"},
        {"hidden", "M2,12 Q12,1 22,12 Q12,23 2,12 Z M12,9 A3,3 0 1 1 11.9,9 M4,20 L20,4"},
        {"archive", "M3,4 L21,4 21,9 3,9 Z M5,9 L5,20 19,20 19,9 M10,13 L14,13"},
        {"download", "M12,3 L12,15 M7,10 L12,15 17,10 M4,17 L4,21 20,21 20,17"},
        {"sparkle", "M11,2 C11,8 13,10 19,11 C13,12 11,14 11,20 C11,14 9,12 3,11 C9,10 11,8 11,2 Z M19,16.5 L19,21.5 M16.5,19 L21.5,19"},
        {"rest", "M4,8 L17,8 17,16 Q17,20 13,20 L8,20 Q4,20 4,16 Z M17,10 L19,10 Q22,10 22,12.5 Q22,15 19,15 L17,15 M8,2 L8,5 M13,2 L13,5"},
        {"glass", "M12,2 Q19,10 19,15 A7,7 0 0 1 5,15 Q5,10 12,2 Z M9,15 Q9,18 12,18.5"},
        {"trash", "M4,6 L20,6 M9,6 L9,3 15,3 15,6 M6,6 L7,21 17,21 18,6 M10,10 L10,17 M14,10 L14,17"},
        {"key", "M7,8 A5,5 0 1 1 6.9,8 M12,13 L22,13 22,17 M18,13 L18,16"},
        {"resize", "M4,10 L4,4 10,4 M4,4 L10.5,10.5 M20,14 L20,20 14,20 M20,20 L13.5,13.5"},
        {"layers", "M12,3 L22,8 12,13 2,8 Z M2,12.5 L12,17.5 22,12.5 M2,17 L12,22 22,17"},
        {"notification-sync", "M6,16 L6,9 A6,6 0 0 1 18,9 L18,16 21,18 3,18 Z M9,21 Q12,24 15,21 M1,9 L1,13 M23,9 L23,13"},
    };
    for (const auto& [name, path] : kPreferenceIcons)
        if (kind.compare(5, std::string::npos, name) == 0) {
            stroke(SvgPath(path), 1.8f);
            return true;
        }
    return false;
}

static void DrawWifiMark(ID2D1DeviceContext*& context, const std::string& kind, auto& wifi, auto& brush, auto& line,
    auto& stroke, auto& dot) {
    WifiMark mark = wifi ? *wifi : WifiMark{};
    bool badge = kind == "wifi" && mark.generation >= 4 && mark.generation <= 7;
    int bars = kind == "wifi" ? mark.bars : 0;
    int traffic = kind == "wifi" ? mark.traffic : -1;
    D2D1_MATRIX_3X2_F box;
    context->GetTransform(&box);
    if (!badge && traffic < 0) context->SetTransform(D2D1::Matrix3x2F::Translation(1.5f, 0) * box);
    Com<ID2D1PathGeometry> waves[3] = {Curve(Pt(7.2f, 15.1f), Pt(8.9f, 13.4f), Pt(11.1f, 13.4f), Pt(12.8f, 15.1f)),
                                       Curve(Pt(4.3f, 11.9f), Pt(7.6f, 8.7f), Pt(12.4f, 8.7f), Pt(15.7f, 11.9f)),
                                       Curve(Pt(1.4f, 8.7f), Pt(6.2f, 3.9f), Pt(13.8f, 3.9f), Pt(18.6f, 8.7f))};
    for (int i = 0; i < 3; ++i) {
        brush->SetOpacity(bars > i ? 1.f : .2f);
        stroke(waves[i], 2.f);
    }
    brush->SetOpacity(1);
    dot(10, 18.9f, 1.35f);
    context->SetTransform(box);
    if (badge) {
        std::wstring label = std::to_wstring(mark.generation);
        Text::Draw(context, label, Text::Message(7.4f, DWRITE_FONT_WEIGHT_BOLD, Align::Leading, true),
                   D2D1::RectF(19, .2f, 40, 20), brush.Get());
    }
    if (traffic >= 0) {
        brush->SetOpacity((traffic & 1) ? 1.f : .38f);
        stroke(Poly({Pt(18.5f, 22), Pt(18.5f, 16)}, false), 1.25f);
        stroke(Poly({Pt(16.8f, 17.7f), Pt(18.5f, 16), Pt(20.2f, 17.7f)}, false), 1.25f);
        brush->SetOpacity((traffic & 2) ? 1.f : .38f);
        stroke(Poly({Pt(22.5f, 16), Pt(22.5f, 22)}, false), 1.25f);
        stroke(Poly({Pt(20.8f, 20.3f), Pt(22.5f, 22), Pt(24.2f, 20.3f)}, false), 1.25f);
        brush->SetOpacity(1);
    }
    if (kind == "wifi-off") line(3, 3, 21, 21);
    else if (kind == "wifi-disconnected") {
        line(18, 15, 22, 19);
        line(22, 15, 18, 19);
    }
}

static void DrawSettingsMark(const std::string& kind, auto& fill) {
    // Gear(8, 3.5) / Gear(6, 4.2): points on radii 8.3 / 10.6, a round hole, even-odd.
    Com<ID2D1PathGeometry> gear;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(gear.Put());
    Com<ID2D1GeometrySink> sink;
    if (gear && SUCCEEDED(gear->Open(sink.Put()))) {
        sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
        int teeth = kind == "windows-settings" ? 6 : 8;
        float hole = kind == "windows-settings" ? 4.2f : 3.5f;
        for (int i = 0; i < teeth * 6; ++i) {
            float angle = i / (teeth * 6.f) * 2 * 3.14159265f - 3.14159265f / 2, radius = i % 6 == 0 || i % 6 == 5 ? 8.3f : 10.6f;
            P point = Pt(12 + radius * std::cos(angle), 12 + radius * std::sin(angle));
            if (i == 0) sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
            else sink->AddLine(point);
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->BeginFigure(Pt(12 + hole, 12), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddArc(D2D1::ArcSegment(Pt(12 - hole, 12), D2D1::SizeF(hole, hole), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink->AddArc(D2D1::ArcSegment(Pt(12 + hole, 12), D2D1::SizeF(hole, hole), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        fill(gear);
    }
}

static void DrawVolumeMark(const std::string& kind, auto& line, auto& stroke, auto& fill) {
    auto body = Poly({Pt(3, 9), Pt(7, 9), Pt(12, 5), Pt(12, 19), Pt(7, 15), Pt(3, 15)}, true);
    fill(body);
    stroke(body, .6f);
    if (kind == "mute") {
        line(16, 9, 22, 15);
        line(22, 9, 16, 15);
    } else {
        stroke(Quad(Pt(15.5f, 8), Pt(19.5f, 12), Pt(15.5f, 16)), 1.8f);
        if (kind != "volume-low") stroke(Quad(Pt(18.5f, 4.5f), Pt(25, 12), Pt(18.5f, 19.5f)), 1.8f);
    }
}

static void DrawAppGrid(ID2D1DeviceContext*& context, auto& brush, auto& line) {
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1, 5, 23, 19), 2.5f, 2.5f), brush.Get(), 1.8f, Round());
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 5; ++x) {
            float left = 4 + x * 3.6f, top = 8 + y * 3.3f;
            context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + 1.5f, top + 1.5f), .2f, .2f), brush.Get());
        }
    line(7, 16, 17, 16);
}

static void DrawPowerSymbol(auto& line, auto& dot) {
    dot(12, 12, 4.2f);
    for (int i = 0; i < 8; ++i) {
        float a = i * 3.14159265f / 4;
        line(12 + 8 * std::cos(a), 12 + 8 * std::sin(a), 12 + 10.6f * std::cos(a), 12 + 10.6f * std::sin(a));
    }
}

static void DrawRepeatMark(const std::string& kind, auto& line, auto& stroke) {
    stroke(SvgPath("M4,9 L4,7 Q4,5 6,5 L20,5 M16,1 L20,5 16,9 M20,15 L20,17 Q20,19 18,19 L4,19 M8,15 L4,19 8,23"), 1.8f);
    if (kind == "repeat-one") {
        line(10, 11, 12, 9);
        line(12, 9, 12, 15);
    }
}

static void DrawClockMark(ID2D1DeviceContext*& context, auto& brush, auto& line) {
    context->DrawEllipse(D2D1::Ellipse(Pt(12, 13.5f), 8.5f, 8.5f), brush.Get(), 1.8f, Round());
    line(9.5f, 1.8f, 14.5f, 1.8f);
    line(12, 1.8f, 12, 5);
    line(18.5f, 7, 20.5f, 5);
    line(12, 13.5f, 15.5f, 10);
}

static void DrawControlDots(ID2D1DeviceContext*& context, auto& brush, auto& line, auto& dot) {
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3, 5, 21, 22), 3, 3), brush.Get(), 1.8f);
    line(3, 10, 21, 10);
    line(8, 2, 8, 7);
    line(16, 2, 16, 7);
    dot(8, 15, 1.2f);
    dot(15, 15, 1.2f);
}

static void DrawSkipMark(ID2D1DeviceContext*& context, const std::string& kind, auto& brush, auto& fill) {
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    if (kind == "previous") context->SetTransform(D2D1::Matrix3x2F::Scale(-1, 1, Pt(12, 12)) * before);
    fill(SvgPath("M4,4 L17,12 4,20 Z"));
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(18, 4, 21, 20), 1, 1), brush.Get());
    context->SetTransform(before);
}

static void DrawBoltPath(ID2D1DeviceContext*& context, auto& brush, auto& line, auto& stroke) {
    // watch, tablet and game pad, from the C# Paint.Icon paths.
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(6, 6, 18, 18), 4, 4), brush.Get(), 1.8f, Round());
    stroke(SvgPath("M9,6 L9.5,2 L14.5,2 L15,6 M9,18 L9.5,22 L14.5,22 L15,18"), 1.8f);
    line(12, 12, 12, 9);
    line(12, 12, 14, 13);
}

static bool PrepareGlyphTransform(ID2D1DeviceContext*& context, const std::string& kind, D2D1_COLOR_F& color,
    D2D1_POINT_2F& center, float& glyphSize, D2D1_MATRIX_3X2_F& outer) {
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Scale(glyphSize / 24, glyphSize / 24) *
                          D2D1::Matrix3x2F::Translation(center.x - glyphSize / 2, center.y - glyphSize / 2) * outer);
    if (output_icons::Draw(context, kind, color)) {
        context->SetTransform(outer);
        return true;
    }
    return false;
}
}  // namespace glyphs

namespace glyphs {
static bool DrawConnectivity(auto& context, auto& kind, auto& wifi, auto& brush, auto& line, auto& stroke, auto& fill,
    auto& dot) {
    if (kind == "wifi" || kind == "wifi-off" || kind == "wifi-disconnected") {
        DrawWifiMark(context, kind, wifi, brush, line, stroke, dot);
    } else if (kind == "volume" || kind == "mute" || kind == "volume-low") {
        DrawVolumeMark(kind, line, stroke, fill);
    } else if (kind == "up") {
        line(5, 15, 12, 8);
        line(12, 8, 19, 15);
    } else if (kind == "apps") {
        for (int i = 0; i < 9; ++i) dot(5 + float(i % 3) * 7, 5 + float(i / 3) * 7, 1.5f);
    } else if (kind == "dock-search") {
        context->DrawEllipse(D2D1::Ellipse(Pt(10.3f, 10.3f), 6.8f, 6.8f), brush.Get(), 1.9f, Round());
        line(15.3f, 15.3f, 21, 21, 1.9f);
    } else if (kind == "dock-desktops") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(7, 3, 22, 21), 3, 3), brush.Get(), 1.8f);
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 6, 4, 18), 1, 1), brush.Get(), 1.8f);
    } else if (kind == "task-manager") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 2, 22, 22), 3, 3), brush.Get(), 1.8f);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(6, 12, 8.5f, 18), .6f, .6f), brush.Get());
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(10.8f, 6, 13.3f, 18), .6f, .6f), brush.Get());
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(15.5f, 9, 18, 18), .6f, .6f), brush.Get());
    } else if (kind == "calendar") {
        DrawControlDots(context, brush, line, dot);
    } else if (kind == "cast") {
        stroke(SvgPath("M3,8 L3,4 Q3,2 5,2 L21,2 Q23,2 23,4 L23,17 Q23,19 21,19 L16,19"), 1.8f);
        stroke(SvgPath("M2,15 A7,7 0 0 1 9,22"), 1.8f);
        stroke(SvgPath("M2,10 A12,12 0 0 1 14,22"), 1.8f);
        dot(2.5f, 21.5f, 1.3f);
    } else {
        return false;
    }
    return true;
}

static bool DrawNavigation(auto& context, auto& kind, auto& brush, auto& line, auto& stroke) {
    if (kind == "show-desktop") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 3, 22, 18), 2, 2), brush.Get(), 1.8f, Round());
        line(12, 18, 12, 22);
        line(8, 22, 16, 22);
    } else if (kind == "search") {
        context->DrawEllipse(D2D1::Ellipse(Pt(10, 10), 6.5f, 6.5f), brush.Get(), 1.8f, Round());
        line(15, 15, 22, 22);
    } else if (kind == "close") {
        line(6, 6, 18, 18);
        line(18, 6, 6, 18);
    } else if (kind == "user") {
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 7), 4, 4), brush.Get(), 1.8f, Round());
        stroke(SvgPath("M3,22 L3,20 A9,8 0 0 1 21,20 L21,22"), 1.8f);
    } else if (kind == "folder") {
        stroke(SvgPath("M2,7 L2,4 Q2,2 4,2 L10,2 13,5 20,5 Q22,5 22,7 L22,20 Q22,22 20,22 L4,22 Q2,22 2,20 Z M2,9 L22,9"), 1.8f);
    } else if (kind == "phone") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(6, 1, 18, 23), 2.5f, 2.5f), brush.Get(), 1.8f, Round());
        line(10, 4, 14, 4);
        line(10, 20, 14, 20);
    } else if (kind == "home") {
        stroke(SvgPath("M2,11 L12,2 22,11 M5,9 L5,21 10,21 10,14 14,14 14,21 19,21 19,9"), 1.8f);
    } else if (kind == "power") {
        stroke(SvgPath("M12,1 L12,12 M7,4 A9,9 0 1 0 17,4"), 1.8f);
    } else if (kind == "repeat" || kind == "repeat-one") {
        DrawRepeatMark(kind, line, stroke);
    } else if (kind == "edit") {
        stroke(SvgPath("M4,16 L16,4 Q18,2 20,4 Q22,6 20,8 L8,20 3,21 Z M14,6 L18,10"), 1.8f);
    } else {
        return false;
    }
    return true;
}

static bool DrawDesktop(auto& context, auto& kind, auto& brush, auto& line, auto& stroke) {
    if (kind == "back") {
        line(15, 5, 8, 12);
        line(8, 12, 15, 19);
    } else if (kind == "notification") {
        stroke(SvgPath("M4,17 L6,14 6,9 A6,6 0 0 1 18,9 L18,14 20,17 Z M10,21 Q12,23 14,21 M12,1 L12,3"), 1.8f);
    } else if (kind == "dex-capture") {
        stroke(SvgPath("M3,8 L3,3 8,3 M16,3 L21,3 21,8 M21,16 L21,21 16,21 M8,21 L3,21 3,16"), 1.8f);
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(8, 8, 16, 16), 2, 2), brush.Get(), 1.8f, Round());
    } else if (kind == "windows-start") {
        for (float x : {2.f, 13.f})
            for (float y : {2.f, 13.f}) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + 9, y + 9), .5f, .5f), brush.Get());
    } else if (kind == "dex-home") {
        context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(12, 12), 7.5f, 7.5f), brush.Get(), 1.8f);
    } else if (kind == "dex-recents") {
        line(5, 5, 5, 19);
        line(12, 5, 12, 19);
        line(19, 5, 19, 19);
    } else if (kind == "dex-desktop") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(4, 5, 20, 16), 2, 2), brush.Get(), 1.8f, Round());
        line(9, 20, 15, 20);
    } else if (kind == "chevron") {
        line(8, 5, 15, 12);
        line(15, 12, 8, 19);
    } else if (kind == "rotation") {
        stroke(SvgPath("M3,11 A9,9 0 0 1 20,6 M17,3 L21,6 17,9 M21,13 A9,9 0 0 1 4,18 M7,15 L3,18 7,21"), 1.8f);
    } else {
        return false;
    }
    return true;
}

static bool DrawPhone(auto& context, auto& kind, auto& brush, auto& line, auto& stroke, auto& fill) {
    if (kind == "network" || kind == "network-off") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3, 3, 21, 15), 2, 2), brush.Get(), 1.8f, Round());
        line(12, 15, 12, 21);
        line(7, 21, 17, 21);
        if (kind == "network-off") line(3, 22, 22, 2);
    } else if (kind == "bluetooth") {
        stroke(SvgPath("M6,6 L18,17 12,22 12,2 18,7 6,18"), 1.8f);
    } else if (kind == "battery") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1, 6, 21, 18), 3, 3), brush.Get(), 1.8f, Round());
        line(23, 10, 23, 14);
        fill(SvgPath("M12,7 L7,13 11,13 10,17 17,10 13,10 Z"));
    } else if (kind == "battery-plain") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1, 6, 21, 18), 3, 3), brush.Get(), 1.8f, Round());
        line(23, 10, 23, 14);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(4, 9, 16, 15), 1, 1), brush.Get());
    } else if (kind == "message") {
        stroke(SvgPath("M5,3 L19,3 Q22,3 22,6 L22,15 Q22,18 19,18 L10,18 5,22 5,18 Q2,18 2,15 L2,6 Q2,3 5,3 Z M6,8 L18,8 M6,12 L14,12"), 1.8f);
    } else if (kind == "call") {
        stroke(SvgPath("M5,2 L9,6 7,10 Q9,15 14,17 L18,15 22,19 20,22 Q9,23 2,10 L2,5 Z"), 1.8f);
    } else if (kind == "photo") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 2, 22, 22), 3, 3), brush.Get(), 1.8f, Round());
        context->DrawEllipse(D2D1::Ellipse(Pt(8, 8), 2, 2), brush.Get(), 1.8f, Round());
        stroke(SvgPath("M3,19 L10,12 14,16 17,12 22,17"), 1.8f);
    } else if (kind == "send") {
        stroke(SvgPath("M2,3 L23,12 2,21 6,12 Z M6,12 L23,12"), 1.8f);
    } else if (kind == "focus") {
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 12), 10, 10), brush.Get(), 1.8f, Round());
        fill(SvgPath("M12,3 L12,12 20,7 A9,9 0 0 0 12,3 Z"));
    } else {
        return false;
    }
    return true;
}

static bool DrawUtilities(auto& context, auto& kind, auto& brush, auto& line, auto& stroke) {
    if (kind == "timer") {
        stroke(SvgPath("M6,3 L18,3 M6,21 L18,21 M7.5,3 C7.5,8 12,10 12,12 C12,14 7.5,16 7.5,21 M16.5,3 C16.5,8 12,10 12,12 C12,14 16.5,16 16.5,21"), 1.8f);
    } else if (kind == "record") {
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 12), 10, 10), brush.Get(), 1.8f, Round());
        context->FillEllipse(D2D1::Ellipse(Pt(12, 12), 5.5f, 5.5f), brush.Get());
    } else if (kind == "stopwatch") {
        DrawClockMark(context, brush, line);
    } else if (kind == "window") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 3, 22, 21), 2, 2), brush.Get(), 1.8f, Round());
        line(2, 8, 22, 8);
    } else if (kind == "keyboard") {
        DrawAppGrid(context, brush, line);
    } else if (kind == "computer") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 3, 22, 16), 2, 2), brush.Get(), 1.8f, Round());
        line(12, 16, 12, 21);
        line(7, 21, 17, 21);
    } else if (kind == "lock") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(5, 10, 19, 22), 2, 2), brush.Get(), 1.8f, Round());
        stroke(SvgPath("M8,10 L8,6 A4,4 0 0 1 16,6 L16,10"), 1.8f);
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(12, 15), 1.2f, 1.2f), brush.Get());
        line(12, 15, 12, 18);
    } else if (kind == "pin") {
        stroke(SvgPath("M8,3 L16,3 15,10 19,14 5,14 9,10 Z M12,14 L12,22"), 1.8f);
    } else if (kind == "shield") {
        stroke(SvgPath("M12,2 Q17,5 21,5 L21,12 Q20,19 12,23 Q4,19 3,12 L3,5 Q7,5 12,2 Z M12,3 L12,21 M4,11 L20,11"), 1.8f);
    } else if (kind == "laptop") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3.55f, 5.05f, 20.45f, 16.45f), 2.2f, 2.2f), brush.Get(), 1.7f, Round());
        context->FillRectangle(D2D1::RectF(2.2f, 18, 21.8f, 19.7f), brush.Get());
    } else {
        return false;
    }
    return true;
}

static bool DrawAccessories(auto& context, auto& kind, auto& brush, auto& line, auto& stroke, auto& dot) {
    if (kind == "microphone") {
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(8, 2, 16, 15), 4, 4), brush.Get());
        stroke(SvgPath("M5,11 L5,12 A7,7 0 0 0 19,12 L19,11 M12,19 L12,22 M8,22 L16,22"), 1.8f);
    } else if (kind == "clipboard") {
        stroke(SvgPath("M8,4.5 L6,4.5 A2,2 0 0 0 4,6.5 L4,20 A2,2 0 0 0 6,22 L18,22 A2,2 0 0 0 20,20 L20,6.5 A2,2 0 0 0 18,4.5 L16,4.5"), 1.8f);
        stroke(SvgPath("M9,2.5 L15,2.5 A1,1 0 0 1 16,3.5 L16,5.5 A1,1 0 0 1 15,6.5 L9,6.5 A1,1 0 0 1 8,5.5 L8,3.5 A1,1 0 0 1 9,2.5 Z"), 1.8f);
        line(8, 12, 16, 12);
        line(8, 16, 13, 16);
    } else if (kind == "watch") {
        DrawBoltPath(context, brush, line, stroke);
    } else if (kind == "tablet") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3, 2, 21, 22), 2.5f, 2.5f), brush.Get(), 1.8f, Round());
        line(11, 19, 13, 19);
    } else if (kind == "gamepad") {
        stroke(SvgPath("M7,8 L17,8 Q21,8 22,13 L22,16 Q22,19 19,19 Q17,19 15,16 L9,16 Q7,19 5,19 Q2,19 2,16 L2,13 Q3,8 7,8 Z M6,10.5 L6,14.5 M4,12.5 L8,12.5"), 1.8f);
        dot(16, 11.5f, .9f);
        dot(18, 13.5f, .9f);
    } else if (kind == "mouse") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(6, 2, 18, 22), 6, 6), brush.Get(), 1.8f, Round());
        line(12, 3, 12, 9);
        line(7, 10, 17, 10);
    } else if (kind == "brightness") {
        DrawPowerSymbol(line, dot);
    } else if (kind == "ethernet" || kind == "ethernet-off") {
        stroke(SvgPath("M4,3 L20,3 Q21,3 21,4 L21,14 17,14 17,18 7,18 7,14 3,14 3,4 Q3,3 4,3 Z"), 1.8f);
        for (int i = 0; i < 4; ++i) line(7.5f + i * 3, 6, 7.5f + i * 3, 9);
        line(12, 18, 12, 22);
        if (kind == "ethernet-off") line(4, 21, 21, 4);
    } else {
        return false;
    }
    return true;
}

static bool DrawSharing(auto& context, auto& kind, auto& brush, auto& line, auto& stroke, auto& fill) {
    if (kind == "moon") {
        fill(SvgPath("M16,2 A10,10 0 1 0 22,17 A10,10 0 0 1 16,2 Z"));
    } else if (kind == "scroll") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(6, 2, 18, 22), 6, 6), brush.Get(), 1.8f, Round());
        line(12, 6, 12, 10);
    } else if (kind == "startup") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3, 3, 21, 21), 3, 3), brush.Get(), 1.8f, Round());
        stroke(SvgPath("M12,18 L12,7 M7,12 L12,7 17,12"), 1.8f);
    } else if (kind == "night-light") {
        fill(SvgPath("M12,5 A9,9 0 1 0 20,17 A7.4,7.4 0 0 1 12,5 Z"));
        fill(SvgPath("M19,2 L20.1,4.4 22.5,5.5 20.1,6.6 19,9 17.9,6.6 15.5,5.5 17.9,4.4 Z"));
    } else if (kind == "smart-select") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3, 3, 21, 21), 4, 4), brush.Get(), 1.8f, Round());
        stroke(SvgPath("M12,6.5 C12,10 13,11 16.5,12 C13,13 12,14 12,17.5 C12,14 11,13 7.5,12 C11,11 12,10 12,6.5 Z"), 1.8f);
    } else if (kind == "second-screen") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 5, 22, 18), 2.2f, 2.2f), brush.Get(), 1.8f, Round());
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(9, 8, 22, 21), 2, 2), brush.Get(), 1.8f, Round());
        line(5, 21, 9, 21);
    } else if (kind == "storage-share") {
        stroke(SvgPath("M2.5,7 L2.5,5.5 Q2.5,4 4,4 L9,4 11.5,6.5 20,6.5 Q21.5,6.5 21.5,8 L21.5,18 Q21.5,19.5 20,19.5 L4,19.5 Q2.5,19.5 2.5,18 Z"), 1.8f);
        stroke(SvgPath("M8,14 L16,14 M13,11 L16,14 13,17"), 1.8f);
    } else if (kind == "quick-share") {
        stroke(SvgPath("M4.5,10 A8,8 0 0 1 18.5,6.5 M16,5 L18.7,6.6 17.3,9.4"), 1.8f);
        stroke(SvgPath("M19.5,14 A8,8 0 0 1 5.5,17.5 M8,19 L5.3,17.4 6.7,14.6"), 1.8f);
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 12), 2.6f, 2.6f), brush.Get(), 1.8f, Round());
    } else {
        return false;
    }
    return true;
}

static bool DrawPreferences(auto& context, auto& kind, auto& brush, auto& line, auto& stroke) {
    if (kind == "camera-share") {
        stroke(SvgPath("M2.5,8.5 Q2.5,6.5 4.5,6.5 L7.5,6.5 9,4 15,4 16.5,6.5 19.5,6.5 Q21.5,6.5 21.5,8.5 L21.5,18 Q21.5,20 19.5,20 L4.5,20 Q2.5,20 2.5,18 Z"), 1.8f);
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 13), 4.2f, 4.2f), brush.Get(), 1.8f, Round());
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 13), 1.3f, 1.3f), brush.Get(), 1.8f, Round());
    } else if (kind == "internet") {
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 12), 9.2f, 9.2f), brush.Get(), 1.8f, Round());
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 12), 4.4f, 9.2f), brush.Get(), 1.5f, Round());
        line(3.2f, 12, 20.8f, 12);
        stroke(SvgPath("M4.8,7.5 Q12,9.4 19.2,7.5 M4.8,16.5 Q12,14.6 19.2,16.5"), 1.5f);
    } else if (kind.rfind("pref-", 0) == 0) {
        return DrawCheckMark(kind, stroke);
    } else if (kind == "desktops") {
        stroke(SvgPath("M8,5 L8,3 Q8,2 10,2 L21,2 Q23,2 23,4 L23,15 Q23,17 21,17 L19,17"), 1.8f);
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1, 7, 18, 22), 2, 2), brush.Get(), 1.8f, Round());
    } else if (kind == "motion") {
        stroke(SvgPath("M3,7 L14,7 M3,12 L10,12 M3,17 L14,17 M14,4 L22,12 14,20"), 1.8f);
    } else if (kind == "dnd") {
        context->DrawEllipse(D2D1::Ellipse(Pt(12, 12), 9, 9), brush.Get(), 1.8f, Round());
        line(7, 12, 17, 12);
    } else if (kind == "leaf") {
        stroke(SvgPath("M4,17 Q1,5 21,3 Q23,22 9,21 Q5,20 4,17 M3,23 L17,9"), 1.8f);
    } else if (kind == "devices") {
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(7, 3, 17, 21), 2, 2), brush.Get(), 1.8f, Round());
        line(10, 18, 14, 18);
        stroke(SvgPath("M3,8 L1,12 3,16 M21,8 L23,12 21,16"), 1.8f);
    } else if (kind == "screenshot") {
        stroke(SvgPath("M8,3 L3,3 3,8 M16,3 L21,3 21,8 M21,16 L21,21 16,21 M8,21 L3,21 3,16"), 1.8f);
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(7, 7, 17, 17), 2, 2), brush.Get(), 1.8f, Round());
    } else {
        return false;
    }
    return true;
}

static bool DrawPlayback(auto& context, auto& kind, auto& brush, auto& stroke, auto& fill) {
    if (kind == "play") {
        fill(SvgPath("M6,3 L22,12 6,21 Z"));
    } else if (kind == "pause") {
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(5, 3, 10, 21), 1.5f, 1.5f), brush.Get());
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(14, 3, 19, 21), 1.5f, 1.5f), brush.Get());
    } else if (kind == "audio-output") {
        fill(SvgPath("M3,6 L12,12 3,18 Z"));
        stroke(SvgPath("M14,6 A7,7 0 0 1 14,18 M17,2 A11,11 0 0 1 17,22"), 1.8f);
    } else if (kind == "earbuds") {
        stroke(SvgPath("M8,12 C2,13 2,3 7,3 C11,3 12,8 9,11 L9,20 Q9,22 7,22 L6,22 L6,13"), 1.8f);
        stroke(SvgPath("M16,12 C22,13 22,3 17,3 C13,3 12,8 15,11 L15,20 Q15,22 17,22 L18,22 L18,13"), 1.8f);
    } else if (kind == "headphones") {
        stroke(SvgPath("M4,16 L4,10 A8,8 0 0 1 20,10 L20,16"), 1.8f);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(2, 12, 7, 21), 2, 2), brush.Get());
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(17, 12, 22, 21), 2, 2), brush.Get());
    } else if (kind == "next" || kind == "previous") {
        DrawSkipMark(context, kind, brush, fill);
    } else if (kind == "shuffle") {
        stroke(SvgPath("M3,6 L6,6 C10,6 14,18 18,18 L22,18 M18,14 L22,18 18,22 M3,18 L6,18 C10,18 14,6 18,6 L22,6 M18,2 L22,6 18,10"), 1.8f);
    } else if (kind == "settings" || kind == "windows-settings") {
        DrawSettingsMark(kind, fill);
    } else if (kind == "bolt") {
        fill(Poly({Pt(14, 1), Pt(4, 14), Pt(11, 14), Pt(9, 23), Pt(21, 9), Pt(14, 9)}, true));
    } else if (kind == "shield-full") {
        fill(SvgPath("M12,1.4 C14.6,3.4 17.6,4.4 21,4.6 L21,11.6 C21,17 17.4,20.9 12,22.9 C6.6,20.9 3,17 3,11.6 L3,4.6 C6.4,4.4 9.4,3.4 12,1.4 Z"));
    } else if (kind == "power-saving") {
        // One UI's saving mark: a battery with a downward arrowhead cut into its corner.
        fill(SvgPath("M5.2,4 L5.2,2.8 Q5.2,1.6 6.4,1.6 L10.2,1.6 Q11.4,1.6 11.4,2.8 L11.4,4 L13.6,4 Q15.8,4 15.8,6.2 L15.8,10.6 L12.4,10.6 "
                     "C9,10.6 7,13.6 8.8,16.6 L12.3,21.8 L3,21.8 Q1,21.8 1,19.8 L1,6.2 Q1,4 3.2,4 Z"));
        fill(SvgPath("M12.4,13.1 L21.8,13.1 Q23.4,13.1 22.6,14.5 L18.1,21.8 Q17.1,23.2 16.1,21.8 L11.6,14.5 Q10.8,13.1 12.4,13.1 Z"));
    } else if (kind == "windows-update") {
        // Two circular Windows Update arrows plus an orange pending-restart dot at bottom-right.
        stroke(SvgPath("M18.5,8.2 A7.5,7.5 0 0 0 6.2,7.2 M18.5,3.5 L18.5,8.2 L13.8,8.2"), 1.85f);
        stroke(SvgPath("M5.5,15.8 A7.5,7.5 0 0 0 13.8,19.3 M5.5,20.5 L5.5,15.8 L10.2,15.8"), 1.85f);
        Com<ID2D1SolidColorBrush> badge;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kWarningBadge, 1.f), badge.Put());
        if (badge) {
            context->FillEllipse(D2D1::Ellipse(Pt(18.5f, 18.5f), 4.0f, 4.0f), badge.Get());
        }
    } else {
        return false;
    }
    return true;
}
}  // namespace glyphs

bool glyphs::Draw(ID2D1DeviceContext* context, const std::string& kind, D2D1_COLOR_F color, D2D1_POINT_2F center, float size,
                  const WifiMark* wifi) {
    access::Marked(kind);
    float s = size - 2;
    if (s <= 0) return true;
    D2D1_MATRIX_3X2_F outer;
    if (PrepareGlyphTransform(context, kind, color, center, s, outer)) return true;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    auto line = [&](float x, float y, float a, float b, float width = 1.8f) {
        context->DrawLine(Pt(x, y), Pt(a, b), brush.Get(), width, Round());
    };
    auto stroke = [&](const Com<ID2D1PathGeometry>& path, float width) {
        if (path) context->DrawGeometry(path.Get(), brush.Get(), width, Round());
    };
    auto fill = [&](const Com<ID2D1PathGeometry>& path) {
        if (path) context->FillGeometry(path.Get(), brush.Get());
    };
    auto dot = [&](float x, float y, float r) { context->FillEllipse(D2D1::Ellipse(Pt(x, y), r, r), brush.Get()); };

    const bool known = DrawConnectivity(context, kind, wifi, brush, line, stroke, fill, dot) ||
           DrawNavigation(context, kind, brush, line, stroke) ||
           DrawDesktop(context, kind, brush, line, stroke) ||
           DrawPhone(context, kind, brush, line, stroke, fill) ||
           DrawUtilities(context, kind, brush, line, stroke) ||
           DrawAccessories(context, kind, brush, line, stroke, dot) ||
           DrawSharing(context, kind, brush, line, stroke, fill) ||
           DrawPreferences(context, kind, brush, line, stroke) ||
           DrawPlayback(context, kind, brush, stroke, fill);
    context->SetTransform(outer);
    return known;
}

}  // namespace otb
