#include "ui/MediaCard.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "shell/SamsungSelect.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "gfx/Surface.h"
#include "ui/TouchInput.h"
#include "dock/Dock.h"
#include "ui/Style.h"
#include "ui/Motion.h"
#include "ui/FluidLook.h"
#include "search/SearchData.h"
#include "shell/AppWindows.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "shell/Icons.h"
#include "shell/Pins.h"
#include "ui/ArtworkPalette.h"
#include "ui/Draw.h"
#include "ui/BudsSymbol.h"
#include "ui/Glyphs.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

constexpr double kPi = 3.14159265358979323846;
D2D1_COLOR_F ControlWhite() { return D2D1::ColorF(colour::kControlWhite); }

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

void MediaCard::Reset(double delay) {
    arriveAt = FrameClock::Milliseconds() / 1000.0 + delay;
    track.clear();
    waveStrength = waveFrom = waveTarget = 0;
    titleLine.Rest();
    artistLine.Rest();
    scrolls = false;
}

// The pace (ms) of a card that is drawn with its window, while it arrives and while its wave runs: every step draws the
// whole panel, 8 to 12 ms of work in Start, and at the display's own rate the panel would miss frames of its other motion.
// A card at rest has pictures of its own instead (Hooks::over).
static constexpr UINT kArriveMs = 16, kWaveMs = 33;
constexpr int kRestedSteps = 2;  // slow steps in one place before the pictures are made

void MediaCard::Run(Pace next) {
    if (next == pace || !host) return;
    if (pace == Pace::Frames) frame_timer::Stop(host, timer);
    if (next == Pace::Frames || next == Pace::Still) KillTimer(host, timer);
    if (next == Pace::Frames) frame_timer::Start(host, timer);
    if (next == Pace::Slow || next == Pace::Quick) SetTimer(host, timer, next == Pace::Quick ? kArriveMs : kWaveMs, nullptr);
    if (pace == Pace::Still && !waveStart) waveStart = FrameClock::Milliseconds();
    pace = next;
}

MediaCard::~MediaCard() {
    // The window may be gone already; its frames go with the card, not a frame later.
    if (pace == Pace::Frames) frame_timer::Stop(host, timer);
}

void MediaCard::Rejoin() {
    rested = 0;
    if (!lifted) return;
    lifted = false;
    wavePicture.Show(false);
    titleLine.Lower();
    artistLine.Lower();
    if (pace == Pace::Frames) Run(Pace::Slow);
}

std::wstring MediaCard::Elapsed(const MediaSession::State& media, double value) const {
    return media.duration > 0 ? Clock(value * media.duration) : L"실시간";
}

bool MediaCard::StepPictures(const MediaSession::State& media) {
    constexpr float kRound = 4;  // DIP the dot's glow reaches past the bar
    const auto area = stageSpot.Of(D2D1::RectF(seekRect.left - kRound, seekRect.top - kRound, seekRect.right + kRound, seekRect.bottom + kRound));
    const float scale = carrier->Scale();
    const RECT box{LONG(std::floor(area.left * scale)), LONG(std::floor(area.top * scale)), LONG(std::ceil(area.right * scale)), LONG(std::ceil(area.bottom * scale))};
    const int width = box.right - box.left, high = box.bottom - box.top;
    if (!wavePicture.Make(*carrier, width, high, 1, true)) return false;
    wavePicture.Draw(0, {0, 0, width, high}, [&](ID2D1DeviceContext* context) {
        D2D1_MATRIX_3X2_F base{};
        context->GetTransform(&base);
        context->SetTransform(D2D1::Matrix3x2F::Scale(stageSpot.scale, stageSpot.scale) *
                              D2D1::Matrix3x2F::Translation(stageSpot.x - box.left / scale, stageSpot.y - box.top / scale) * base);
        DrawMoving(context, seekRect, SeekValue(media), seekable);
        context->SetTransform(base);
    });
    if (!lifted || pictureScale != scale) wavePicture.Window(box);
    pictureScale = scale;
    wavePicture.Show(true);
    if (titleLine.Moving()) titleLine.Step(*carrier, stageSpot, true);
    if (artistLine.Moving()) artistLine.Step(*carrier, stageSpot, true);
    pictureBar = seekRect;
    pictureSpot = stageSpot;
    return true;
}
void MediaCard::Update(HWND window, bool shown, const MediaSession::State& media) {
    double now = FrameClock::Milliseconds() / 1000.0;
    bool playing = shown && media.active && media.playing && media.duration > 0;
    double target = playing ? 1 : 0;
    if (target != waveTarget) {
        waveFrom = waveStrength;
        waveTarget = target;
        waveAt = now;
    }
    host = window;
    if (!shown) {
        titleLine.Rest();
        artistLine.Rest();
        scrolls = false;
        fast = false;
    }
    bool needed = playing || waveStrength > .001 || scrolls || fast;
    if (needed && pace == Pace::Still) Run(Pace::Slow);
    else if (!needed) Run(Pace::Still);
}

void MediaCard::Stop(HWND window) {
    host = window;
    Run(Pace::Still);
    Rejoin();
    wavePicture.Close();
    carrier = nullptr;
    fast = scrolls = seeking = false;
    waveStrength = waveFrom = waveTarget = 0;
    titleLine.Rest();
    artistLine.Rest();
    appLogo.Reset();
    ClearArtwork();
    host = nullptr;
}

