#include "MotionFilm.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#include "activity/Activities.h"
#include "activity/OrielActivities.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"
#include "gfx/Surface.h"
#include "launcher/Hud.h"
#include "system/MediaSession.h"
#include "ui/MediaCard.h"

namespace otb {
namespace {

void Pump(DWORD milliseconds) { RunMessagesFor(milliseconds); }

// A backdrop with soft colour and some hard edges, so blur, tint and shadows read as over a real desktop. The square in
// its corner flips with every action: the recording is aligned with the scene list by it.
class Backdrop {
public:
    Backdrop() {
        WNDCLASSW type{};
        type.lpfnWndProc = &Backdrop::Proc;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"OneTaskBar.Native.FilmBackdrop";
        RegisterClassW(&type);
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY), &info);
        area = info.rcMonitor;
        // One row short of the monitor: the shell would take it for a fullscreen app and the dock would hide.
        window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, type.lpszClassName, L"", WS_POPUP, area.left, area.top,
                                 area.right - area.left, area.bottom - area.top - 1, nullptr, nullptr, type.hInstance, this);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        // Over every other program (closing a panel gives the front back to one of them), under this app's own windows.
        std::vector<HWND> own;
        EnumWindows([](HWND each, LPARAM list) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(each, &process);
            if (process == GetCurrentProcessId() && IsWindowVisible(each) && (GetWindowLongW(each, GWL_EXSTYLE) & WS_EX_TOPMOST))
                reinterpret_cast<std::vector<HWND>*>(list)->push_back(each);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&own));
        constexpr UINT keep = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, keep | SWP_SHOWWINDOW);
        for (auto each = own.rbegin(); each != own.rend(); ++each) SetWindowPos(*each, HWND_TOPMOST, 0, 0, 0, 0, keep);
        UpdateWindow(window);
    }
    ~Backdrop() { DestroyWindow(window); }
    // Under the ordinary windows from now on (the settings window is one).
    void Lower() { SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
    void Flip() {
        lit = !lit;
        RECT mark{0, 0, 24, 24};
        InvalidateRect(window, &mark, FALSE);
        UpdateWindow(window);
    }

private:
    static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Backdrop*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_PAINT && self) {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(window, &paint);
            self->Draw(dc);
            EndPaint(window, &paint);
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }
    void Draw(HDC dc) {
        const int width = area.right - area.left, height = area.bottom - area.top;
        for (int y = 0; y < height; y += 4) {
            RECT row{0, y, width, y + 4};
            auto mix = [&](int from, int to) { return from + (to - from) * y / height; };
            HBRUSH brush = CreateSolidBrush(RGB(mix(88, 232), mix(138, 176), mix(196, 154)));
            FillRect(dc, &row, brush);
            DeleteObject(brush);
        }
        const COLORREF colours[] = {RGB(42, 92, 140), RGB(246, 226, 196), RGB(196, 92, 84), RGB(70, 132, 118)};
        for (int i = 0; i < 12; ++i) {
            HBRUSH brush = CreateSolidBrush(colours[i % 4]);
            const int size = height / 5, x = width * i / 12 + (i % 3) * 20, y = height * ((i * 5) % 9) / 10;
            HGDIOBJ old = SelectObject(dc, brush);
            HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN));
            Ellipse(dc, x, y, x + size, y + size);
            SelectObject(dc, pen);
            SelectObject(dc, old);
            DeleteObject(brush);
        }
        RECT mark{0, 0, 24, 24};
        FillRect(dc, &mark, HBRUSH(GetStockObject(lit ? WHITE_BRUSH : BLACK_BRUSH)));
    }
    HWND window = nullptr;
    RECT area{};
    bool lit = false;
};

