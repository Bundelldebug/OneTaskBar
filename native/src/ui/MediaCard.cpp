#include "ui/MediaCard.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "shell/Icons.h"
#include "ui/ArtworkPalette.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

constexpr double kPi = 3.14159265358979323846;
D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
D2D1_COLOR_F ControlWhite() { return Argb(0xFF, 0xF4, 0xF8, 0xF5); }

std::wstring Clock(double seconds) {
    // NowBar.Clock: m:ss, h:mm:ss from an hour.
    long long total = std::max(0LL, (long long)std::floor(seconds));
    wchar_t text[32];
    if (total >= 3600) swprintf(text, ARRAYSIZE(text), L"%lld:%02lld:%02lld", total / 3600, total / 60 % 60, total % 60);
    else swprintf(text, ARRAYSIZE(text), L"%lld:%02lld", total / 60, total % 60);
    return text;
}

// MediaWave.Height: a sine bump (sin^2 envelope) carrying a travelling ripple, and its slope for the cubic handles.
double WaveHeight(double t, double phase, int layer, double& slope) {
    double angle = kPi * t, frequency = kPi * (4.2 + layer * .6);
    double oscillation = frequency * t - phase * (1 + layer * .12) + layer * 1.8;
    double envelope = std::sin(angle), level = .71 + .29 * std::sin(oscillation);
    slope = kPi * std::sin(2 * angle) * level + envelope * envelope * .29 * frequency * std::cos(oscillation);
    return envelope * envelope * level;
}

// MediaWave.Shape: the filled wave over the elapsed part, from `left` along `length`, resting on `baseline`.
Com<ID2D1PathGeometry> WaveShape(float left, double length, double baseline, double amplitude, double phase, int layer) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return path;
    int samples = std::max(16, std::min(64, int(std::ceil(length / 20))));
    double step = 1.0 / samples, previousSlope;
    WaveHeight(0, phase, layer, previousSlope);
    D2D1_POINT_2F previous = D2D1::Point2F(left, float(baseline));
    sink->BeginFigure(previous, D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i <= samples; ++i) {
        double t = i * step, slope, level = WaveHeight(t, phase, layer, slope);
        D2D1_POINT_2F next = D2D1::Point2F(float(left + length * t), float(baseline - amplitude * level));
        double firstY = std::clamp(previous.y - amplitude * previousSlope * step / 3, baseline - amplitude, baseline);
        double secondY = std::clamp(next.y + amplitude * slope * step / 3, baseline - amplitude, baseline);
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(float(previous.x + length * step / 3), float(firstY)),
                                            D2D1::Point2F(float(next.x - length * step / 3), float(secondY)), next));
        previous = next;
        previousSlope = slope;
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return path;
}

D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha) {
    color.a = alpha;
    return color;
}

}  // namespace

double MediaCard::SeekValue(const MediaSession::State& media) const {
    // 0..1: the dragged value, held for a second after a seek, else the track's moving position.
    if (seeking || GetTickCount64() < seekUntil) return seekShown;
    return media.duration > 0 ? media.Current() / media.duration : 0;
}

void MediaCard::Reset() {
    waveStrength = waveFrom = waveTarget = 0;
}

void MediaCard::Update(HWND window, bool shown, const MediaSession::State& media) {
    double now = GetTickCount64() / 1000.0;
    bool playing = shown && media.active && media.playing && media.duration > 0;
    double target = playing ? 1 : 0;
    if (target != waveTarget) {
        waveFrom = waveStrength;
        waveTarget = target;
        waveAt = now;
    }
    bool needed = playing || waveStrength > .001;
    if (needed && !waveRunning) {
        if (!waveStart) waveStart = GetTickCount64();
        SetTimer(window, timer, 33, nullptr);
        waveRunning = true;
    } else if (!needed && waveRunning) {
        KillTimer(window, timer);
        waveRunning = false;
    }
}

bool MediaCard::Tick(HWND window, bool shown, const MediaSession::State& media) {
    Update(window, shown, media);
    double t = std::min(1.0, (GetTickCount64() / 1000.0 - waveAt) / .26);
    waveStrength = waveFrom + (waveTarget - waveFrom) * t * t * (3 - 2 * t);
    return shown && media.active;
}