bool MediaCard::Tick(HWND window, bool shown, const MediaSession::State& media) {
    Update(window, shown, media);
    double t = std::min(1.0, (FrameClock::Milliseconds() / 1000.0 - waveAt) / .26);
    waveStrength = waveFrom + (waveTarget - waveFrom) * t * t * (3 - 2 * t);
    if (!shown || !media.active) return false;
    if (pace == Pace::Still) {
        // It rests from now on: drawn with the window again.
        Rejoin();
        return true;
    }
    if (!carrier) return true;
    if (!lifted) {
        if (++rested < kRestedSteps || !StepPictures(media)) return true;
        lifted = true;
        Run(Pace::Frames);
        return true;
    }
    const bool titles = titleLine.Lifted(), artists = artistLine.Lifted();
    if (!StepPictures(media)) {
        Rejoin();
        return true;
    }
    scrolls = titleLine.Moving() || artistLine.Moving();
    return titles != titleLine.Lifted() || artists != artistLine.Lifted() || drawnTime != Elapsed(media, SeekValue(media));
}

namespace {

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}

// The app's windows: by id, by a whole executable name, or by the program of a pin with that id.
std::vector<HWND> WindowsOf(const std::wstring& wanted) {
    std::vector<HWND> found;
    if (wanted.empty()) return found;
    // A pinned app may publish an id its windows do not carry: its executable names them too. The pins are read at most
    // every 15 s: the media flight asks this every second while something plays.
    static std::vector<Pin> pins;
    static ULONGLONG read = 0;
    if (!read || GetTickCount64() - read > 15000) {
        pins = LoadDockPins();
        read = GetTickCount64();
    }
    std::wstring program;
    for (const auto& pin : pins)
        if (Lower(pin.appId) == wanted) program = Lower(pin.executable);
    for (const auto& window : ListAppWindows(true)) {
        std::wstring executable = Lower(window.executable);
        size_t slash = executable.find_last_of(L"\\/");
        std::wstring file = slash == std::wstring::npos ? executable : executable.substr(slash + 1);
        if (Lower(window.appId) != wanted && file != wanted && (program.empty() || executable != program)) continue;
        found.push_back(window.handle);
    }
    return found;
}

// The dock's arrival (a sheet out of an icon) from the live activity; false when there is none, and then the caller
// opens the app itself. `window` is null for a launch.
bool Arrive(const std::wstring& appId, HWND window, std::function<void()> restore) {
    POINT at{};
    input::PointerPosition(&at);
    RECT from{};
    if (!openingApp || !mediaArrivalFrom || !mediaArrivalFrom(appId, MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), from)) return false;
    std::wstring wanted = Lower(appId);
    Pin pin{appId, appId, appId, L"", L""};
    if (window && wanted.size() > 4 && wanted.compare(wanted.size() - 4, 4, L".exe") == 0) {
        for (const auto& open : ListAppWindows(true))
            if (open.handle == window) pin = Pin{appId, appId, L"", L"", open.executable};
    }
    for (const auto& each : LoadDockPins())
        if (Lower(each.appId) == wanted) pin = each;
    return openingApp(pin, from, window, std::move(restore));
}

}  // namespace

bool MediaCard::Plays(HWND window, const std::wstring& appId) { return Plays(std::vector<HWND>{window}, appId); }

bool MediaCard::Plays(const std::vector<HWND>& windows, const std::wstring& appId) {
    for (HWND own : WindowsOf(Lower(appId)))
        if (std::find(windows.begin(), windows.end(), own) != windows.end()) return true;
    return false;
}

void MediaCard::OpenApp(const std::wstring& appId) {
    if(ai_select::IsApp(appId)){ai_select::Start();return;}
    auto lower = Lower;
    std::wstring wanted = Lower(appId);
    if (wanted.empty()) return;
    for (HWND window : WindowsOf(wanted)) {
        // A window the flight folded opens out of the capsule again. Any other one that is not in front comes out of
        // the live activity as an app opened from the dock does.
        if (IsIconic(window) && restoringWindow && restoringWindow(window)) return;
        bool front = !IsIconic(window) && GetForegroundWindow() == window;
        if (front || !Arrive(appId, window, [window] { ActivateWindow(window); })) ActivateWindow(window);
        return;
    }
    if (wanted.size() < 4 || wanted.compare(wanted.size() - 4, 4, L".exe") != 0) {
        Arrive(appId, nullptr, nullptr);
        LaunchApp(appId, L"");
        return;
    }
    // Older players publish an executable name; only a whole file name matches, never a guess.
    for (const auto& app : LoadCatalog()) {
        std::wstring id = lower(app.appId);
        size_t slash = id.find_last_of(L"\\/");
        if ((slash == std::wstring::npos ? id : id.substr(slash + 1)) == wanted) {
            Arrive(app.appId, nullptr, nullptr);
            LaunchApp(app.appId, L"");
            return;
        }
    }
}

bool MediaCard::Enabled(int id, const MediaSession::State& media) const {
    if (id == ids.play) return !media.active || media.canPlay;
    if (id == ids.previous) return media.canPrevious;
    if (id == ids.next) return media.canNext;
    if (id == ids.shuffle) return media.canShuffle;
    if (ids.repeat && id == ids.repeat) return media.canRepeat;
    return true;
}

bool MediaCard::Run(int id, MediaSession* session) const {
    if (id != ids.play && id != ids.previous && id != ids.next && id != ids.shuffle && (!ids.repeat || id != ids.repeat)) return false;
    if (!session) return true;
    if (id == ids.play) session->PlayPause();
    else if (id == ids.previous) session->Previous();
    else if (id == ids.next) session->Next();
    else if (id == ids.shuffle) session->Shuffle();
    else session->Repeat();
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
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWaveTrack, 0x60 / 255.f), brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left + kInset, y - 1.6f, bar.left + kInset + span, y + 1.6f), 1.6f, 1.6f), brush.Get());
    if (!lifted) DrawMoving(context, bar, value, enabled);
}