// A cover with real detail (the flat sample hides how artwork scales and crops).
MediaSession::State FilmTrack() {
    auto track = MediaCard::Sample();
    track.title = L"Evening Lights";
    track.artist = L"One TaskBar";
    constexpr int side = 640;
    std::vector<BYTE> pixels(side * side * 4);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            BYTE* at = &pixels[(y * side + x) * 4];
            const int dx = x - 430, dy = y - 210, away = dx * dx + dy * dy;
            const bool sun = away < 110 * 110, hill = y > 430 + ((x / 4) * (x / 4) % 97) / 3, ring = !sun && away < 150 * 150;
            at[0] = BYTE(sun ? 120 : hill ? 70 : 190 - y / 6);
            at[1] = BYTE(sun ? 214 : hill ? 44 : ring ? 130 : 70 + y / 8);
            at[2] = BYTE(sun ? 255 : hill ? 38 : 90 + y / 4);
            at[3] = 255;
        }
    Com<IWICBitmap> cover;
    if (SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapFromMemory(side, side, GUID_WICPixelFormat32bppPBGRA, side * 4,
                                                                     UINT(pixels.size()), pixels.data(), cover.Put())))
        track.cover = cover.As<IWICBitmapSource>();
    return track;
}

class Film {
public:
    Film(const FilmCast& cast, bool crowd) : cast(cast), began(GetTickCount64()), crowd(crowd) {}
    // One action, then `settle` ms of it on the screen.
    void Act(const char* scene, DWORD settle, const std::function<void()>& run) {
        backdrop.Flip();
        LARGE_INTEGER rate, a, b;
        QueryPerformanceFrequency(&rate);
        const double at = double(GetTickCount64() - began);
        const int frames = FrameClock::Instance().Frames();
        const unsigned drawings = Surface::drawings, waves = MediaCard::wavesDrawn;
        const double asked = FrameClock::Milliseconds(), cycles = Megacycles();
        std::vector<FrameClock::Sample> samples;
        FrameClock::trace = &samples;
        QueryPerformanceCounter(&a);
        run();
        QueryPerformanceCounter(&b);
        Pump(settle);
        FrameClock::trace = nullptr;
        Json row = Json::Object();
        Measure(row, samples);
        // From the press to the first frame that moves after it: how long the app takes to answer.
        const double called = asked + double(b.QuadPart - a.QuadPart) * 1000 / double(rate.QuadPart);
        const auto answer = std::find_if(samples.begin(), samples.end(), [&](const auto& sample) { return sample.ended >= called; });
        row.Set("answerMs", Json::Of(answer == samples.end() ? called - asked : answer->ended - asked));
        row.Set("megacycles", Json::Of(Megacycles() - cycles));
        row.Set("lastedMs", Json::Of(FrameClock::Milliseconds() - asked));
        row.Set("drawings", Json::Of(double(Surface::drawings - drawings)));
        row.Set("cardWaves", Json::Of(double(MediaCard::wavesDrawn - waves)));
        row.Set("scene", Json::Of(std::wstring(scene, scene + strlen(scene))));
        row.Set("atMs", Json::Of(at));
        row.Set("callMs", Json::Of(double(b.QuadPart - a.QuadPart) * 1000 / double(rate.QuadPart)));
        row.Set("frames", Json::Of(double(FrameClock::Instance().Frames() - frames)));
        scenes.Push(std::move(row));
    }
    void Check(const char* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name, name + strlen(name))));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
        Log("motion-film", std::string(ok ? "PASS " : "FAIL ") + name);
    }
    bool Save() {
        Json report = Json::Object();
        report.Set("passed", Json::Of(passed));
        report.Set("checks", std::move(checks));
        report.Set("scenes", std::move(scenes));
        std::ofstream(std::filesystem::path(DataFolder()) / L"motion-scenes.json", std::ios::binary) << report.Serialize();
        return passed;
    }

    void StartOutput();
    void Launchers();
    void Quick();
    void Notices();
    void Player();
    void Settings();
    void Cold();
    void Rest();