bool MediaCard::Enabled(int id, const MediaSession::State& media) const {
    if (id == ids.play) return !media.active || media.canPlay;
    if (id == ids.previous) return media.canPrevious;
    if (id == ids.next) return media.canNext;
    if (id == ids.shuffle) return media.canShuffle;
    return true;
}

bool MediaCard::Run(int id, MediaSession* session) const {
    if (id != ids.play && id != ids.previous && id != ids.next && id != ids.shuffle) return false;
    if (!session) return true;
    if (id == ids.play) session->PlayPause();
    else if (id == ids.previous) session->Previous();
    else if (id == ids.next) session->Next();
    else session->Shuffle();
    return true;
}

bool MediaCard::Down(float x, float y, const MediaSession::State& media) {
    if (!media.active || !media.canSeek || media.duration <= 0) return false;
    if (x < seekRect.left || x >= seekRect.right || y < seekRect.top || y >= seekRect.bottom) return false;
    seeking = true;
    Move(x);
    return true;
}

void MediaCard::Move(float x) {
    // PillSlider.PositionValue over the wave's span (12 in from both ends).
    float span = std::max(1.f, seekRect.right - seekRect.left - 24);
    seekShown = std::clamp((x - seekRect.left - 12) / span, 0.f, 1.f);
}

void MediaCard::Up(float x, MediaSession* session) {
    Move(x);
    seeking = false;
    // MediaPlayerView.Seek: the bar keeps the chosen place for a second while the app catches up.
    seekUntil = GetTickCount64() + 1000;
    if (session) session->Seek(seekShown);
}

void MediaCard::DrawWave(ID2D1DeviceContext* context, const D2D1_RECT_F& bar, double value, bool enabled) {
    // PillSlider.DrawWave: a 3.2 track (#608E9695) 12 in from both ends, the elapsed part in the progress colour (3.6)
    // with three wave layers above it while playing, and the dot (three glow rings, white 6, colour 4.4).
    constexpr float kInset = 12;
    float width = bar.right - bar.left, height = bar.bottom - bar.top;
    float y = bar.top + std::max(6.f, height - 7), span = std::max(0.f, width - 2 * kInset);
    float length = span * float(std::clamp(value, 0.0, 1.0)), x = bar.left + kInset + length;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Argb(0x60, 0x8E, 0x96, 0x95), brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left + kInset, y - 1.6f, bar.left + kInset + span, y + 1.6f), 1.6f, 1.6f), brush.Get());
    D2D1_COLOR_F accent = progressColor;
    if (waveStrength > .001 && length > 0) {
        double phase = (GetTickCount64() - waveStart) / 1000.0 * 2.7;
        D2D1_COLOR_F light = D2D1::ColorF((accent.r + 1) / 2, (accent.g + 1) / 2, (accent.b + 1) / 2, 112 / 255.f);
        D2D1_COLOR_F layers[] = {light, Argb(144, 255, 255, 255), WithAlpha(accent, 144 / 255.f)};
        for (int layer = 0; layer < 3; ++layer) {
            auto shape = WaveShape(bar.left + kInset, length, y, std::max(0.f, y - bar.top - 3) * (1 - layer * .14) * waveStrength, phase, layer);
            brush->SetColor(layers[layer]);
            if (shape) context->FillGeometry(shape.Get(), brush.Get());
        }
    }
    if (length > 0) {
        brush->SetColor(accent);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left + kInset, y - 1.8f, bar.left + kInset + length, y + 1.8f), 1.8f, 1.8f), brush.Get());
    }
    if (!enabled) return;
    const float glow[] = {15, 36, 64};
    for (int i = 0; i < 3; ++i) {
        brush->SetColor(WithAlpha(accent, glow[i] / 255.f));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 10.f - i * 2, 10.f - i * 2), brush.Get());
    }
    brush->SetColor(ControlWhite());
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 6, 6), brush.Get());
    brush->SetColor(accent);
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 4.4f, 4.4f), brush.Get());
}