// What goes on moving in the bar: the wave, the elapsed part and the dot.
void MediaCard::DrawMoving(ID2D1DeviceContext* context, const D2D1_RECT_F& bar, double value, bool enabled) {
    constexpr float kInset = 12;
    const float y = bar.top + std::max(6.f, bar.bottom - bar.top - 7), span = std::max(0.f, bar.right - bar.left - 2 * kInset);
    const float length = span * float(std::clamp(value, 0.0, 1.0)), x = bar.left + kInset + length;
    Com<ID2D1SolidColorBrush> brush;
    D2D1_COLOR_F accent = progressColor;
    context->CreateSolidColorBrush(accent, brush.Put());
    if (!brush) return;
    if (waveStrength > .001 && length > 0) {
        ++wavesDrawn;
        double phase = (FrameClock::Milliseconds() - waveStart) / 1000.0 * 2.7;
        D2D1_COLOR_F light = D2D1::ColorF((accent.r + 1) / 2, (accent.g + 1) / 2, (accent.b + 1) / 2, 112 / 255.f);
        D2D1_COLOR_F layers[] = {light, D2D1::ColorF(colour::kWhite, kWaveCover), WithAlpha(accent, kWaveCover)};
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

void MediaCard::DrawCoverSymbol(ID2D1DeviceContext*& context, auto& media, D2D1_COLOR_F& ink, auto& logo, D2D1_RECT_F& cover) {
    draw::Cover(context, coverBitmap.Get(), cover, 20);
    Com<ID2D1RoundedRectangleGeometry> clip;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(cover, 20, 20), clip.Put());
    context->PushLayer(D2D1::LayerParameters1(cover, clip.Get()), nullptr);
    D2D1_GRADIENT_STOP shadeStops[] = {{0.f, D2D1::ColorF(colour::kBlack, 0 / 255.f)}, {1.f, D2D1::ColorF(colour::kBlack, 225 / 255.f)}};
    Com<ID2D1GradientStopCollection> shadeCollection;
    Com<ID2D1LinearGradientBrush> shade;
    shadeCollection = gradient::Stops(context, shadeStops, 2);
    float shadeTop = cover.bottom - 100;
    if (shadeCollection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, shadeTop), D2D1::Point2F(0, cover.bottom)), shadeCollection.Get(), shade.Put());
    if (shade) context->FillRectangle(D2D1::RectF(cover.left, shadeTop, cover.right, cover.bottom), shade.Get());
    context->PopLayer();
    float font = std::clamp(posterEdge / 15, 14.f, 24.f);
    float artistFont = std::clamp(posterEdge / 21, 12.f, 18.f);
    std::wstring name = media.title.empty() ? L"미디어" : media.title;
    float titleHeight = draw::TextHeight(L"가", font, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60);
    float artistHeight = media.artist.empty() ? 0 : 3 + draw::TextHeight(L"가", artistFont, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    float wordsBottom = cover.bottom - 16, wordsTop = wordsBottom - titleHeight - artistHeight;
    float room = std::max(1.f, posterEdge - 24), symbol = logo ? font + 5 : 0;
    float titleWidth = std::min(TextWidth(name, font, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1, std::max(1.f, room - symbol));
    float lineLeft = (cover.left + cover.right - symbol - titleWidth) / 2;
    if (logo) {
        float icon = symbol - 4, cy = wordsTop + titleHeight / 2;
        context->DrawBitmap(logo, D2D1::RectF(lineLeft, cy - icon / 2, lineLeft + icon, cy + icon / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    titleLine.Draw(context, name, font, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(lineLeft + symbol, wordsTop, lineLeft + symbol + titleWidth, wordsTop + titleHeight), ink);
    if (!media.artist.empty())
        artistLine.Draw(context, media.artist, artistFont, DWRITE_FONT_WEIGHT_NORMAL, D2D1::RectF(cover.left + 12, wordsTop + titleHeight + 3, cover.right - 12, wordsBottom), ink);
    else artistLine.Rest();
}

void MediaCard::PrepareWave(bool& arriving) {
    if (host && arriving != fast) {
        fast = arriving;
        Run(arriving ? Pace::Quick : Pace::Slow);
    }
    scrolls = titleLine.Moving() || artistLine.Moving();
    if (scrolls && pace == Pace::Still) Run(Pace::Slow);
}

void MediaCard::DrawTimelineLeg(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, double& since, auto& stage, float& centerY,
    float& big, float& mid) {
    // Its way: out of the groove in the edge, past the cover and the timeline, to the play key.
    float high = rect.bottom - rect.top;
    D2D1_POINT_2F way[4] = {D2D1::Point2F((rect.left + rect.right) / 2, rect.top + 11), D2D1::Point2F(rect.left + 44, rect.top + high * .24f),
                            D2D1::Point2F((rect.left + rect.right) / 2, rect.top + high * .6f), D2D1::Point2F(mid, centerY)};
    double t = std::max(0.0, since);
    int leg = t < .17 ? 0 : t < .25 ? 1 : 2;
    float along = leg == 0 ? stage(.09, .08) : leg == 1 ? stage(.17, .08) : stage(.25, .09);
    D2D1_POINT_2F at = D2D1::Point2F(way[leg].x + (way[leg + 1].x - way[leg].x) * along, way[leg].y + (way[leg + 1].y - way[leg].y) * along);
    float turn = float(t) * 2.4f;
    if (t < .34) {
        fluid_look::Orb(context, at, 11, turn);
    } else {
        float grown = float(SpringPosition(std::clamp((t - .34) / .16, 0.0, 1.0), .86));
        float radius = 11 + (big / 2 - 11) * grown;
        fluid_look::Rim(context, D2D1::RectF(mid - radius, centerY - radius, mid + radius, centerY + radius), radius, 4.6f - 3.4f * grown, turn, 1 - .4f * grown);
    }
}

void MediaCard::DrawFoldKey(ID2D1DeviceContext*& context, auto& hooks, D2D1_COLOR_F& ink, D2D1_RECT_F& foldKey) {
    // The fold key (28, a chevron of 17 turned down) at the header'"'"'s top right.
    D2D1_POINT_2F at = D2D1::Point2F((foldKey.left + foldKey.right) / 2, (foldKey.top + foldKey.bottom) / 2);
    hooks.press(ids.fold, foldKey, [&] {
        D2D1_MATRIX_3X2_F before;
        context->GetTransform(&before);
        context->SetTransform(D2D1::Matrix3x2F::Rotation(90, at) * before);
        glyphs::Draw(context, "chevron", ink, at, 17);
        context->SetTransform(before);
    });
}

void MediaCard::DrawStillCover(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, auto& media, auto& hooks,
    double& since, auto& stage, D2D1_COLOR_F& ink, bool& poster, auto& logo, D2D1_RECT_F& foldKey, bool& making) {
    if (poster) {
        // The cover (an edge-long square, centred, radius 20) with a shade over its lower 100 (clear to #E1000000) and the
        // words at its foot (12 in, 16 up): the title (14 to 20 semibold by the cover) with the logo, the artist (12).
        float px = (rect.left + rect.right - posterEdge) / 2, py = rect.top + 12;
        D2D1_RECT_F cover = D2D1::RectF(px, py, px + posterEdge, py + posterEdge);
        D2D1_MATRIX_3X2_F still;
        context->GetTransform(&still);
        if (making) {
            float k = float(SpringPosition(std::clamp((since - .14) / .3, 0.0, 1.0), .82));
            context->SetTransform(D2D1::Matrix3x2F::Scale(.9f + .1f * k, .9f + .1f * k, D2D1::Point2F((cover.left + cover.right) / 2, (cover.top + cover.bottom) / 2)) * still);
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), stage(.14, .14)), nullptr);
        }
        DrawCoverSymbol(context, media, ink, logo, cover);
        if (ids.fold) foldKey = D2D1::RectF(cover.right - 28, cover.top, cover.right, cover.top + 28);
        if (making) {
            context->PopLayer();
            context->SetTransform(still);
        }
        if (ids.art) hooks.spot(ids.art, cover);
    }
}

void MediaCard::SelectPlayerTone(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, float& corner) {
    D2D1_COLOR_F neutral = ArtworkPalette::Neutral().background;
    neutral.a = 220 / 255.f;
    Com<ID2D1SolidColorBrush> tone;
    context->CreateSolidColorBrush(neutral, tone.Put());
    if (tone) context->FillRoundedRectangle(D2D1::RoundedRect(rect, corner, corner), tone.Get());
}

void MediaCard::PreparePosterSurface(float& height, bool& poster, float& small, float& big, float& gap, float& keyGlyph) {
    if (poster) {
        small = posterSurface ? 36.f : 54.f;
        big = posterSurface ? 44.f : 54.f;
        gap = posterSurface ? 22.f : 16.f;
        keyGlyph = 20;
    } else if (height < 128) {
        small = 24;
        big = 26;
    }
}

void MediaCard::DrawSmallCover(ID2D1DeviceContext*& context, float& big, float& centerY, float& small, float& mid, float& parted,
    float& reach) {
    D2D1_RECT_F core = D2D1::RectF(mid - big / 2, centerY - big / 2, mid + big / 2, centerY + big / 2);
    for (float side : {-1.f, 1.f}) {
        D2D1_RECT_F piece = D2D1::RectF(mid + side * reach - small / 2, centerY - small / 2, mid + side * reach + small / 2, centerY + small / 2);
        fluid_look::Thread(context, core, piece, true, small * .5f * std::max(0.f, 1 - parted), 1);
    }
}

struct MediaCard::PlayerFrame {
    ID2D1DeviceContext* context;
    const D2D1_RECT_F& rect;
    const MediaSession::State& media;
    const Hooks& hooks;
    float height;
    float corner;
    double since;
    bool arriving;
    D2D1_COLOR_F ink;
    bool column;
};

struct MediaCard::PlayerRows {
    bool poster;
    float left, right, width;
    float routeTop, routeHeight;
    float lineTop = 0, lineHeight = 0;
    float timeTop, timeHeight;
    float keysTop, keysHeight;
    float labelHeight;
};

void MediaCard::DrawTrackTitle(PlayerFrame& frame, const PlayerRows& rows, auto& revealed, ID2D1Bitmap* logo) {
    std::wstring title = frame.media.artist.empty() ? frame.media.title : frame.media.title + L" · " + frame.media.artist;
    if (frame.media.title.empty()) title = L"미디어";
    float room = std::max(1.f, rows.width - 8), symbol = logo ? 13.f + 5 : 0.f;
    float titleWidth = std::min(TextWidth(title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1, std::max(1.f, room - symbol));
    float lineLeft = rows.left + (rows.width - symbol - titleWidth) / 2, titleY = rows.lineTop + rows.lineHeight / 2;
    if (logo) frame.context->DrawBitmap(logo, D2D1::RectF(lineLeft, titleY - 7, lineLeft + 14, titleY + 7), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    revealed(D2D1::RectF(lineLeft + symbol, rows.lineTop, lineLeft + symbol + titleWidth, rows.lineTop + rows.lineHeight), .18, [&] {
        titleLine.Draw(frame.context, title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(lineLeft + symbol, rows.lineTop, lineLeft + symbol + titleWidth, rows.lineTop + rows.lineHeight), frame.ink);
    });
    artistLine.Rest();
    if (ids.art) frame.hooks.spot(ids.art, D2D1::RectF(rows.left, rows.lineTop, rows.right, rows.lineTop + rows.lineHeight));
}

void MediaCard::CalculateRowHeights(const D2D1_RECT_F& rect, float height, PlayerRows& rows) {
    float contentHeight = std::max(98.f, std::min(196.f, height - 16)), extra = std::max(0.f, contentHeight - 98);
    rows.routeTop = rect.top + 8 + (height - 16 - contentHeight) / 2;
    rows.routeHeight = 16 + extra * .125f;
    rows.lineTop = rows.routeTop + rows.routeHeight;
    rows.lineHeight = 24;
    rows.timeTop = rows.lineTop + 24;
    rows.timeHeight = 30 + extra * .375f;
    rows.keysTop = rows.timeTop + rows.timeHeight;
    rows.keysHeight = 28 + extra * .5f;
    rows.labelHeight = 10;
}

void MediaCard::DrawMediaBackground(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, float& corner, auto& media) {
    PrepareArtwork(context, media);
    if (posterSurface || posterEdge < 120) DrawSurface(context, rect, corner, media, .94f);
    // Without a cover the card has no surface of its own; its light words need a dark one in the Fluid light mode.
    if (!media.cover && style::Day()) {
        SelectPlayerTone(context, rect, corner);
    }
}

void MediaCard::SetRowPositions(const D2D1_RECT_F& rect, PlayerRows& rows) {
    float y = rect.top + 12;
    rows.routeTop = y + posterEdge;
    rows.routeHeight = 28;
    rows.timeTop = rows.routeTop + 28;
    rows.timeHeight = 56;
    rows.keysTop = rows.timeTop + 56;
    rows.keysHeight = 70;
    rows.labelHeight = 16;
}

void MediaCard::DrawTransportFace(ID2D1DeviceContext*& context, float& centerY, auto& face, float& centerX, float& size, bool& selected,
    bool& round, D2D1_RECT_F& box, float& alpha) {
    if (round) {
        face->SetColor(D2D1::ColorF(colour::kWhite, 0x24 / 255.f));
        face->SetOpacity(alpha);
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(centerX, centerY), size / 2, size / 2), face.Get());
        if (style::Fluid()) fluid_look::Rim(context, box, size / 2, 1, centerX * .004f, .6f * alpha);
    } else if (selected) {
        face->SetColor(D2D1::ColorF(colour::kWhite, 0x54 / 255.f));
        face->SetOpacity(alpha);
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 13, 13), face.Get());
    }
}