private:
    static double Megacycles() {
        ULONG64 cycles = 0;
        QueryProcessCycleTime(GetCurrentProcess(), &cycles);
        return double(cycles) / 1e6;
    }
    // How evenly the frames came: `late` frames took over one and a half refreshes, `lostMs` is the time beyond one.
    static void Measure(Json& row, const std::vector<FrameClock::Sample>& samples) {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        const double refresh = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1
                                   ? 1000.0 / mode.dmDisplayFrequency : 1000.0 / 60;
        // A transition and the motion without an end (a playing wave) are counted apart: the call that opens a panel
        // while a wave runs would otherwise count as a late frame of the opening.
        struct Count {
            double moving = 0, late = 0, lost = 0, longest = 0;
        } own, endless;
        double work = 0, most = 0;
        for (const auto& sample : samples) {
            work += sample.work;
            most = std::max(most, sample.work);
            auto& count = sample.endless ? endless : own;
            ++count.moving;
            count.longest = std::max(count.longest, sample.interval);
            if (sample.interval <= refresh * 1.5) continue;
            ++count.late;
            count.lost += sample.interval - refresh;
        }
        row.Set("refreshMs", Json::Of(refresh));
        row.Set("endlessMoving", Json::Of(endless.moving));
        row.Set("endlessLate", Json::Of(endless.late));
        row.Set("endlessLostMs", Json::Of(endless.lost));
        row.Set("endlessLongestMs", Json::Of(endless.longest));
        // Written out for the worst scenes: when each late frame came and what it cost.
        Json slow = Json::Array();
        double at = 0;
        for (const auto& sample : samples) {
            at += sample.interval;
            if (sample.interval <= refresh * 1.5) continue;
            Json one = Json::Array();
            for (double value : {at, sample.interval, sample.work, sample.endless ? 1. : 0.}) one.Push(Json::Of(std::round(value * 10) / 10));
            slow.Push(std::move(one));
        }
        row.Set("slow", std::move(slow));
        row.Set("moving", Json::Of(own.moving));
        row.Set("late", Json::Of(own.late));
        row.Set("lostMs", Json::Of(own.lost));
        row.Set("longestMs", Json::Of(own.longest));
        row.Set("workMeanMs", Json::Of(samples.empty() ? 0 : work / double(samples.size())));
        row.Set("workMaxMs", Json::Of(most));
    }
    static RECT Box(HWND window) {
        RECT box{};
        GetWindowRect(window, &box);
        return box;
    }
    static void Escape(HWND window) { SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0); }
    const FilmCast& cast;
    Backdrop backdrop;
    ULONGLONG began;
    bool passed = true, crowd = false;
    Json scenes = Json::Array(), checks = Json::Array();
};

void Film::StartOutput() {
    auto& start = cast.start;
    auto& page = cast.detail;
    Act("start-open", 2200, [&] { start.Open(); });
    const RECT home = Box(start.Handle());
    Act("start-to-output", 1600, [&] { start.openOutput(); });
    const RECT output = Box(page.Handle());
    Check("output page replaces Start", page.OverStart() && !start.Visible() && !IsWindowVisible(start.Handle()));
    Check("output page keeps Start's top and bottom", std::abs(output.bottom - home.bottom) <= 2 && std::abs(output.top - home.top) <= 2);
    Check("output page stands inside Start's place", output.left >= home.left - 2 && output.right <= home.right + 2);
    Act("output-to-start", 1600, [&] { Escape(page.Handle()); });
    const RECT again = Box(start.Handle());
    Check("back brings Start to the same place", start.Visible() && !page.Visible() && EqualRect(&again, &home));
    Act("start-to-output-turned", 130, [&] { start.openOutput(); });
    Act("output-to-start-early", 1500, [&] { Escape(page.Handle()); });
    const RECT turned = Box(start.Handle());
    Check("turning back early still ends in Start", start.Visible() && !page.Visible() && EqualRect(&turned, &home));
    Act("start-to-output-close", 1200, [&] { start.openOutput(); });
    Act("output-close", 900, [&] { page.Close(); });
    Check("closing the output page leaves nothing open", !start.Visible() && !page.Visible() && !IsWindowVisible(page.Handle()));
    page.OpenPage(L"sound");
    Pump(700);
    Check("other openings of the page keep their own place", !page.OverStart() && Box(page.Handle()).right > output.right);
    page.HideNow();
    Pump(500);
}

