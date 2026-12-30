#include "ui/BatteryPill.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "ui/Glyphs.h"
#include "ui/Motion.h"
#include "ui/Text.h"
#include "core/RustFeatures.h"
#include "custom/Power.h"
#include "ui/Style.h"
#include <functional>

namespace otb {

namespace {

D2D1_COLOR_F Hex(UINT32 rgb) { return D2D1::ColorF(rgb); }

D2D1_COLOR_F Mix(D2D1_COLOR_F from, D2D1_COLOR_F to, float amount) {
    return D2D1::ColorF(from.r + (to.r - from.r) * amount, from.g + (to.g - from.g) * amount,
                       from.b + (to.b - from.b) * amount, from.a + (to.a - from.a) * amount);
}

float Width(const std::wstring& text, IDWriteTextFormat* format) {
    Com<IDWriteTextLayout> layout;
    if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, 1000, 100, layout.Put())))
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

}  // namespace

int BatteryLevel(bool& connected) {
    SYSTEM_POWER_STATUS power{};
    connected = false;
    if (!GetSystemPowerStatus(&power) || power.BatteryLifePercent > 100) return -1;
    connected = power.ACLineStatus == 1;
    return power.BatteryLifePercent;
}

bool ChargeAt(double seconds, BatteryCharge& charge) {
    // Out in 270 ms (KeySpline .18,.8,.2,1), held until 3.3 s, back by 3.8 s (.2,0,.18,1).
    if (seconds >= 3.85) return false;
    if (seconds < .27) charge.morph = float(KeySpline(.18, .8, .2, 1, seconds / .27));
    else if (seconds < 3.3) charge.morph = 1;
    else charge.morph = float(1 - KeySpline(.2, 0, .18, 1, std::min(1.0, (seconds - 3.3) / .5)));
    charge.phase = float(std::fmod(seconds, 1.6) / 1.6);
    charge.reveal = float(std::clamp((seconds - .2) / .55, 0.0, 1.0));
    return true;
}

BatteryCharge ChargeWithin(BatteryCharge charge, const D2D1_RECT_F& at, const D2D1_RECT_F& bounds) {
    const float middle = (at.top + at.bottom) * .5f;
    charge.expandedWidth = std::min(charge.expandedWidth, at.right - bounds.left);
    charge.expandedHeight = std::min(charge.expandedHeight, 2 * std::min(middle - bounds.top, bounds.bottom - middle));
    return charge;
}

static void DrawBatteryDigits(ID2D1DeviceContext*& context, D2D1_RECT_F& rect, float& height, float& width,
    const std::wstring& label, float& reveal, const char* mark, D2D1_COLOR_F& fillInk, D2D1_COLOR_F& trackInk, float& fillRight) {
    float size = height * .61f, glyph = height * .53f, gap = height * .055f;
    auto* format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
    float text = Width(label, format), extra = (glyph + gap) * reveal;
    float group = text + extra;
    if (group > width - 8) {
        float shrink = std::max(.5f, (width - 8) / group);
        size *= shrink;
        format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
        text = Width(label, format);
        extra = (glyph + gap) * reveal;
        group = text + extra;
    }
    float x = rect.left + (width - group) / 2;
    for (int pass = 0; pass < 2; ++pass) {
        D2D1_RECT_F clip = pass == 0 ? D2D1::RectF(rect.left, rect.top, std::max(rect.left, fillRight), rect.bottom)
                                     : D2D1::RectF(std::min(rect.right, fillRight), rect.top, rect.right, rect.bottom);
        if (clip.right - clip.left <= 0) continue;
        D2D1_COLOR_F ink = pass == 0 ? fillInk : trackInk;
        context->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
        if (reveal > .01f) {
            D2D1_COLOR_F faded = ink;
            faded.a *= reveal;
            // Paint.Icon draws at the given size; glyphs::Draw takes a Glyph element's size (2 larger).
            glyphs::Draw(context, mark, faded, D2D1::Point2F(x + glyph / 2, rect.top + height / 2), glyph + 2);
        }
        Com<ID2D1SolidColorBrush> brushInk;
        context->CreateSolidColorBrush(ink, brushInk.Put());
        Text::Draw(context, label, format, D2D1::RectF(x + extra, rect.top - 4, x + extra + text + 2, rect.bottom + 4), brushInk.Get());
        context->PopAxisAlignedClip();
    }
}