bool MediaCard::RevealControl(ID2D1DeviceContext*& context, bool& making, float& shown, auto& body) {
    if (!making) {
        body();
        return true;
    }
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), shown), nullptr);
    body();
    return false;
}

void MediaCard::DrawTransportKeys(auto& media, auto& stage, auto& born, float& small, float& keyGlyph, float& mid, auto& key,
    float& reach) {
    // While the ring is still on its way there is no key yet; the play key is what it turns into, and the others come
    // out of that.
    born(stage(.44, .06), [&] {
        key(ids.previous, "previous", mid - reach, small, keyGlyph, media.canPrevious, false, true);
        key(ids.next, "next", mid + reach, small, keyGlyph, media.canNext, false, true);
    });
}

void MediaCard::DrawTimeLabels(ID2D1DeviceContext*& context, auto& stage, D2D1_COLOR_F& ink, float& left, float& width,
    float& right, auto& born, std::wstring& elapsed, std::wstring& total, float& timesTop) {
    born(stage(.26, .12), [&] {
        Label(context, elapsed, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, timesTop - 1, left + width / 2, timesTop + 14), ink, false, true);
        if (!total.empty())
            Label(context, total, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(left + width / 2, timesTop - 1, right, timesTop + 14), ink, false, true);
    });
}

