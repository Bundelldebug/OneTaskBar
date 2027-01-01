#include "launcher/NowBar.h"

#include <filesystem>
#include <fstream>

#include <dwmapi.h>
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "PanelProbe.h"
#include "settings/SettingsModel.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "core/RustFeatures.h"
#include "gfx/ProbeScreen.h"

namespace otb {
namespace {
void PumpReference(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
}  // namespace

void NowBar::CheckInterruptedOpen(auto& check, auto& bar, const float& width, auto& capture, auto& commands, auto& click,
    int& opened) {
    check(L"Interrupted opening settles compactly without a retained canvas", !bar.moving && !bar.expanded && std::abs(bar.current.w - width) < 1);
    bar.SetExpanded(true);
    PumpReference(1000);
    check(L"Folded thumbnail expands without opening an app", bar.expanded && opened == 0 && commands == std::vector<int>{kPrevious, kPlay, kNext});
    check(L"Reference opens the normal full player", bar.expanded && bar.current.h > 44);
    check(L"Expanded player captured", capture(L"nowbar-reference-expanded"));
    check(L"Expanded media title opens its app only after folding", click(kArt) && opened == 1 && !bar.expanded);
    PumpReference(1000);
    bar.SetExpanded(true);
    PumpReference(1000);
    bar.Conceal(true);
    check(L"Hiding an expanded owner clears its moving state", !bar.moving && !FrameClock::Instance().Running(&bar));
    bar.Conceal(false);
    PumpReference(1000);
    check(L"Fullscreen return completes the full compact shape", bar.shown && !bar.expanded && !bar.moving && std::abs(bar.current.w - bar.Fit(false).w) < 1 && std::abs(bar.current.h - 44) < 1);
    bar.SetExpanded(false);
    PumpReference(1000);
    bar.media.cover.Reset();
    bar.Refresh();
    PumpReference(200);
    check(L"Missing cover retains fixed size", bar.Fit(false).w == width);
    check(L"No-cover capsule captured", capture(L"nowbar-reference-no-cover"));
    data::SetPreferenceNumber("NowBarStyle", 0);
    style::Reload();
    bar.Refresh();
    PumpReference(1000);
    check(L"Classic style remains selectable and actually folded", !bar.referenceStyle && bar.Fit(false).h == 44 && std::abs(bar.current.h - 44) < 1 && !bar.expanded);
    check(L"Classic capsule captured", capture(L"nowbar-classic"));
    data::SetPreferenceNumber("NowBarStyle", 1);
    data::SetPreference("Animations", false);
    style::Reload();
    bar.Refresh();
    check(L"Disabled animations apply geometry immediately", bar.referenceStyle && !bar.moving && !FrameClock::Instance().Running(&bar));
    check(L"Disabled animations stop title and wave clocks", !bar.titleTimer && !FrameClock::Instance().Running(&bar.activity));
    bar.Conceal(true);
    check(L"Hidden reference retires brushes and clocks", !bar.referenceDevice && !bar.waveBrushes[0] && !bar.titleTimer && !FrameClock::Instance().Running(&bar.activity));
}

void NowBar::CheckInteractiveMotion(auto& check) {
    auto& clock = FrameClock::Instance();
    int passive = 0, interactive = 0;
    double elapsed = 0;
    clock.RunPassive(&passive, [&](double seconds) { ++passive; elapsed += seconds; return true; });
    clock.Tick();
    clock.Run(&interactive, [&](double) { ++interactive; return true; });
    clock.Tick();
    check(L"Endless motion has every frame that interactive motion has", passive == 2 && interactive == 1);
    clock.Stop(&interactive);
    Sleep(30);
    clock.Tick();
    check(L"It goes on by the time that has passed", passive == 3 && elapsed > .020);
    // Alone, it has the display's frames too: counted over half a second in the message loop.
    int alone = passive;
    LARGE_INTEGER from{}, to{}, frequency{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&from);
    RunMessagesFor(500);
    QueryPerformanceCounter(&to);
    const double seconds = double(to.QuadPart - from.QuadPart) / double(frequency.QuadPart), rate = (passive - alone) / seconds;
    Log("frame-rate", std::to_string(rate) + " of " + std::to_string(clock.Rate()) + " a second");
    check(L"Endless motion alone keeps the display's rate", rate > clock.Rate() * .8);
    // Opening a panel takes a moment on this thread. What it starts begins at its first picture all the same.
    int opening = 0;
    double first = 0, second = 0;  // a leap would be the 50 ms a step is held to
    Sleep(80);
    clock.Run(&opening, [&](double seconds) { return (++opening == 1 ? first : second) = seconds, opening < 2; });
    RunMessagesFor(100);
    check(L"An opening does not leap when a wave was running", opening == 2 && first > 0 && second < .040);
    clock.Run(&interactive, [&](double) { ++interactive; return true; });
    otb_display_probe(false);
    check(L"With the displays off interactive motion still ends", !clock.Unseen());
    clock.Stop(&interactive);
    check(L"With the displays off decoration stands still", clock.Unseen() && clock.Decoration());
    otb_display_probe(true);
    check(L"It goes on when one is on again", !clock.Unseen());
    clock.Stop(&passive);
}

bool NowBar::SetReferenceStyle(bool& passed, double& paintCpuUs, double& paintWallUs, auto& checks, auto& check,
    auto& original) {
    settings::Prefs prefs;
    prefs.Load();
    settings::Host host;
    auto sections = settings::BuildSections({&prefs, &host, [](const auto&) {}, [] {}, nullptr});
    bool choice = false;
    for (auto& section : sections) for (auto& block : section.blocks) {
        if (block.title != L"라이브 액티비티 스타일") continue;
        block.set(1);
        choice = prefs.Int("NowBarStyle", -1) == 0;
        block.set(0);
        choice = choice && prefs.Int("NowBarStyle", -1) == 1;
    }
    check(L"Actual style choice saves reference and classic", choice);
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("paintCpuUs", Json::Of(paintCpuUs));
    report.Set("paintWallUs", Json::Of(paintWallUs));
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Real Now Bar geometry/rendering, controlled playing/paused states, owned-window inert command routing and settings callbacks; no real media command")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"nowbar-reference.json", std::ios::binary) << report.Serialize();
    return passed;
}

std::vector<COLORREF> NowBar::CaptureReferenceOrigin(auto& bar) {
    std::vector<COLORREF> colours;
    const auto scale = bar.surface->Scale();
    POINT origin{0, 0};
    ClientToScreen(bar.Handle(), &origin);
    HDC screen = probe_screen::Read();
    for (int i = 1; i <= 20; ++i) {
        const int x = origin.x + int((bar.current.x - bar.host.x + bar.current.w * (.15f + i * .035f)) * scale);
        const int y = origin.y + int((bar.current.y - bar.host.y + bar.current.h - 2.5f) * scale);
        colours.push_back(GetPixel(screen, x, y));
    }
    ReleaseDC(nullptr, screen);
    return colours;
}

bool NowBar::MeasureReferenceBox(auto& bar, int& id) {
    for (const auto& spot : bar.spots) {
        if (spot.id != id) continue;
        const auto box = spot.rect;
        const float scale = bar.surface->Scale();
        const auto point = MAKELPARAM(int((box.left + box.right) / 2 * scale), int((box.top + box.bottom) / 2 * scale));
        SendMessageW(bar.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(bar.Handle(), WM_LBUTTONUP, 0, point);
        return true;
    }
    return false;
}

void NowBar::SetBarFixture(auto& check, auto& original) {
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Remove("NowBarStyle");
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("LightEffects", Json::Of(false));
    fixture.Set("ShowNowBar", Json::Of(true));
    fixture.Set("DexDesktop", Json::Of(false));
    fixture.Set("DockEdge", Json::Of(3.0));
    fixture.Set("DockAlignLeft", Json::Of(true));
    fixture.Set("NowBarLargeCover", Json::Of(false));
    check(L"Copied reference settings saved", data::Save(L"settings.json", fixture));
    style::Reload();
    {
        CheckInteractiveMotion(check);
    }
}

void NowBar::CheckExpansionState(auto& check, auto& bar, const float& width, auto& capture, int& opened) {
    bar.media.appId = L"fixture.nowbar.media";
    bar.probeOpenMedia = [&](const std::wstring& app) {
        if (app == L"fixture.nowbar.media" && !bar.expanded) ++opened;
    };
    bar.Refresh();
    const auto scale = bar.surface->Scale();
    const auto artPoint = MAKELPARAM(int((bar.current.x - bar.host.x + 24) * scale), int((bar.current.y - bar.host.y + 22) * scale));
    SendMessageW(bar.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, artPoint);
    SendMessageW(bar.Handle(), WM_LBUTTONUP, 0, artPoint);
    PumpReference(80);
    check(L"Expansion has a visible intermediate shape and content fade", bar.moving && bar.current.w > width + 5 && bar.current.w < bar.target.w - 5 && bar.playerFade > 0 && bar.playerFade < 1);
    capture(L"nowbar-reference-opening-080");
    const auto interrupted = bar.current;
    const auto fade = bar.compactFade;
    bar.SetExpanded(false);
    check(L"Reversal preserves actual bounds and content opacity", bar.current.x == interrupted.x && bar.current.y == interrupted.y && bar.current.w == interrupted.w && bar.current.h == interrupted.h && bar.compactFade == fade);
    PumpReference(80);
    capture(L"nowbar-reference-reversing-080");
    PumpReference(700);
}

void NowBar::CheckTitleCenter(double& paintCpuUs, double& paintWallUs, auto& check, auto& bar) {
    FILETIME created{}, exited{}, kernelA{}, userA{}, kernelB{}, userB{};
    LARGE_INTEGER before{}, after{}, frequency{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&before);
    GetThreadTimes(GetCurrentThread(), &created, &exited, &kernelA, &userA);
    for (int i = 0; i < 240; ++i) { bar.activityTime += 1.0 / 144; bar.Paint(); }
    GetThreadTimes(GetCurrentThread(), &created, &exited, &kernelB, &userB);
    QueryPerformanceCounter(&after);
    auto ticks = [](FILETIME value) { return (static_cast<unsigned long long>(value.dwHighDateTime) << 32) | value.dwLowDateTime; };
    paintCpuUs = (ticks(kernelB) + ticks(userB) - ticks(kernelA) - ticks(userA)) / 10.0 / 240;
    paintWallUs = (after.QuadPart - before.QuadPart) * 1000000.0 / frequency.QuadPart / 240;
    bool centredPlay = false;
    for (const auto& spot : bar.spots) if (spot.id == kPlay) centredPlay = std::abs((spot.rect.left + spot.rect.right) / 2 + bar.host.x - bar.current.x - (bar.current.w / 2 + 6)) < .5f;
    check(L"Title centre axis follows the play button six DIPs right", centredPlay);
    bar.media.title = L"긴 제목은 고정된 나우바 안에서 자동으로 흐릅니다 · A long media title remains inside a fixed width capsule";
    bar.Refresh();
    PumpReference(250);
}

void NowBar::CheckRibbonResume(auto& check, auto& bar, auto& capture) {
    PumpReference(100);
    check(L"Resuming ribbon grows through an intermediate height", bar.waveAmount > .1f && bar.waveAmount < .99f);
    capture(L"nowbar-reference-resuming");
    bar.media.playing = false;
    bar.Refresh();
    PumpReference(80);
    const float reversingWave = bar.waveAmount;
    bar.media.playing = true;
    bar.Refresh();
    check(L"Rapid resume preserves the current wave height", reversingWave > 0 && bar.waveAmount == reversingWave);
    PumpReference(650);
    bar.media.playing = false;
    bar.Refresh();
    PumpReference(750);
}

void NowBar::CheckUnsupportedAction(auto& check, auto& bar, auto& click) {
    bar.media.canPrevious = false;
    bar.Refresh();
    check(L"Unsupported previous command has no target", !click(kPrevious));
    bar.media.canPrevious = true;
    bar.media.canNext = false;
    bar.Refresh();
    check(L"Unsupported next command has no target", !click(kNext));
    bar.media.title = L"풍요로운 밤";
    bar.Refresh();
    PumpReference(200);
}

void NowBar::CheckPausedPixels(auto& check, auto& wavePixels, auto& capture, auto& playingPixels) {
    check(L"Paused capsule captured without a ribbon", capture(L"nowbar-reference-paused"));
    const auto pausedPixels = wavePixels();
    int changedPixels = 0;
    for (size_t i = 0; i < pausedPixels.size(); ++i) {
        const auto a = playingPixels[i], b = pausedPixels[i];
        if (std::abs(int(GetRValue(a)) - int(GetRValue(b))) + std::abs(int(GetGValue(a)) - int(GetGValue(b))) + std::abs(int(GetBValue(a)) - int(GetBValue(b))) > 45) ++changedPixels;
    }
    check(L"Actual ribbon pixels disappear when paused", changedPixels >= 8);
    PumpReference(1800);
    check(L"Long title captured after real scrolling", capture(L"nowbar-reference-scrolled"));
}

void NowBar::PlaceReferenceBar(auto& check, MONITORINFO& info, auto& bar) {
    // Keep the fixture near the bottom of the actual monitor, independently of its size/DPI.
    bar.dockTop = [&] { return (info.rcMonitor.bottom - info.rcMonitor.top) / bar.surface->Scale() * style::DockZoom() - 100; };
    bar.Refresh();
    PumpReference(1000);
    check(L"Reference style is default in95 and Fluid", bar.referenceStyle);
}

void NowBar::CheckPlayingRibbon(auto& check, auto& bar, const float& width) {
    const double phase = bar.activityTime;
    PumpReference(150);
    check(L"Playing ribbon phase advances", bar.activityTime > phase);
    check(L"Actual folded geometry matches the dock", std::abs(bar.current.h - 44) < 1 && std::abs(bar.current.w - width) < 1);
    RECT resting{};
    GetWindowRect(bar.Handle(), &resting);
    check(L"Resting renderer retains no expanded-player canvas", resting.right - resting.left <= LONG(width * bar.surface->Scale() + 2) && resting.bottom - resting.top <= LONG(44 * bar.surface->Scale() + 2));
}

// The wave as a moved picture against the wave as the capsule draws it, at the same moment of it.
void NowBar::CheckReel(auto& check, auto& bar, auto& capture) {
    auto pixels = [&] {
        PumpReference(120);  // what was drawn is handed over from the message loop
        DwmFlush();
        RECT at{};
        GetWindowRect(bar.Handle(), &at);
        const int width = at.right - at.left, height = at.bottom - at.top;
        std::vector<UINT32> values(size_t(width) * size_t(height));
        HDC screen = probe_screen::Read(), copy = CreateCompatibleDC(screen);
        HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
        HGDIOBJ before = SelectObject(copy, bitmap);
        BitBlt(copy, 0, 0, width, height, screen, at.left, at.top, SRCCOPY);
        SelectObject(copy, before);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        GetDIBits(copy, bitmap, 0, UINT(height), values.data(), &info, DIB_RGB_COLORS);
        DeleteObject(bitmap);
        DeleteDC(copy);
        ReleaseDC(nullptr, screen);
        // Only the foot, where the wave is.
        return std::vector<UINT32>(values.end() - width * int(9 * bar.surface->Scale()), values.end());
    };
    PumpReference(700);
    check(L"The playing wave becomes a picture that is only moved", bar.reelShows && bar.reel.Shown());
    FrameClock::Instance().Stop(&bar.activity);
    // A moment that falls on a picture of the first ribbon; the others are within half a step of it.
    int worst = 0, differing = 0;
    size_t compared = 0;
    for (double time : {3.0, 7.4, 11.9}) {
        bar.activityTime = time;
        bar.StepSprites();
        bar.Paint();
        const bool moved = bar.StepSprites();
        const auto reel = pixels();
        if (time == 3.0) capture(L"nowbar-reel");
        bar.HideSprites();
        bar.Paint();
        const auto drawn = pixels();
        if (time == 3.0) capture(L"nowbar-drawn");
        if (!moved || reel.size() != drawn.size()) differing = 1 << 20;
        for (size_t i = 0; i < std::min(reel.size(), drawn.size()); ++i) {
            const int off = std::max(std::abs(int(reel[i] & 255) - int(drawn[i] & 255)), std::abs(int(reel[i] >> 16 & 255) - int(drawn[i] >> 16 & 255)));
            worst = std::max(worst, off);
            differing += off > 24;
            ++compared;
        }
    }
    Log("nowbar", "reel against drawing: " + std::to_string(differing) + " of " + std::to_string(compared) + " pixels differ, at most by " + std::to_string(worst));
    check(L"It is the picture the capsule drew", compared > 0 && differing < int(compared / 200));
    bar.UpdateActivity();
}

void NowBar::ExerciseRibbonFrames(double& paintCpuUs, double& paintWallUs, auto& check, auto& bar, const float& width,
    auto& wavePixels, auto& capture) {
    check(L"Playing ribbon uses the display frame clock", FrameClock::Instance().Running(&bar.activity));
    CheckPlayingRibbon(check, bar, width);
    check(L"Playing short-title capsule captured", capture(L"nowbar-reference-playing"));
    const auto playingPixels = wavePixels();
    CheckReel(check, bar, capture);
    CheckTitleCenter(paintCpuUs, paintWallUs, check, bar);
    check(L"Long title keeps identical capsule width and scrolls", bar.Fit(false).w == width && bar.capsuleTitle.Moving());
    PumpReference(700);
    check(L"A long title moves as a picture over the capsule", bar.capsuleTitle.Lifted());
    capture(L"nowbar-title-lifted");
    check(L"Wave and title share one frame source", !bar.titleTimer && FrameClock::Instance().Running(&bar.activity));
    bar.media.playing = false;
    bar.Refresh();
    const float fullWave = bar.waveAmount;
    check(L"Pause starts from the visible wave instead of removing it", fullWave > .9f && FrameClock::Instance().Running(&bar.activity));
    PumpReference(100);
    check(L"Paused wave sinks smoothly while its phase slows", bar.waveAmount > 0 && bar.waveAmount < fullWave && FrameClock::Instance().Running(&bar.activity));
    capture(L"nowbar-reference-pausing");
    PumpReference(650);
    const double pausedPhase = bar.activityTime;
    PumpReference(100);
    check(L"Settled pause releases the wave frame clock", bar.waveAmount == 0 && !FrameClock::Instance().Running(&bar.activity) && bar.activityTime == pausedPhase);
    check(L"Paused long title retains its own marquee clock", bar.titleTimer && bar.Fit(false).w == width);
    CheckPausedPixels(check, wavePixels, capture, playingPixels);
    std::vector<int> commands;
    bar.probeCommand = [&](int id) { commands.push_back(id); };
    auto click = [&](int id) {
        return MeasureReferenceBox(bar, id);
    };
    check(L"Compact previous, play and next route independently of opening", click(kPrevious) && click(kPlay) && click(kNext) && commands == std::vector<int>{kPrevious, kPlay, kNext} && !bar.expanded);
    CheckUnsupportedAction(check, bar, click);
    check(L"Paused short title has no continuous animation", !bar.titleTimer && !FrameClock::Instance().Running(&bar.activity) && !FrameClock::Instance().Running(&bar));
    bar.media.playing = true;
    bar.Refresh();
    check(L"Resume starts from a flat ribbon with one frame source", bar.waveAmount == 0 && FrameClock::Instance().Running(&bar.activity));
    CheckRibbonResume(check, bar, capture);
    check(L"Rapid playback changes still retire the paused wave clock", bar.waveAmount == 0 && !FrameClock::Instance().Running(&bar.activity));
    int opened = 0;
    CheckExpansionState(check, bar, width, capture, opened);
    CheckInterruptedOpen(check, bar, width, capture, commands, click, opened);
}

// The headline capsule: black with the cover as its inset tile, and the usual player when opened.
void NowBar::CheckHeadline(auto& check, auto& bar, const auto& cover, auto& capture) {
    data::SetPreferenceNumber("NowBarStyle", 2);
    data::SetPreference("Animations", true);
    style::Reload();
    bar.media.cover = cover;
    bar.media.playing = true;
    bar.Conceal(false);
    bar.Refresh();
    PumpReference(900);
    check(L"Headline selectable and shown", bar.headlineStyle && bar.shown && !bar.expanded && capture(L"headline-bottom"));
    const float scale = bar.surface->Scale();
    POINT at{LONG((bar.current.x - bar.host.x + bar.current.w * .5f) * scale), LONG((bar.current.y - bar.host.y + 7) * scale)};
    ClientToScreen(bar.Handle(), &at);
    HDC screen = probe_screen::Read();
    const COLORREF face = GetPixel(screen, at.x, at.y);
    ReleaseDC(nullptr, screen);
    check(L"Headline face is black", face != CLR_INVALID && GetRValue(face) < 24 && GetGValue(face) < 24 && GetBValue(face) < 24);
    bar.SetExpanded(true);
    PumpReference(80);
    capture(L"headline-opening-080");
    PumpReference(1000);
    check(L"Headline opens the full player", bar.expanded && bar.current.h > 44 && capture(L"headline-expanded"));
    bar.SetExpanded(false);
    PumpReference(80);
    check(L"Headline rim is there while folding", bar.moving && bar.current.w > bar.Fit(false).w + 5 && capture(L"headline-folding-080"));
    PumpReference(60);
    capture(L"headline-folding-140");
    PumpReference(900);
    check(L"Headline folds back", !bar.expanded && std::abs(bar.current.h - 44) < 1);
    const float chosen = bar.Fit(false).w;
    bar.widthChosen = false;
    bar.statusWide = [] { return 297.f; };
    const float brief = bar.Fit(false).w;
    check(L"Headline is no longer than a short title needs", chosen == 164 && brief >= 164 && brief < 297 - 1);
    bar.Replace();
    PumpReference(900);
    capture(L"headline-long");
    CheckHeadlineTitle(check, bar, capture);
    bar.statusWide = nullptr;
}

// Letters in the folded capsule's title place, as the screen shows them.
int NowBar::TitlePixels(auto& bar, float top, float bottom) {
    PumpReference(120);  // what was drawn is handed over from the message loop
    DwmFlush();
    const float scale = bar.surface->Scale(), left = bar.current.x - bar.host.x, y = bar.current.y - bar.host.y;
    const int width = int(bar.current.w * .45f * scale), height = int((bottom - top) * scale);
    POINT at{LONG((left + bar.current.w * .45f) * scale), LONG((y + top) * scale)};
    ClientToScreen(bar.Handle(), &at);
    HDC screen = probe_screen::Read(), copy = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ before = SelectObject(copy, bitmap);
    BitBlt(copy, 0, 0, width, height, screen, at.x, at.y, SRCCOPY);
    int letters = 0;
    for (int row = 0; row < height; ++row)
        for (int column = 0; column < width; ++column) {
            const COLORREF pixel = GetPixel(copy, column, row);
            letters += GetRValue(pixel) > 200 && GetGValue(pixel) > 200 && GetBValue(pixel) > 200;
        }
    SelectObject(copy, before);
    DeleteObject(bitmap);
    DeleteDC(copy);
    ReleaseDC(nullptr, screen);
    return letters;
}

// The width setting, through the settings file: automatic until something is saved, a width saved before there was a choice
// is kept, and the switch decides over both.
void NowBar::CheckWidthSetting(auto& check, auto& bar, const std::wstring& lengthy, auto& capture) {
    const std::wstring before = bar.media.title;
    Json original;
    data::Load(L"settings.json", original);
    struct Case {
        const char* name;
        int width;      // saved, or 0
        int automatic;  // saved, or -1
        float expected; // or 0: the title's
    };
    constexpr float kSaved = 220;
    const Case cases[] = {{"nothing", 0, -1, 0}, {"lowest width", prefs::kMediaWidth.low, -1, float(prefs::kMediaWidth.low)}, {"a width", int(kSaved), -1, kSaved},
                          {"a width, automatic", int(kSaved), 1, 0}, {"a width, not automatic", int(kSaved), 0, kSaved},
                          {"not automatic", 0, 0, float(prefs::kMediaWidth.fallback)}};
    for (const int style : {2, 1, 0}) {
        for (const auto& one : cases) {
            Json settings = original;
            settings.Set("NowBarStyle", Json::Of(double(style)));
            settings.Remove(prefs::kMediaWidth.key);
            settings.Remove(prefs::kMediaWidthAuto);
            if (one.width) settings.Set(prefs::kMediaWidth.key, Json::Of(double(one.width)));
            if (one.automatic >= 0) settings.Set(prefs::kMediaWidthAuto, Json::Of(one.automatic > 0));
            check(L"Width setting saved", data::Save(L"settings.json", settings));
            style::Reload();
            bar.media.title = L"sans.";
            bar.Refresh();
            const float small = bar.Fit(false).w;
            const bool looked = !one.width && one.automatic < 0;  // the rest differ only in what was saved
            if (looked) PumpReference(700);
            const bool drawnSmall = std::abs(bar.current.w - small) < 1;
            if (looked) capture(style == 2 ? L"width-auto-short-headline" : style ? L"width-auto-short-new" : L"width-auto-short-classic");
            if (looked) {
                bar.media.title = L"Surface Laptop Ultra | Stepping";
                bar.Refresh();
                PumpReference(700);
                const float middle = bar.Fit(false).w;
                check(L"The automatic width shows a title of middle length whole", middle > small && middle < 306 && !bar.capsuleTitle.Moving());
            }
            bar.media.title = lengthy;
            bar.Refresh();
            const float large = bar.Fit(false).w;
            if (looked) PumpReference(700);
            const bool drawnLarge = std::abs(bar.current.w - large) < 1;
            if (looked) capture(style == 2 ? L"width-auto-long-headline" : style ? L"width-auto-long-new" : L"width-auto-long-classic");
            Log("nowbar", "width setting, style " + std::to_string(style) + ", " + one.name + ": short title " + std::to_string(small) + ", long title " + std::to_string(large));
            if (one.expected > 0) check(L"A saved width is kept for every title", std::abs(small - one.expected) < 1 && std::abs(large - one.expected) < 1);
            else check(L"The automatic width follows the title", small < large - 50 && small >= prefs::kMediaWidth.low);
            if (looked) check(L"The capsule on the screen takes the new title's length", drawnSmall && drawnLarge);
        }
    }
    check(L"Settings put back", data::Save(L"settings.json", original));
    style::Reload();
    bar.media.title = before;
    bar.Refresh();
    PumpReference(700);
}

// A long title: one title on the screen while it moves, and room for it where the status capsule is short.
void NowBar::CheckHeadlineTitle(auto& check, auto& bar, auto& capture) {
    const std::wstring brief = bar.media.title;
    const std::wstring lengthy = L"긴 제목은 고정된 나우바 안에서 자동으로 흐릅니다 · A long media title remains inside a fixed width capsule";
    bar.statusWide = [] { return 165.f; };
    bar.media.title = lengthy;
    const float roomy = bar.Fit(false).w;
    Log("nowbar", "headline beside a status capsule of 165: long title " + std::to_string(roomy));
    check(L"A long headline title is not held to a short status capsule", roomy > 300);
    bar.Replace();
    PumpReference(900);
    check(L"The capsule on the screen has that length", std::abs(bar.current.w - roomy) < 1 && capture(L"headline-long-title"));
    bar.widthChosen = true;
    check(L"A width chosen in the settings holds for a long title too", std::abs(bar.Fit(false).w - bar.mediaWidth) < 1);
    CheckWidthSetting(check, bar, lengthy, capture);
    bar.widthChosen = false;
    for (const int style : {2, 0}) {
        data::SetPreferenceNumber("NowBarStyle", style);
        style::Reload();
        bar.Refresh();
        PumpReference(2600);  // past its first rest, so a second title would stand elsewhere
        const float top = style == 2 ? 8.f : 3.f, bottom = style == 2 ? 36.f : 19.f;
        const bool lifted = bar.capsuleTitle.Lifted() && bar.titleTimer;
        const int moving = TitlePixels(bar, top, bottom);
        capture(style == 2 ? L"headline-title-moving" : L"classic-title-moving");
        // Without the picture the window itself must hold no title.
        frame_timer::Stop(bar.Handle(), kTitleTimer);
        bar.titleTimer = false;
        bar.capsuleTitle.Lower();
        const int left = TitlePixels(bar, top, bottom);
        capture(style == 2 ? L"headline-title-under" : L"classic-title-under");
        Log("nowbar", "style " + std::to_string(style) + ": letters " + std::to_string(moving) + ", under the picture " + std::to_string(left));
        check(style == 2 ? L"A long headline title moves as a picture" : L"A long classic title moves as a picture", lifted && moving > 40);
        check(style == 2 ? L"No second headline title stands under it" : L"No second classic title stands under it", left == 0);
        bar.Paint();
        PumpReference(200);
        check(L"The moving title comes back after a new drawing", bar.capsuleTitle.Lifted() && bar.titleTimer);
    }
    bar.media.title = brief;
    data::SetPreferenceNumber("NowBarStyle", 2);
    style::Reload();
    bar.Refresh();
    PumpReference(700);
    check(L"A short title after a long one is drawn by the window", !bar.capsuleTitle.Lifted() && !bar.titleTimer && TitlePixels(bar, 8, 36) > 0);
}

bool NowBar::CheckReference() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    double paintCpuUs = 0, paintWallUs = 0;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    Json original;
    SetBarFixture(check, original);
    {
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(style::DockMonitor(), &info);
        NowBar bar([] { return 700.f; }, [] { return 650.f; });
        bar.ProbeShow(false);
        PlaceReferenceBar(check, info, bar);
        const float width = bar.Fit(false).w;
        auto wavePixels = [&] {
            return CaptureReferenceOrigin(bar);
        };
        check(L"Reference is wide and matches the44DIP dock thickness", width > 150 && width <= 164 && bar.Fit(false).h == 44 && bar.Corner() == 22);
        auto capture = [&](const wchar_t* name) {
            const float scale = bar.surface->Scale();
            const auto& box = bar.current;
            RECT clip{LONG((box.x - bar.host.x) * scale), LONG((box.y - bar.host.y) * scale),
                      LONG((box.x - bar.host.x + box.w) * scale), LONG((box.y - bar.host.y + box.h) * scale)};
            return SaveProbePart(bar.Handle(), clip, DataFolder() + L"\\" + name + L".png");
        };
        bar.media.title = L"풍요로운 밤";
        bar.Refresh();
        PumpReference(300);
        check(L"Short title keeps width and has no marquee timer", bar.Fit(false).w == width && !bar.capsuleTitle.Moving() && !bar.titleTimer);
        const auto cover = bar.media.cover;
        ExerciseRibbonFrames(paintCpuUs, paintWallUs, check, bar, width, wavePixels, capture);
        CheckHeadline(check, bar, cover, capture);
        // The cover changes just as the bar goes (a video going to the whole screen): nothing may go on running unseen.
        bar.Refresh();
        PumpReference(700);
        if (bar.media.cover) bar.media.cover.Reset();
        else bar.media.cover = MediaCard::Sample().cover;
        bar.Paint();
        const bool changing = bar.shown && bar.toneAt >= 0 && FrameClock::Instance().Running(&bar.waveFrames);
        bar.StopBarMotion();
        PumpReference(900);
        check(L"A bar hidden while its cover changes leaves no motion running", changing && !bar.shown && !FrameClock::Instance().Running(&bar.waveFrames));
        data::SetPreferenceNumber("NowBarStyle", 1);
    }
    return SetReferenceStyle(passed, paintCpuUs, paintWallUs, checks, check, original);
}
}  // namespace otb