void MediaCard::Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, const MediaSession::State& media, const std::wstring& deviceName, float dpiScale,
                     const Hooks& hooks) {
    // The modern dense MediaPlayerView (MediaPlayerModern, CompactMedia, no poster) in the 4 x 2 widget: margin 14 8;
    // rows {16, 24, 30, 28} plus a share of the height over 98 (.125, 0, .375, .5): the output route, the centred
    // "title · artist", the wave timeline with times under it, and shuffle at the left of previous / play / next.
    // Behind it the cover fills the card under a tone made from it (ArtworkPalette.PlayerSurface, .94).
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    if (coverSource.Get() != media.cover.Get() || coverContext != context) {
        coverSource = media.cover;
        coverContext = context;
        coverBitmap.Reset();
        if (media.cover) context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(coverBitmap.Put()));
        ArtworkPalette palette = ArtworkPalette::Read(media.cover.Get());
        progressColor = palette.progress;
        toneColor = palette.background;
    }
    if (coverBitmap) {
        Com<ID2D1RoundedRectangleGeometry> shape;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, corner, corner), shape.Put());
        context->PushLayer(D2D1::LayerParameters1(rect, shape.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .94f), nullptr);
        D2D1_SIZE_F size = coverBitmap->GetSize();
        float scale = std::max(w / size.width, h / size.height);
        float sw = w / scale, sh = h / scale;
        D2D1_RECT_F source = D2D1::RectF((size.width - sw) / 2, (size.height - sh) / 2, (size.width + sw) / 2, (size.height + sh) / 2);
        context->DrawBitmap(coverBitmap.Get(), rect, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &source);
        D2D1_COLOR_F tone = D2D1::ColorF(std::round(toneColor.r * 255 * .2f) / 255, std::round(toneColor.g * 255 * .2f) / 255, std::round(toneColor.b * 255 * .2f) / 255);
        D2D1_GRADIENT_STOP stops[] = {{0.f, WithAlpha(tone, 176 / 255.f)}, {1.f, WithAlpha(tone, 196 / 255.f)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> tint;
        context->CreateGradientStopCollection(stops, 2, collection.Put());
        if (collection)
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, rect.top), D2D1::Point2F(0, rect.bottom)), collection.Get(), tint.Put());
        if (tint) context->FillRectangle(rect, tint.Get());
        context->PopLayer();
    }
    D2D1_COLOR_F ink = ControlWhite();
    float contentHeight = std::max(98.f, std::min(196.f, h - 16)), extra = std::max(0.f, contentHeight - 98);
    float rows[] = {16 + extra * .125f, 24, 30 + extra * .375f, 28 + extra * .5f};
    float left = rect.left + 14, right = rect.right - 14, width = right - left;
    float y0 = rect.top + 8 + (h - 16 - contentHeight) / 2, y1 = y0 + rows[0], y2 = y1 + rows[1], y3 = y2 + rows[2];

    // The route: device glyph (14) in a 22 column, the output's name (10, semibold), the output key (28, glyph 19) in 36.
    std::wstring output = deviceName;
    if (output.empty()) output = L"오디오 출력";
    bool phones = output.find(L"Buds") != std::wstring::npos || output.find(L"buds") != std::wstring::npos || output.find(L"헤드") != std::wstring::npos ||
                  output.find(L"이어") != std::wstring::npos;
    float routeY = y0 + rows[0] / 2;
    glyphs::Draw(context, phones ? "headphones" : "volume", ink, D2D1::Point2F(left + 11, routeY), 14);
    Label(context, output, 10, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 22, y0 - 2, right - 36, y0 + rows[0] + 2), ink, false);
    D2D1_RECT_F outputKey = D2D1::RectF(right - 32, routeY - 14, right - 4, routeY + 14);
    hooks.press(ids.output, outputKey, [&] { glyphs::Draw(context, "audio-output", ink, D2D1::Point2F(right - 18, routeY), 19); });

    // The title line: the source app's logo (font + 5 wide, 4 before the words) and "title · artist", centred, 13 semibold.
    std::wstring title = media.artist.empty() ? media.title : media.title + L" · " + media.artist;
    if (media.title.empty()) title = L"미디어";
    float room = std::max(1.f, width - 8), symbol = 0;
    ID2D1Bitmap* logo = media.appId.empty() ? nullptr : Icons::Get(context, L"shell:AppsFolder\\" + media.appId, int(std::lround(14 * dpiScale)));
    if (logo) symbol = 13 + 5;
    float titleWidth = std::min(TextWidth(title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1, std::max(1.f, room - symbol));
    float lineLeft = left + (width - symbol - titleWidth) / 2, titleY = y1 + rows[1] / 2;
    if (logo) context->DrawBitmap(logo, D2D1::RectF(lineLeft, titleY - 7, lineLeft + 14, titleY + 7), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    Label(context, title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(lineLeft + symbol, y1, lineLeft + symbol + titleWidth, y1 + rows[1]), ink, false);

    // The timeline: the wave bar (the row less 2 above and the 10-high times), the times under it (10, white).
    float times = 10, barHeight = std::max(16.f, rows[2] - times - 2);
    seekRect = D2D1::RectF(left, y2 + 2, right, y2 + 2 + barHeight);
    bool seekable = media.canSeek && media.duration > 0;
    if (seekable) hooks.spot(ids.seek, seekRect);
    double value = SeekValue(media);
    DrawWave(context, seekRect, value, seekable);
    std::wstring elapsed = media.duration > 0 ? Clock(value * media.duration) : L"실시간";
    std::wstring total = media.duration > 0 ? Clock(media.duration) : L"";
    float timesTop = y2 + rows[2] - times;
    Label(context, elapsed, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, timesTop - 1, left + width / 2, timesTop + 14), ink, false, true);
    if (!total.empty())
        Label(context, total, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(left + width / 2, timesTop - 1, right, timesTop + 14), ink, false, true);

    // The transport: previous 28, play 32 and next 28 (#24FFFFFF circles, 16 apart) centred; shuffle (18 to 26, glyph
    // 18) at the left, #54FFFFFF while shuffling; a key the app does not allow at .35.
    float cy = y3 + rows[3] / 2, small = 28, big = 32, gap = 16;
    if (h < 128) {
        small = 24;
        big = 26;
    }
    float shuffle = std::max(18.f, std::min(26.f, (width - (small * 2 + big + gap * 2)) / 2));
    float mid = (left + right) / 2;
    Com<ID2D1SolidColorBrush> face;
    context->CreateSolidColorBrush(Argb(0x24, 255, 255, 255), face.Put());
    auto key = [&](int id, const char* glyph, float cx, float size, float glyphSize, bool allowed, bool selected, bool round) {
        D2D1_RECT_F box = D2D1::RectF(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2);
        hooks.press(id, box, [&] {
            float alpha = allowed ? 1 : .35f;
            if (round) {
                face->SetColor(Argb(0x24, 255, 255, 255));
                face->SetOpacity(alpha);
                context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), size / 2, size / 2), face.Get());
            } else if (selected) {
                face->SetColor(Argb(0x54, 255, 255, 255));
                face->SetOpacity(alpha);
                context->FillRoundedRectangle(D2D1::RoundedRect(box, 13, 13), face.Get());
            }
            face->SetOpacity(1);
            glyphs::Draw(context, glyph, WithAlpha(ink, alpha), D2D1::Point2F(cx, cy), glyphSize);
        });
    };
    key(ids.shuffle, "shuffle", left + shuffle / 2, shuffle, 18, media.canShuffle, media.shuffling, false);
    key(ids.previous, "previous", mid - big / 2 - gap - small / 2, small, 18, media.canPrevious, false, true);
    key(ids.play, media.playing ? "pause" : "play", mid, big, 20, media.canPlay, false, true);
    key(ids.next, "next", mid + big / 2 + gap + small / 2, small, 18, media.canNext, false, true);
}

}  // namespace otb

namespace otb {

MediaSession::State MediaCard::Sample() {
    // The C# media9 check's track: 1:43 of 3:34, playing, a pink cover (ArtworkPalette.Sample(rgb(210, 38, 144))).
    MediaSession::State sample;
    sample.active = sample.playing = sample.canPlay = sample.canPrevious = sample.canNext = sample.canSeek = sample.canShuffle = true;
    sample.title = L"中央に表示する曲名";
    sample.artist = L"아티스트";
    sample.duration = 214;
    sample.position = 103;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    sample.sampled = (INT64(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    std::vector<BYTE> pixels(16 * 16 * 4);
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = 144;
        pixels[i + 1] = 38;
        pixels[i + 2] = 210;
        pixels[i + 3] = 255;
    }
    Com<IWICBitmap> cover;
    if (SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapFromMemory(16, 16, GUID_WICPixelFormat32bppPBGRA, 64, UINT(pixels.size()), pixels.data(), cover.Put()))) {
        sample.cover = Com<IWICBitmapSource>(cover.Get());
        cover->AddRef();
    }
    return sample;
}

}  // namespace otb