void MediaCard::MeasureTimeline(PlayerFrame& frame, const PlayerRows& rows, D2D1_RECT_F& foldKey) {
    if (ids.fold) {
        DrawFoldKey(frame.context, frame.hooks, frame.ink, foldKey);
    }

    // The timeline: the wave bar (the row less 2 above and the times), the times under it (10, white).
    float barHeight = std::max(16.f, rows.timeHeight - rows.labelHeight - 2);
    seekRect = D2D1::RectF(rows.left, rows.timeTop + 2, rows.right, rows.timeTop + 2 + barHeight);
}

void MediaCard::DrawPlaybackActions(PlayerFrame& frame, PlayerRows& rows, auto& stage, bool making, auto& born) {
    // The transport: previous 28, play 32 and next 28 (#24FFFFFF circles, 16 apart) centred; shuffle (18 to 26, glyph
    // 18) at the left, #54FFFFFF while shuffling; a key the app does not allow at .35.
    float cy = rows.keysTop + rows.keysHeight / 2, small = 28, big = 32, gap = 16, keyGlyph = 18;
    PreparePosterSurface(frame.height, rows.poster, small, big, gap, keyGlyph);
    float shuffle = std::max(18.f, std::min(26.f, (rows.width - (small * 2 + big + gap * 2)) / 2));
    float mid = (rows.left + rows.right) / 2;
    Com<ID2D1SolidColorBrush> face;
    frame.context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, 0x24 / 255.f), face.Put());
    auto key = [&](int id, const char* glyph, float cx, float size, float glyphSize, bool allowed, bool selected, bool round) {
        D2D1_RECT_F box = D2D1::RectF(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2);
        frame.hooks.press(id, box, [&] {
            float alpha = allowed ? 1 : .35f;
            DrawTransportFace(frame.context, cy, face, cx, size, selected, round, box, alpha);
            face->SetOpacity(1);
            glyphs::Draw(frame.context, glyph, WithAlpha(frame.ink, alpha), D2D1::Point2F(cx, cy), glyphSize);
        });
    };
    born(stage(.3, .14), [&] {
        key(ids.shuffle, "shuffle", rows.left + shuffle / 2, shuffle, 18, frame.media.canShuffle, frame.media.shuffling, false);
        if (ids.repeat) key(ids.repeat, frame.media.repeat == 1 ? "repeat-one" : "repeat", rows.right - shuffle / 2, shuffle, 18, frame.media.canRepeat, frame.media.repeat != 0, false);
    });
    // Now Bar only: the side keys start inside the play key and draw out of it on liquid threads. In the notification
    // centre and quick settings nothing moves between the player's keys.
    float parted = making ? float(SpringPosition(std::clamp((frame.since - (ringed ? .44 : .16)) / .5, 0.0, 1.0), .72)) : 1;
    float reach = (big / 2 + gap + small / 2) * parted;
    if (parted < .98f && parted > .02f) {
        DrawSmallCover(frame.context, big, cy, small, mid, parted, reach);
    }
    DrawTransportKeys(frame.media, stage, born, small, keyGlyph, mid, key, reach);
    born(stage(.38, .1), [&] { key(ids.play, frame.media.playing ? "pause" : "play", mid, big, 20, frame.media.canPlay, false, true); });
    if (making && frame.since < .5) {
        DrawTimelineLeg(frame.context, frame.rect, frame.since, stage, cy, big, mid);
    }
    if (frame.arriving && !ringed) fluid_look::Sweep(frame.context, frame.rect, frame.corner, float(std::clamp(frame.since / .7, 0.0, 1.0)));
    PrepareWave(frame.arriving);
}