// The first opening right after the program started, with nothing prepared.
void Film::Cold() {
    Act("cold-start-open", 1500, [&] { cast.start.Open(); });
    Act("cold-quick", 1500, [&] { cast.start.Close(); cast.quick.Open(); });
    cast.quick.Close();
    Pump(900);
}

// Panels left open while music plays: what they go on using.
void Film::Rest() {
    constexpr DWORD kSettle = 2500, kRest = 4000;
    auto rest = [&](const char* name, const std::function<void()>& open, const std::function<void()>& close) {
        open();
        Pump(kSettle);
        Act(name, kRest, [] {});
        close();
        Pump(900);
    };
    rest("rest-start", [&] { cast.start.Open(); }, [&] { cast.start.Close(); });
    rest("rest-quick", [&] { cast.quick.Open(); }, [&] { cast.quick.Close(); });
    rest("rest-notices", [&] { cast.notice.Open(); }, [&] { cast.notice.Close(); });
    rest("rest-nowbar", [&] { cast.nowBar.Open(); }, [&] { cast.nowBar.Fold(); });
    rest("rest-closed", [] {}, [] {});
}

void Film::Launchers() {
    auto& start = cast.start;
    auto& drawer = cast.drawer;
    auto& search = cast.search;
    Act("start-open-2", 1500, [&] { start.Open(); });
    Act("start-to-apps", 1500, [&] { drawer.OpenReplacing(start); });
    Act("apps-to-search", 1500, [&] { search.OpenWith(L"", &drawer); });
    Act("search-to-start", 1500, [&] { start.OpenReplacing(search); });
    Act("start-close", 900, [&] { start.Close(); });
    Act("apps-open", 1500, [&] { drawer.Open(); });
    Act("apps-close", 900, [&] { drawer.Close(); });
    Act("search-open", 1500, [&] { search.OpenWith(L""); });
    Act("search-close", 900, [&] { search.Close(); });
    Act("search-typed", 2200, [&] { search.OpenWith(L"set"); });
    Act("search-close-2", 900, [&] { search.Close(); });
}

void Film::Quick() {
    auto& quick = cast.quick;
    auto& page = cast.detail;
    Act("quick-open", 1700, [&] { quick.Open(); });
    Act("quick-expand", 1300, [&] { quick.ProbeExpand(); });
    Act("quick-fold", 1300, [&] { quick.ProbeExpand(); });
    Act("quick-to-sound", 1600, [&] { quick.showDetail(L"sound"); });
    Act("sound-to-apps", 1300, [&] { page.ShowApps(true); });
    Act("apps-to-sound", 1300, [&] { page.ShowApps(false); });
    Act("sound-to-quick", 1600, [&] { page.back(); });
    Act("quick-to-power", 1600, [&] { quick.showDetail(L"power"); });
    Act("power-to-quick", 1600, [&] { page.back(); });
    Act("quick-to-wifi", 1700, [&] { quick.showDetail(L"wifi"); });
    Act("wifi-to-quick", 1600, [&] { page.back(); });
    Act("quick-edit", 1300, [&] { quick.ProbeEdit(1); });
    quick.HideNow();
    Pump(400);
    Act("quick-open-2", 1500, [&] { quick.Open(); });
    Act("quick-to-notices", 1700, [&] { quick.openNotices(); });
    Act("notices-to-quick", 1700, [&] { cast.notice.openQuick(); });
    Act("quick-calendar", 1500, [&] { quick.openCalendar(quick.Handle()); });
    Act("calendar-close", 800, [&] { cast.calendar.Close(); });
    Act("quick-close", 900, [&] { quick.Close(); });
}