static Com<ID2D1LinearGradientBrush> MakeChargeBrush(ID2D1DeviceContext*& context, const float& colourAmount,
    float& phase, float& left, float& right) {
    float blend = (std::sin(phase * 6.2831853f) + 1) / 2;
    auto mix = [blend, colourAmount](UINT32 a, UINT32 b) {
        D2D1_COLOR_F x = Hex(a), y = Hex(b);
        return Mix(Hex(style::DockDark() ? colour::kWhite : colour::kPillInk), Mix(x, y, blend), colourAmount);
    };
    const UINT32 purple = colour::kClockRingStart, cyan = colour::kClockRingMiddle, blue = colour::kClockRingEnd;
    D2D1_GRADIENT_STOP stops[] = {{0.f, mix(purple, cyan)}, {.48f, mix(cyan, blue)}, {1.f, mix(blue, purple)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> run;
    collection = gradient::Stops(context, stops, 3);
    if (collection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(left, 0), D2D1::Point2F(std::max(left + 1, right), 0)),
                                           collection.Get(), run.Put());
    return run;
}

static void MeasureChargeBounds(const D2D1_RECT_F& at, auto& charge, D2D1_RECT_F& rect) {
    // The right edge stays on the icon; only the capsule grows.
    float grownWidth = (at.right - at.left) + (std::max(at.right - at.left, charge->expandedWidth) - (at.right - at.left)) * charge->morph;
    float tall = (at.bottom - at.top) + (std::max(at.bottom - at.top, charge->expandedHeight) - (at.bottom - at.top)) * charge->morph;
    float middle = (at.top + at.bottom) / 2;
    rect = D2D1::RectF(at.right - grownWidth, middle - tall / 2, at.right, middle + tall / 2);
}

static void DrawBatteryFill(ID2D1DeviceContext*& context, auto& charge, D2D1_RECT_F& rect, auto& brush,
    const bool& coloredCharge, auto& chargeBrush, bool& plugged, float& fillRight, UINT32& rest) {
    auto filled = D2D1::RectF(rect.left, rect.top, fillRight, rect.bottom);
    // while plugged in, the resting pill keeps the colours the charge animation stops on.
    Com<ID2D1LinearGradientBrush> run;
    if (plugged && coloredCharge) run = chargeBrush(charge ? charge->phase : custom::kEndPhase, rect.left, fillRight);
    if (run) {
        context->FillRectangle(filled, run.Get());
    } else {
        brush->SetColor(Hex(rest));
        context->FillRectangle(filled, brush.Get());
    }
}

static void DrawWattCharge(ID2D1DeviceContext*& context, D2D1_RECT_F& rect, auto& brush, const bool& onDark,
    const bool& coloredCharge, auto& chargeBrush, double& share, float& edge) {
    context->CreateSolidColorBrush(Hex(onDark ? colour::kPillShellDark : colour::kPillShell), brush.Put());
    context->FillRectangle(rect, brush.Get());
    auto run = coloredCharge ? chargeBrush(custom::kEndPhase, rect.left, rect.right) : Com<ID2D1LinearGradientBrush>{};
    if (!run) {
        brush->SetColor(Hex(onDark ? colour::kWhite : colour::kPillInk));
        context->FillRectangle(D2D1::RectF(rect.left, rect.top, edge, rect.bottom), brush.Get());
    }
    if (run && share > 0) context->FillRectangle(D2D1::RectF(rect.left, rect.top, edge, rect.bottom), run.Get());
}

static void DrawWattLabel(ID2D1DeviceContext*& context, D2D1_RECT_F& rect, auto& brush, const bool& onDark,
    auto& clipped, auto& digits, D2D1_COLOR_F& restInk, std::wstring& label, float& right) {
    clipped([&] {
        brush->SetColor(Hex(onDark ? colour::kWhite : colour::kPillInk));
        context->FillRectangle(D2D1::RectF(rect.left, rect.top, right, rect.bottom), brush.Get());
        digits(label, 0, restInk, restInk, right);
    });
}

static void DrawPowerReading(ID2D1DeviceContext*& context, D2D1_RECT_F& rect, float& width, auto& brush,
    double& watts, const bool& onDark, auto& clipped, auto& digits, D2D1_COLOR_F& restInk, double& share,
    std::wstring& label) {
    if (watts >= 0) {
        float right = rect.left + width * float(share);
        DrawWattLabel(context, rect, brush, onDark, clipped, digits, restInk, label, right);
        return;
    }
    digits(label, 0, restInk, restInk, rect.right);
    return;
}

namespace {
struct BatteryPaint {
    ID2D1DeviceContext* context;
    D2D1_RECT_F rect;
    float width;
    D2D1_ROUNDED_RECT capsule;
    Com<ID2D1SolidColorBrush>& brush;
    double watts;
    bool onDark;
    bool coloredCharge;
    float colourAmount;
};
}  // namespace

static void PaintDesktopPower(BatteryPaint& paint, D2D1_COLOR_F restInk, UINT32 track,
                              auto& chargeBrush, auto& clipped, auto& digits) {
    auto& [context, rect, width, capsule, brush, watts, onDark, coloredCharge, colourAmount] = paint;
    const D2D1_COLOR_F white = D2D1::ColorF(colour::kWhite);
    if (desktopWatts <= 0) return;
    double share = watts >= 0 ? std::clamp(watts / desktopWatts, 0.0, 1.0) : 1.0;
    std::wstring label = watts >= 0 ? custom::PowerText(watts) : std::to_wstring(desktopWatts) + L" W";
    if (custom::power.desktopChargeIcon) {
        // A PC without a battery can use the charging look: plugged-in track, charge colour fill, bolt, white number.
        float edge = rect.left + width * float(share);
        clipped([&] {
            DrawWattCharge(context, rect, brush, onDark, coloredCharge, chargeBrush, share, edge);
            digits(label, 1, coloredCharge ? white : restInk, coloredCharge ? white : restInk, edge);
        });
        return;
    }
    context->CreateSolidColorBrush(Mix(Hex(onDark ? colour::kPillTrackDark : colour::kPillShell), Hex(track), colourAmount), brush.Put());
    context->FillRoundedRectangle(capsule, brush.Get());
    return DrawPowerReading(context, rect, width, brush, watts, onDark, clipped, digits, restInk, share, label);
}

static void PaintBatteryState(BatteryPaint& paint, int level, bool connected, const BatteryCharge* charge,
                              const PillOptions* options, const char*& mark, auto& chargeBrush, auto& clipped, auto& digits) {
    auto& [context, rect, width, capsule, brush, watts, onDark, coloredCharge, colourAmount] = paint;
    const D2D1_COLOR_F white = D2D1::ColorF(colour::kWhite), lightInk = Hex(colour::kDeepInk);
    UINT32 track = onDark ? colour::kPillTrackDark : colour::kPillShell;
    D2D1_COLOR_F restInk = onDark ? lightInk : white;
    bool plugged = connected || charge;
    if (plugged && coloredCharge && onDark) track = colour::kPillShellDark;
    if (level < 0) {
        PaintDesktopPower(paint, restInk, track, chargeBrush, clipped, digits);
        return;
    }
    bool low = level >= 0 && level <= 20 && !connected && !charge;
    float fillWidth = width * std::max(0, level) / 100.f * (charge ? charge->reveal : 1);
    float fillRight = rect.left + fillWidth;
    std::wstring label = watts >= 0 ? custom::PowerText(watts) : std::to_wstring(level);
    float reveal = charge ? 1.f : options && options->bolt >= 0 ? options->bolt : connected ? 1.f : 0.f;
    // While the charger's mark fades after unplugging it stays the one that stood there; then the saving mark may come.
    static bool wasFull = false;
    const int state = otb_battery_mark(level, plugged);
    if (plugged) wasFull = state == 2;
    mark = wasFull ? "shield-full" : "bolt";
    if (!plugged && reveal <= .01f && state == 3) {
        mark = "power-saving";
        reveal = 1;
    }
    UINT32 rest = low ? (onDark ? colour::kPillLowDark : colour::kPillLow) : (onDark ? (plugged && coloredCharge ? colour::kPillRest : colour::kWhite) : colour::kPillInk);
    clipped([&] {
        context->CreateSolidColorBrush(Mix(Hex(onDark ? colour::kPillTrackDark : colour::kPillShell), Hex(track), colourAmount), brush.Put());
        context->FillRectangle(rect, brush.Get());
        if (fillWidth > 0) {
            DrawBatteryFill(context, charge, rect, brush, coloredCharge, chargeBrush, plugged, fillRight, rest);
        }
        D2D1_COLOR_F fillInk = plugged && coloredCharge ? Mix(restInk, white, colourAmount) : restInk;
        digits(label, reveal, fillInk, fillInk, fillRight);
    });
}

void DrawBatteryPill(ID2D1DeviceContext* context, const D2D1_RECT_F& at, int level, bool connected, const BatteryCharge* charge,
                     const PillOptions* options) {
    D2D1_RECT_F rect = at;
    if (charge) {
        MeasureChargeBounds(at, charge, rect);
    }
    float height = rect.bottom - rect.top, width = rect.right - rect.left;
    auto capsule = D2D1::RoundedRect(rect, height / 2, height / 2);
    Com<ID2D1SolidColorBrush> brush;
    double watts = options ? options->watts : -1;
    const bool onDark = style::DockDark();
    const bool restingColour = !options || options->coloredCharge;
    const bool coloredCharge = restingColour || charge;
    const float colourAmount = restingColour ? 1.f : charge ? charge->morph : 0.f;
    // BatteryPill.ChargeBrush: purple, cyan and blue trading places along the capsule (phase 0..1).
    auto chargeBrush = [&](float phase, float left, float right) {
        return MakeChargeBrush(context, colourAmount, phase, left, right);
    };
    auto clipped = [&](const std::function<void()>& body) {
        Com<ID2D1RoundedRectangleGeometry> outline;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(capsule, outline.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get()), nullptr);
        body();
        context->PopLayer();
    };
    // BatteryPill.Digits: the number (and the bolt, faded by `reveal`) centred in the capsule, in two passes: `fillInk`
    // over the charged part (left of `fillRight`), `trackInk` over the rest.
    const char* mark = "bolt";
    auto digits = [&](const std::wstring& label, float reveal, D2D1_COLOR_F fillInk, D2D1_COLOR_F trackInk, float fillRight) {
        DrawBatteryDigits(context, rect, height, width, label, reveal, mark, fillInk, trackInk, fillRight);
    };
    // The pill is drawn against the dock: a dark capsule on a light dock, a white capsule on a dark dock. The charged
    // part is always the stronger tone and the empty part the softer one; while plugged in the number stays white.
    BatteryPaint paint{context, rect, width, capsule, brush, watts, onDark, coloredCharge, colourAmount};
    PaintBatteryState(paint, level, connected, charge, options, mark, chargeBrush, clipped, digits);
}

}  // namespace otb