void MediaCard::DrawOutputAndTimeline(PlayerFrame& frame, PlayerRows& rows, const std::wstring& deviceName,
    auto& stage, auto& revealed, ID2D1Bitmap* logo, D2D1_RECT_F& foldKey, auto& born) {
    // The route: device glyph (14) in a 22 column, the output's name (10, semibold), the output key (28, glyph 19) in 36.
    std::wstring output = deviceName;
    if (output.empty()) output = L"오디오 출력";
    bool phones = output.find(L"Buds") != std::wstring::npos || output.find(L"buds") != std::wstring::npos || output.find(L"헤드") != std::wstring::npos ||
                  output.find(L"이어") != std::wstring::npos;
    float routeY = rows.routeTop + rows.routeHeight / 2;
    born(stage(.2, .1), [&] {
        if (!DrawOutputBuds(frame.context, output, frame.ink, D2D1::Point2F(rows.left + 11, routeY), 18)) glyphs::Draw(frame.context, phones ? "headphones" : "volume", frame.ink, D2D1::Point2F(rows.left + 11, routeY), 14);
    });
    revealed(D2D1::RectF(rows.left + 22, rows.routeTop - 2, rows.right - 36, rows.routeTop + rows.routeHeight + 2), ringed ? .2 : .08, [&] {
        Label(frame.context, output, rows.poster ? 11.f : 10.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(rows.left + 22, rows.routeTop - 2, rows.right - 36, rows.routeTop + rows.routeHeight + 2), frame.ink, false);
    });
    D2D1_RECT_F outputKey = D2D1::RectF(rows.right - 32, routeY - 14, rows.right - 4, routeY + 14);
    born(stage(.22, .1), [&] { frame.hooks.press(ids.output, outputKey, [&] { glyphs::Draw(frame.context, "audio-output", frame.ink, D2D1::Point2F(rows.right - 18, routeY), 19); }); });

    // The title line (not with the poster): the source app's logo (font + 5 wide, 4 before the words) and
    // "title · artist", centred, 13 semibold.
    if (!rows.poster) {
        DrawTrackTitle(frame, rows, revealed, logo);
    }
    if (!rows.poster && ids.fold) foldKey = D2D1::RectF(rows.right - 28, rows.lineTop, rows.right, rows.lineTop + 28);
    MeasureTimeline(frame, rows, foldKey);
    seekable = frame.media.canSeek && frame.media.duration > 0;
    if (std::memcmp(&pictureBar, &seekRect, sizeof(seekRect)) || !(pictureSpot == stageSpot)) {
        // It stands elsewhere: drawn with the window until it has come to rest.
        Rejoin();
        pictureBar = seekRect;
        pictureSpot = stageSpot;
    }
    if (seekable) frame.hooks.spot(ids.seek, seekRect);
    double value = SeekValue(frame.media);
    revealed(seekRect, ringed ? .24 : .26, [&] { DrawWave(frame.context, seekRect, value, seekable); });
    std::wstring elapsed = drawnTime = Elapsed(frame.media, value);
    std::wstring total = frame.media.duration > 0 ? Clock(frame.media.duration) : L"";
    float timesTop = rows.timeTop + rows.timeHeight - rows.labelHeight;
    DrawTimeLabels(frame.context, stage, frame.ink, rows.left, rows.width, rows.right, born, elapsed, total, timesTop);
}

void MediaCard::LayoutPlayerRows(const PlayerFrame& frame, PlayerRows& rows) {
    rows.poster = frame.column || (posterEdge >= 120 && coverBitmap);
    rows.left = frame.rect.left + 14;
    rows.right = frame.rect.right - 14;
    rows.width = rows.right - rows.left;
    if (frame.column) {
        // Keep the seek target and playback controls tied to the bottom
        // while the enclosing Start panel gains or loses rows.
        rows.keysHeight = 80;
        rows.keysTop = frame.rect.bottom - 12 - rows.keysHeight;
        rows.timeHeight = 60;
        rows.timeTop = rows.keysTop - rows.timeHeight;
        rows.labelHeight = 16;
        rows.routeHeight = 36;
        rows.routeTop = rows.timeTop - rows.routeHeight;
    } else if (rows.poster) {
        SetRowPositions(frame.rect, rows);
    } else {
        CalculateRowHeights(frame.rect, frame.height, rows);
    }
}