void Film::Notices() {
    auto& notice = cast.notice;
    if (!crowd) notice.ProbeSample(false);
    Act("notices-open", 1700, [&] { notice.Open(); });
    Act("notices-close", 900, [&] { notice.Close(); });
    NotificationFeed::Item note;
    note.id = 91;
    note.app = L"One TaskBar";
    note.appId = L"probe.film";
    note.title = L"알림 팝업";
    note.body = L"새 알림이 오른쪽 아래에 나타납니다.";
    Act("popup", 1500, [&] { cast.banners.Probe(note); });
    note.id = 92;
    note.appId = L"probe.film.second";
    note.app = L"두 번째 앱";
    Act("popup-second", 6500, [&] { cast.banners.Probe(note); });
    Hud hud;
    Act("hud", 500, [&] { hud.Show(false, 40, false); });
    Act("hud-step", 2300, [&] { hud.Show(false, 48, false); });
}

void Film::Player() {
    auto& bar = cast.nowBar;
    bar.ProbeShow(false);
    Pump(1200);
    Act("nowbar-expand", 1600, [&] { bar.Open(); });
    Act("nowbar-to-sound", 1600, [&] { bar.ProbeOutput(); });
    Act("sound-to-nowbar", 1600, [&] { cast.detail.Close(); });
    Act("nowbar-fold", 1400, [&] { bar.Fold(); });
}

void Film::Settings() {
    auto& settings = cast.settings;
    backdrop.Lower();
    Act("settings-open", 1500, [&] { settings.Open(); });
    for (int page = 1; page < std::min(6, settings.ProbePages()); ++page)
        Act(("settings-page-" + std::to_string(page)).c_str(), 900, [&] { settings.ProbeChoose(page); });
    Act("settings-close", 800, [&] { SendMessageW(settings.Handle(), WM_CLOSE, 0, 0); });
}

}  // namespace

void Crowd(NoticePanel& notice) {
    constexpr int kNotices = 60;  // more than the panel can show at once
    notice.ProbeSample(true, kNotices);
    activity::Probe(true);
    activity::oriel::Probe(true);
}

bool RunMotionFilm(const FilmCast& cast) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    LauncherPanel::KeepOnDeactivate(true);
    const auto track = FilmTrack();
    MediaSession::sample = &track;
    // The variable names the parts to run (each well under a minute): cold, start, launchers, quick, notices, player,
    // settings, rest. "crowd" adds live activities and many notifications to all of them.
    wchar_t parts[128] = L"";
    GetEnvironmentVariableW(L"ONETASKBAR_PROBE_MOTIONS", parts, 128);
    auto wanted = [&](const wchar_t* part) { return std::wstring(parts).find(part) != std::wstring::npos; };
    const bool crowd = wanted(L"crowd");
    if (crowd) Crowd(cast.notice);
    if (!wanted(L"cold")) Pump(6000);  // the icon prefetch and the hidden first drawings finish first
    bool passed = false;
    {
        Film film(cast, crowd);
        if (wanted(L"cold")) {
            film.Cold();
            Pump(6000);
        }
        Pump(1500);
        if (wanted(L"start")) film.StartOutput();
        if (wanted(L"launchers")) film.Launchers();
        if (wanted(L"quick")) film.Quick();
        if (wanted(L"notices")) film.Notices();
        if (wanted(L"player")) film.Player();
        if (wanted(L"rest")) film.Rest();
        if (wanted(L"settings")) film.Settings();
        passed = film.Save();
    }
    if (crowd) {
        activity::Probe(false);
        activity::oriel::Probe(false);
    }
    MediaSession::sample = nullptr;
    LauncherPanel::KeepOnDeactivate(false);
    Log("motion-film", passed ? "done PASS" : "done FAIL");
    return passed;
}

}  // namespace otb