void MediaCard::DrawColumnPoster(PlayerFrame& frame, const PlayerRows& rows, ID2D1Bitmap* logo, D2D1_RECT_F& foldKey) {
    const auto& rect = frame.rect;
    auto* context = frame.context;
    const float mid = (rect.left + rect.right) / 2;
    const float heading = rect.top + 30;
    foldKey = D2D1::RectF(rows.right - 30, heading - 15, rows.right, heading + 15);
    Label(context, L"미디어", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
          D2D1::RectF(rows.left + 2, heading - 15, foldKey.left, heading + 15), frame.ink, false);
    const float bodyTop = rect.top + 54;
    const float space = rows.routeTop - bodyTop;
    const float edge = std::min(rows.width - 4, space - 70);
    const float gap = (space - edge - 58) / 3;
    const float y = bodyTop + gap;
    auto cover = D2D1::RectF(mid - edge / 2, y, mid + edge / 2, y + edge);
    if (coverBitmap) draw::Cover(context, coverBitmap.Get(), cover, 20);
    else glyphs::Draw(context, "play", WithAlpha(frame.ink, .55f), D2D1::Point2F(mid, y + edge / 2), 52);
    if (ids.art && CanOpen(frame.media)) frame.hooks.spot(ids.art, cover);
    const float line = cover.bottom + gap;
    const auto& title = frame.media.title;
    const float symbol = logo ? 23.f : 0.f;
    const float textWidth = std::min(rows.width - symbol, TextWidth(title, 17, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1);
    const float x = mid - (textWidth + symbol) / 2;
    if (logo) context->DrawBitmap(logo, D2D1::RectF(x, line + 5, x + 19, line + 24));
    titleLine.Draw(context, title, 17, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                   D2D1::RectF(x + symbol, line, x + symbol + textWidth, line + 29), frame.ink);
    if (frame.media.artist.empty()) artistLine.Rest();
    else artistLine.Draw(context, frame.media.artist, 13, DWRITE_FONT_WEIGHT_NORMAL,
                         D2D1::RectF(rows.left, line + 30, rows.right, line + 55), WithAlpha(frame.ink, .78f));
}

void MediaCard::PaintPlayerRows(PlayerFrame& frame, const std::wstring& deviceName, auto& stage, auto& revealed) {
    // MediaPlayerModern rows. Poster (the large cover, CompactMedia off): margin 14 12; {cover, 28, 56, 70}: the cover
    // with the words over its shade, the route, the timeline (16-high times), the transport (36 / 44 keys, 22 apart).
    // Otherwise (CompactMedia): margin 14 8; {16, 24, 30, 28} plus a share of the height over 98: the route, the
    // "title · artist" line, the timeline (10-high times), the transport (28 / 32, 16 apart).
    PlayerRows rows;
    LayoutPlayerRows(frame, rows);
    float logoEdge = rows.poster ? std::clamp(posterEdge / 15, 14.f, 24.f) + 1 : 14.f;
    ID2D1Bitmap* logo = appLogo.Get(frame.context, frame.media.appId, logoEdge);
    D2D1_RECT_F foldKey{};

    bool making = frame.arriving && ringed;
    auto born = [&](float shown, const std::function<void()>& body) {
        if (RevealControl(frame.context, making, shown, body)) return;
        frame.context->PopLayer();
    };

    if (frame.column) DrawColumnPoster(frame, rows, logo, foldKey);
    else DrawStillCover(frame.context, frame.rect, frame.media, frame.hooks, frame.since, stage, frame.ink, rows.poster, logo, foldKey, making);

    DrawOutputAndTimeline(frame, rows, deviceName, stage, revealed, logo, foldKey, born);
    DrawPlaybackActions(frame, rows, stage, making, born);
}

void MediaCard::Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, const MediaSession::State& media, const std::wstring& deviceName, float dpiScale,
                     const Hooks& hooks, bool column) {
    // The modern dense MediaPlayerView (MediaPlayerModern, CompactMedia, no poster) in the 4 x 2 widget: margin 14 8;
    // rows {16, 24, 30, 28} plus a share of the height over 98 (.125, 0, .375, .5): the output route, the centred
    // "title · artist", the wave timeline with times under it, and shuffle at the left of previous / play / next.
    // Behind it the cover fills the card under a tone made from it (ArtworkPalette.PlayerSurface, .94).
    float height = rect.bottom - rect.top;
    DrawMediaBackground(context, rect, corner, media);
    if (column && !coverBitmap && !style::Day()) SelectPlayerTone(context, rect, corner);
    // The Fluid UI's arrival, on opening and again for each new track: a light runs across the card, the words and the
    // wave come in behind it from the left, and the side keys part from the play key.
    double now = FrameClock::Milliseconds() / 1000.0;
    std::wstring playingNow = media.title + L'\n' + media.artist;
    if (!track.empty() && track != playingNow) arriveAt = now;
    track = playingNow;
    double since = style::FluidMotion() && style::Animations() ? (now - arriveAt) * style::Pace() : 100;
    bool arriving = since < .9;
    auto stage = [since](double from, double span) {
        double t = std::clamp((since - from) / span, 0.0, 1.0);
        return float(t * t * (3 - 2 * t));
    };
    auto revealed = [&](const D2D1_RECT_F& area, double from, const std::function<void()>& body) {
        if (arriving) fluid_look::Reveal(context, area, stage(from, .45), body);
        else body();
    };
    carrier = hooks.over;
    if (!carrier || arriving || Rippling() || pace == Pace::Still || !carrier->Where(context, stageSpot)) carrier = nullptr;
    if (!carrier) Rejoin();
    if (!gone) gone = std::make_shared<std::function<void()>>([this] { Rejoin(); carrier = nullptr; });
    if (carrier) carrier->Claim(gone);
    (void)dpiScale;  // The live context includes host DPI and every enclosing transform.
    PlayerFrame frame{context, rect, media, hooks, height, corner, since, arriving, ControlWhite(), column && height >= 400};
    PaintPlayerRows(frame, deviceName, stage, revealed);
}

}  // namespace otb

namespace otb {

MediaSession::State MediaCard::Sample() {
    // The C# media9 check's track: 1:43 of 3:34, playing, a pink cover (ArtworkPalette.Sample(rgb(210, 38, 144))).
    MediaSession::State sample;
    sample.active = sample.playing = sample.canPlay = sample.canPrevious = sample.canNext = sample.canSeek = sample.canShuffle = sample.canRepeat = true;
    sample.title = L"中央に表示する曲名";
    sample.artist = L"아티스트";
    // --panel-probe with a title too long for its slot, for the marquee.
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_LONG", nullptr, 0)) sample.title = L"1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 34 35 36 37 38 39 40";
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

namespace otb {

namespace {
constexpr double kRippleSeconds = .55;
}

bool MediaCard::Rippling() const { return rippleOn && rippleAt >= 0 && FrameClock::Paced() - rippleAt < kRippleSeconds; }

// The cover filling the shape under its tone (176 -> 196 alpha).
void MediaCard::DrawArtworkSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, ID2D1Bitmap* bitmap, D2D1_COLOR_F toneSource) {
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    D2D1_SIZE_F size = bitmap->GetSize();
    float scale = std::max(w / size.width, h / size.height);
    float sw = w / scale, sh = h / scale;
    D2D1_RECT_F source = D2D1::RectF((size.width - sw) / 2, (size.height - sh) / 2, (size.width + sw) / 2, (size.height + sh) / 2);
    context->DrawBitmap(bitmap, rect, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &source);
    D2D1_COLOR_F tone = D2D1::ColorF(std::round(toneSource.r * 255 * .2f) / 255, std::round(toneSource.g * 255 * .2f) / 255, std::round(toneSource.b * 255 * .2f) / 255);
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(tone.r, tone.g, tone.b, 176 / 255.f)}, {1.f, D2D1::ColorF(tone.r, tone.g, tone.b, 196 / 255.f)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> tint;
    collection = gradient::Stops(context, stops, 2);
    if (collection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, rect.top), D2D1::Point2F(0, rect.bottom)), collection.Get(), tint.Put());
    if (tint) context->FillRectangle(rect, tint.Get());
}

void MediaCard::DrawRippleShape(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, double& since) {
    // The wave: eased out, from the cover to the farthest corner.
    D2D1_POINT_2F from = rippleOrigin;
    if (from.x < rect.left - 1 || from.x > rect.right + 1 || from.y < rect.top - 1 || from.y > rect.bottom + 1)
        from = D2D1::Point2F(rect.left + 24, (rect.top + rect.bottom) / 2);
    float reach = 0;
    for (D2D1_POINT_2F corner2 : {D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.right, rect.top), D2D1::Point2F(rect.left, rect.bottom),
                                  D2D1::Point2F(rect.right, rect.bottom)})
        reach = std::max(reach, std::hypot(corner2.x - from.x, corner2.y - from.y));
    float k = float(since / kRippleSeconds), eased = 1 - (1 - k) * (1 - k) * (1 - k);
    float radius = std::max(1.f, reach * eased);
    DrawArtworkSurface(context, rect, oldBitmap.Get(), oldTone);
    Com<ID2D1EllipseGeometry> wave;
    Graphics::Instance().D2DFactory()->CreateEllipseGeometry(D2D1::Ellipse(from, radius, radius), wave.Put());
    if (wave) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), wave.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE), nullptr);
        DrawArtworkSurface(context, rect, coverBitmap.Get(), toneColor);
        context->PopLayer();
    } else {
        DrawArtworkSurface(context, rect, coverBitmap.Get(), toneColor);
    }
    // The wave's edge: a soft light in Fluid, a faint line otherwise; it fades as it reaches the farthest corner.
    Com<ID2D1SolidColorBrush> edge;
    bool fluid = style::FluidMotion();
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, (fluid ? .55f : .18f) * (1 - k)), edge.Put());
    if (edge) {
        if (fluid)
            for (int i = 3; i >= 1; --i) {
                edge->SetOpacity((.10f + .12f * (3 - i)) * (1 - k));
                context->DrawEllipse(D2D1::Ellipse(from, radius, radius), edge.Get(), 1.5f * i);
            }
        else
            context->DrawEllipse(D2D1::Ellipse(from, radius, radius), edge.Get(), 1.2f);
    }
}

void MediaCard::DrawRippleSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, float opacity) {
    if (!coverBitmap) return;
    Com<ID2D1RoundedRectangleGeometry> shape;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, corner, corner), shape.Put());
    context->PushLayer(D2D1::LayerParameters1(rect, shape.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
    double since = rippleAt >= 0 ? FrameClock::Paced() - rippleAt : kRippleSeconds;
    if (oldBitmap && since < kRippleSeconds) {
        DrawRippleShape(context, rect, since);
    } else {
        if (oldBitmap) oldBitmap.Reset();
        DrawArtworkSurface(context, rect, coverBitmap.Get(), toneColor);
    }
    context->PopLayer();
}

}  // namespace otb
