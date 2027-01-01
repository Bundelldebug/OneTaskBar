#include "dock/TrayPanel.h"
#include "PanelProbe.h"

#include "activity/Activities.h"
#include "activity/ClockFlight.h"
#include "launcher/ActivityChips.h"
#include "launcher/LaunchBloom.h"
#include <shellscalingapi.h>
#include "desktop/MediaFlight.h"
#include "ui/Style.h"
#include "launcher/BudsPopup.h"

#include "dock/TopBar.h"
#include "desktop/FullscreenMedia.h"
#include "island/Island.h"
#include "activity/OrielActivities.h"
#include "ui/MediaCard.h"

#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#include <wincodec.h>

#include <string>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"
#include "shell/DataStore.h"
#include "shell/StartData.h"
#include "dock/WindowPreview.h"
#include "launcher/Switcher.h"
#include "launcher/Overview.h"
#include "launcher/Hud.h"
#include "shell/AppWindows.h"
#include "ui/GlassMenu.h"
#include "dock/WindowDrop.h"
#include <dwmapi.h>
#include "dock/FullscreenBand.h"
#include "dock/DockDisplays.h"
#include "gfx/ProbeScreen.h"

namespace otb {

namespace {

// Runs the message loop (and the frame clock) for a while.
void Pump(DWORD milliseconds) {
    DWORD until = GetTickCount() + milliseconds;
    MSG message;
    while (GetTickCount() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            const ULONGLONG began = GetTickCount64();
            DispatchMessageW(&message);
            if (GetTickCount64() - began >= 200)
                Log("probe-stall", std::to_string(GetTickCount64() - began) + " ms in message " + std::to_string(message.message));
        }
        const ULONGLONG began = GetTickCount64();
        if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
        if (GetTickCount64() - began >= 200) Log("probe-stall", std::to_string(GetTickCount64() - began) + " ms in a frame");
        Sleep(4);
    }
}

// Settled pictures follow the panel's real finite opening clock. Intentional motion samples keep their fixed offsets.
void Settle(LauncherPanel& panel, const char* name, DWORD minimum = 900) {
    ULONGLONG begin = GetTickCount64();
    Pump(minimum);
    while (FrameClock::Instance().Running(&panel) && GetTickCount64() - begin < 6000)
        Pump(30);
    if (FrameClock::Instance().Running(&panel))
        Log("panel-probe", std::string("settle timeout: ") + name);
    else
        Log("panel-probe", std::string("settled ") + name + " " + std::to_string(GetTickCount64() - begin) + " ms");
    Pump(100);  // let the final composition reach the screen
}

// A flight plane is transparent around the sheet. Do not persist the user's desktop through those holes.
// Preserve only complete rows of the six *ordered* fixture colors, recreated on a neutral field.
bool KeepFixtureBands(HDC dc, HBITMAP bitmap, int w, int h) {
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    std::vector<DWORD> pixels(size_t(w) * h);
    if (GetDIBits(dc, bitmap, 0, h, pixels.data(), &info, DIB_RGB_COLORS) != h) return false;
    constexpr DWORD colors[] = {0xEB5757, 0xF2994A, 0xF2C94C, 0x219653, 0x2F80ED, 0x9B51E0};
    for (int y = 0; y < h; ++y) {
        auto* row = pixels.data() + size_t(y) * w;
        int stage = -1, gap = 0;
        int left[6]{}, right[6]{};
        for (int x = 0; x < w; ++x) {
            const auto p = row[x] & 0xFFFFFF;
            auto closeColor = [p](DWORD c) {
                return std::abs(int(p >> 16) - int(c >> 16)) <= 12 &&
                       std::abs(int((p >> 8) & 255) - int((c >> 8) & 255)) <= 12 &&
                       std::abs(int(p & 255) - int(c & 255)) <= 12;
            };
            if (stage >= 0 && closeColor(colors[stage])) {
                right[stage] = x + 1;
                gap = 0;
            } else if (stage < 5 && closeColor(colors[stage + 1])) {
                ++stage;
                left[stage] = x;
                right[stage] = x + 1;
                gap = 0;
            } else if (++gap > 8) {
                if (stage == 5) break;
                stage = -1;
            }
        }
        std::fill(row, row + w, 0x171A21);
        if (stage == 5) for (int i = 0; i < 6; ++i) std::fill(row + left[i], row + right[i], colors[i]);
    }
    return SetDIBits(dc, bitmap, 0, h, pixels.data(), &info, DIB_RGB_COLORS) == h;
}
static bool EncodeScreenCapture(const std::wstring& path, auto& before, const DWORD& gdiBefore, HBITMAP& bitmap) {
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmap> source;
    Com<IWICStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    bool saved = SUCCEEDED(wic->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapIgnoreAlpha, source.Put())) &&
                 SUCCEEDED(wic->CreateStream(stream.Put())) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                 SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) &&
                 SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(frame.Put(), nullptr)) &&
                 SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
                 SUCCEEDED(encoder->Commit());
    const bool deleted = DeleteObject(bitmap) != FALSE;
    frame.Reset();
    encoder.Reset();
    stream.Reset();
    source.Reset();
    const bool retried = !deleted && DeleteObject(bitmap) != FALSE;
    PROCESS_MEMORY_COUNTERS_EX after{sizeof(after)};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&after), sizeof(after));
    Log("probe-capture", "bitmap=" + std::to_string(deleted) + " retry=" + std::to_string(retried) +
        " gdi=" + std::to_string(gdiBefore) + "/" + std::to_string(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS)) +
        " privateMiB=" + std::to_string(before.PrivateUsage / 1048576) + "/" + std::to_string(after.PrivateUsage / 1048576));
    if (!deleted && !retried)
        return false;
    return saved;
}

// The primary screen as a PNG, for looking at the panels afterwards.
bool SaveScreen(const std::wstring& path, const RECT* area = nullptr, bool fixtureBands = false) {
    // A performance workload exercises the same panels without retaining screen-capture allocations.
    // Keep its scene ledger separate from real PNGs so it cannot satisfy visual coverage checks.
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_NO_CAPTURE", nullptr, 0)) {
        auto name = path.substr(path.find_last_of(L"\\/") + 1);
        Log("probe-scene", std::string(name.begin(), name.end()));
        return true;
    }
    PROCESS_MEMORY_COUNTERS_EX before{sizeof(before)};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&before), sizeof(before));
    const DWORD gdiBefore = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    RECT region = area ? *area : RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    int width = region.right - region.left, height = region.bottom - region.top;
    if (width <= 0 || height <= 0)
        return false;
    // Present the last committed composition before copying it; no message/frame pumping changes an intentional motion sample.
    DwmFlush();
    HDC screen = probe_screen::Open();
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ old = SelectObject(memory, bitmap);
    BitBlt(memory, 0, 0, width, height, screen, region.left, region.top, SRCCOPY | CAPTUREBLT);
    SelectObject(memory, old);
    const bool prepared = !fixtureBands || KeepFixtureBands(memory, bitmap, width, height);
    DeleteDC(memory);
    probe_screen::Close(screen);
    if (!prepared) {
        DeleteObject(bitmap);
        return false;
    }
    return EncodeScreenCapture(path, before, gdiBefore, bitmap);
}

// Saves the screen while a modal glass menu is open, then dismisses it.
void ShootMenu(const std::wstring& path, const std::function<void()>& open) {
    static std::wstring shot;
    shot = path;
    UINT_PTR timer = SetTimer(nullptr, 0, 700, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        SaveScreen(shot);
        glass_menu::Cancel();
    });
    open();
    KillTimer(nullptr, timer);
}

// The folder heading and the tile menus of Start and all apps. Only on a copy of the data (ONETASKBAR_DATA_FOLDER), where
// a folder is made of the first two pins first so that there is one to show.
template <class Panel>
void ProbeFolders(Panel& panel, const std::wstring& base) {
    panel.Open();
    Pump(700);
    ShootMenu(base + L"-tile-menu.png", [&] { panel.ProbeMenu(0); });
    Pump(200);
    if (panel.ProbeFolder(false)) {
        Pump(500);
        SaveScreen(base + L"-folder.png");
        ShootMenu(base + L"-folder-app-menu.png", [&] { panel.ProbeMenu(0); });
        Pump(200);
        panel.ProbeFolder(true);
        Pump(300);
        SaveScreen(base + L"-folder-edit.png");
    }
    panel.HideNow();
    Pump(300);
}

// A tile held over its neighbour (reorder) and over the middle of another (into a folder), without input.
template <class Panel>
void ProbeDragged(Panel& panel, const std::wstring& base) {
    panel.Open();
    Pump(900);
    panel.ProbeDrag(0, 2, false);
    Pump(400);
    SaveScreen(base + L"-drag.png");
    panel.ProbeDragEnd();
    Pump(400);
    panel.ProbeDrag(1, 3, true);
    Pump(400);
    SaveScreen(base + L"-drag-folder.png");
    panel.ProbeDragEnd();
    panel.HideNow();
    Pump(300);
}

}  // namespace

bool SaveProbeScreen(const std::wstring& path) { return SaveScreen(path); }

bool SaveProbeWindow(HWND window, const std::wstring& path) {
    RECT box{};
    return GetWindowRect(window, &box) && SaveScreen(path, &box);
}

bool SaveProbePart(HWND window, RECT client, const std::wstring& path) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    RECT bounds{}, clipped{};
    if (process != GetCurrentProcessId() || !GetClientRect(window, &bounds) || !IntersectRect(&clipped, &bounds, &client)) return false;
    POINT origin{clipped.left, clipped.top};
    if (!ClientToScreen(window, &origin)) return false;
    RECT screen{origin.x, origin.y, origin.x + clipped.right - clipped.left, origin.y + clipped.bottom - clipped.top};
    return SaveScreen(path, &screen);
}

void RunBudsProbe(BudsPopup& card) {
    card.Probe();
    Pump(2600);
    SaveScreen(DataFolder() + L"\\native-buds.png");
}

void RunTopProbe(TopBar& top) {
    std::wstring folder = DataFolder();
    LauncherPanel::KeepOnDeactivate(true);
    Pump(2500);
    SaveScreen(folder + L"/native-panel-top.png");
    top.ProbeMedia();
    Pump(1200);
    SaveScreen(folder + L"/native-panel-top-media.png");
    top.CloseMedia();
    if (top.openQuick) {
        top.openQuick();
        Pump(1500);
        SaveScreen(folder + L"/native-panel-top-quick.png");
        top.openQuick();
        Pump(600);
    }
    if (top.openCalendar) {
        top.openCalendar();
        Pump(1200);
        SaveScreen(folder + L"/native-panel-top-calendar.png");
        top.openCalendar();
        Pump(600);
    }
    if (top.openNotices) {
        top.openNotices();
        Pump(1500);
        SaveScreen(folder + L"/native-panel-top-notices.png");
        top.openNotices();
        Pump(600);
    }
    Log("panel-probe", "top bar done");
}

void RunDropTest() {
    auto pins = LoadDockPins();
    Pin pin = pins.empty() ? Pin{L"test", L"시험 앱", L"", L"", L""} : pins.front();
    HWND own = CreateWindowExW(0, L"Static", L"One TaskBar drop test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 300, 200, 700, 500,
                               nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    LONG middle = (info.rcWork.top + info.rcWork.bottom) / 2;
    WindowDropPreview preview;
    auto popup = WindowDropPlan::At(POINT{(info.rcWork.left + info.rcWork.right) / 2, middle}, WindowDropPlan::None);
    preview.Update(popup, pin);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-drop-popup.png");
    auto left = WindowDropPlan::At(POINT{info.rcWork.left + 20, middle}, popup.kind);
    preview.Update(left, pin);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-drop-left.png");
    preview.Hide();
    bool arrangeable = CanArrangeWindow(own);
    ArrangeWindowTo(own, left.bounds);
    Pump(900);
    RECT frame{};
    DwmGetWindowAttribute(own, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame));
    auto text = [](const RECT& r) {
        return std::to_string(r.left) + "," + std::to_string(r.top) + "," + std::to_string(r.right) + "," + std::to_string(r.bottom);
    };
    Log("drop-test", "popup " + text(popup.bounds) + " left " + text(left.bounds) + " placed frame " + text(frame) +
                         (arrangeable ? "" : " (not arrangeable)"));
    DestroyWindow(own);
}

static bool SaveFlightBands(HWND plane, const std::wstring& path) {
    RECT box{};
    return GetWindowRect(plane, &box) && SaveScreen(path, &box, true);
}

struct FlightChecks {
    static void DrawFlightFixture(auto& kind) {
        kind.lpfnWndProc = [](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
            if (message != WM_PAINT) return DefWindowProcW(window, message, w, l);
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT all{};
            GetClientRect(window, &all);
            // Bands of colour, so the shape and tilt of the flying picture can be read from a recording.
            const COLORREF colors[] = {RGB(235, 87, 87), RGB(242, 153, 74), RGB(242, 201, 76), RGB(33, 150, 83), RGB(47, 128, 237), RGB(155, 81, 224)};
            for (int i = 0; i < 6; ++i) {
                RECT band{all.right * i / 6, 0, all.right * (i + 1) / 6, all.bottom};
                HBRUSH brush = CreateSolidBrush(colors[i]);
                FillRect(dc, &band, brush);
                DeleteObject(brush);
            }
            EndPaint(window, &paint);
            return 0;
        };
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.lpszClassName = L"OneTaskBarFlightTest";
        RegisterClassW(&kind);
        activity::Probe(false); // Isolate live sources before a view can start their worker.
        style::Reload();
    }

    static void CheckFlightTarget(NowBar& bar, HWND& own, int& bumps, auto& flightIsland, auto& flightChips, bool& passed,
        auto& flight, int& round, bool& watched) {
        Pump(600);
        ShowWindow(own, SW_MINIMIZE);
        Pump(60);
        bool left = flight.Flying();
        if (flight.plane)
            passed = SaveFlightBands(flight.plane->Handle(), DataFolder() + L"\\flight-" + std::to_wstring(round) + L"-fold.png") && passed;
        Pump(1500);
        bool landed = !flight.Flying();
        // As a press on the cover does it: the open player starts folding and the window is asked back at once.
        if (!flightIsland) {
            bar.ProbeShow(true);
            Pump(900);
            bar.ProbeShow(false);
        }
        // The flight restores the window itself once its picture has arrived.
        RECT target{};
        if (flightIsland) {
            // A real audio event must not replace the media target selected by an owned fixture.
            SendMessageW(flightIsland->Handle(), AudioWatcher::kVolumeMessage, 42, FALSE);
            Pump(40);
        }
        bool targetReady = !flightIsland || flightIsland->FlightTarget(MonitorFromWindow(own, MONITOR_DEFAULTTONEAREST), target);
        Log("flight-test", "restore preconditions held=" + std::to_string(flight.Holds(own)) +
            " iconic=" + std::to_string(IsIconic(own) != FALSE) + " target=" + std::to_string(targetReady));
        if (flightIsland)
            passed = targetReady && SaveScreen(DataFolder() + L"\\flight-island-target.png", &target) && passed;
        bool back = flight.PrepareRestore(own) && flight.Flying() && IsIconic(own);
        Pump(60);
        if (back && flight.plane)
            passed = SaveFlightBands(flight.plane->Handle(), DataFolder() + L"\\flight-" + std::to_wstring(round) + L"-restore.png") && passed;
        Pump(1740);
        bool done = !flight.Flying() && !IsIconic(own);
        Log("flight-test", std::string("watched ") + (watched ? "1" : "0") + " minimise " + (left ? "1" : "0") + (landed ? "1" : "0") +
                               " restore " + (back ? "1" : "0") + (done ? "1" : "0") + " bumps " + std::to_string(bumps) +
                               (flightChips ? " target Clock chip" : flightIsland ? " target island" : " target Now Bar"));
        passed = passed && watched && left && landed && back && done;
    }

    // The picture of a folded window is for the flight back only: opened by another way it is let go.
    static void CheckFlightPicture(const HWND& own, auto& flight, bool& passed) {
        flight.Watch(own);
        Pump(300);
        ShowWindow(own, SW_MINIMIZE);
        Pump(1500);
        flight.Refresh();
        const bool kept = IsIconic(own) && !flight.Flying() && !flight.pictures[0].pixels.empty();
        ShowWindow(own, SW_RESTORE);
        Pump(300);
        flight.Observe(own);
        const bool gone = !IsIconic(own) && std::all_of(std::begin(flight.pictures), std::end(flight.pictures), [](const auto& each) { return each.pixels.empty(); });
        ShowWindow(own, SW_MINIMIZE);
        Pump(1500);
        const bool again = flight.PrepareRestore(own);
        Pump(1800);
        Log("flight-test", std::string("picture while folded ") + (kept ? "kept" : "MISSING") + ", opened another way " + (gone ? "let go" : "STILL HELD") + ", next flight back " + (again && !IsIconic(own) ? "PASS" : "FAIL"));
        passed = passed && kept && gone && again && !IsIconic(own);
    }

    static void CheckFlightCorners(NowBar& bar, HWND& own, int& bumps, bool& enabled, auto& flightIsland, auto& flightChips,
        int& sourceTargets, auto& hooks, bool& passed) {
        auto previousFlight = std::make_unique<MediaFlight>(std::move(hooks));
        auto& flight = *previousFlight;
        for (int round = 0; round < 3; ++round) {
            if (round == 1) {
                flightIsland = std::make_unique<Island>();
                flightIsland->ProbeMedia(MediaCard::Sample(), true);
                Pump(900);
            }
            if (round == 2) {
                flightIsland.reset();
                activity::Probe(true);
                flightChips = std::make_unique<ActivityChips>([] { return ActivityChips::Place{true, false, 0, 0, 700, 900}; }, [] {
                    return MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
                });
                Pump(500);
            }
            bool watched = flight.Watch(own);
            CheckFlightTarget(bar, own, bumps, flightIsland, flightChips, passed, flight, round, watched);
            if (round == 0) CheckFlightPicture(own, flight, passed);
        }
        passed = passed && sourceTargets >= 6;
        enabled = false;
        flight.Refresh();
        ShowWindow(own, SW_MINIMIZE);
        Pump(180);
        bool disabled = !flight.Flying() && !flight.PrepareRestore(own);
        ShowWindow(own, SW_RESTORE);
        Log("flight-test", disabled ? "disabled PASS" : "disabled FAIL");
        passed = disabled && passed;
        previousFlight.reset(); // WinEvent hooks must never overlap the next probe.
        flightChips.reset();
        activity::Probe(false);
    }

    static void CheckSourceRemoval(HWND& own, bool& passed, auto& item, bool& available, bool& motion, auto& keyed,
        auto& checkpoint, const HMONITOR& mon, RECT& origin, HWND& recipient, auto& keyedFlight) {
        // Deliver an activity-change event while already foreground, without switching apps.
        available = false;
        SendMessageW(keyedFlight.messages, activity::kChangedMessage, 0, 0);
        checkpoint("source removal disarms", !keyedFlight.Holds(own));
        available = true;
        SendMessageW(keyedFlight.messages, activity::kChangedMessage, 0, 0);
        Log("flight-test", "owned preconditions actual foreground=" + std::to_string(GetForegroundWindow() == own) +
            " held=" + std::to_string(keyedFlight.Holds(own)) + " iconic=" + std::to_string(IsIconic(own) != FALSE));
        checkpoint("activity arrival only arms, never moves window", keyedFlight.Holds(own) && !IsIconic(own) && !keyedFlight.Flying());
        ShowWindow(own, SW_MINIMIZE);
        Pump(65);
        checkpoint("owned source folds", keyedFlight.Flying() && IsIconic(own));
        Pump(125); // middle of the visible contraction, not its initial still frame
        if (keyedFlight.plane) passed = SaveFlightBands(keyedFlight.plane->Handle(), DataFolder() + L"\\flight-owned-fold.png") && passed;
        Pump(1200);
        checkpoint("source survives periodic card refresh", keyedFlight.Holds(own) && keyed(item.key, mon, origin, recipient));
        activity::OpenItem(item);
        checkpoint("explicit card activation unfolds", keyedFlight.Flying() && IsIconic(own));
        Pump(190);
        if (keyedFlight.plane) passed = SaveFlightBands(keyedFlight.plane->Handle(), DataFolder() + L"\\flight-owned-restore.png") && passed;
        Pump(1500);
        checkpoint("restore settled", !keyedFlight.Flying() && !IsIconic(own));
        motion = false;
        keyedFlight.Refresh();
        ShowWindow(own, SW_MINIMIZE);
        Pump(160);
        activity::OpenItem(item);
        Pump(450);
        checkpoint("reduced motion uses normal activation", !keyedFlight.Flying() && !IsIconic(own));
        activity::openSourceWindow = nullptr;
        restoringWindow = nullptr;
    }

    static bool CheckKeyedRoutes(HWND& own, auto& flightIsland, bool& passed, const AppWindow& identity, auto& item,
        HWND& sibling, bool& motion, bool& available, auto& keyed, auto& routes, auto& checkpoint) {
        const auto mon = MonitorFromWindow(own, MONITOR_DEFAULTTONEAREST);
        RECT origin{};
        HWND recipient = nullptr;
        checkpoint("keyed identity", identity.handle == own && routes.media(own) && !routes.media(sibling));
        checkpoint("source keyed island, not wrong key", routes.targetForWindow(own, mon, origin, recipient) &&
                   recipient == flightIsland->Handle() && !keyed(L"fixture:other-card", mon, origin, recipient));
        ++item.sourceStarted;
        routes.activityChanged();
        checkpoint("stale birth rejected", !routes.media(own) && !routes.targetForWindow(own, mon, origin, recipient));
        --item.sourceStarted;
        const auto path = item.launchTarget;
        item.launchTarget = L"wrong.exe";
        routes.activityChanged();
        checkpoint("wrong process path rejected", !routes.media(own));
        item.launchTarget = path;
        const auto stamp = item.sourceStarted;
        item.sourceStarted = 0;
        routes.activityChanged();
        checkpoint("aggregate evidence rejected", !routes.media(own));
        item.sourceStarted = stamp;
        {
            MediaFlight keyedFlight(std::move(routes));
            restoringWindow = [&](HWND window) { return keyedFlight.PrepareRestore(window); };
            auto clicked = [&](const activity::Item& row) {
                return clock_flight::OpenBound(row, keyed, motion, [&](HWND w, const RECT& r, HWND owner) {
                    return keyedFlight.PrepareRestoreFrom(w, r, owner);
                });
            };
            activity::openSourceWindow = clicked;
            keyedFlight.probeForeground = own;
            keyedFlight.Refresh();
            CheckSourceRemoval(own, passed, item, available, motion, keyed, checkpoint, mon, origin, recipient, keyedFlight);
        }
        DestroyWindow(sibling);
        DestroyWindow(own);
        return passed;
    }

    static void PlaceFlightChips(NowBar& bar, const HWND& own, int& bumps, auto& flightIsland, auto& flightChips,
        int& sourceTargets, auto& hooks) {
        hooks.media = [own](HWND window) { return window == own; };
        hooks.target = [&bar, &flightIsland](HMONITOR on, RECT& rect, HWND& owner) {
            if (flightIsland) {
                owner = flightIsland->Handle();
                return flightIsland->FlightTarget(on, rect);
            }
            owner = bar.Handle();
            return bar.FlightTarget(on, rect);
        };
        hooks.targetForWindow = [target = hooks.target, &flightChips, &sourceTargets, own](HWND source, HMONITOR on, RECT& rect, HWND& owner) {
            ++sourceTargets;
            if (source != own) return false;
            if (flightChips) {
                owner = flightChips->Handle();
                return flightChips->FlightTarget(on, rect);
            }
            return target(on, rect, owner);
        };
        hooks.receive = [&bar, &bumps, &flightChips](double progress, POINT from) {
            if (progress >= 0) ++bumps;
            if (flightChips) flightChips->FlightBump(progress);
            else bar.FlightBump(progress, from);
        };
    }

    static void ConfigureFlightIsland(auto& flightIsland, auto& item) {
        flightIsland = std::make_unique<Island>();
        flightIsland->ProbeMedia(MediaCard::Sample(), true);
        flightIsland->activities = {item};
        flightIsland->preferred = Island::ItemSource(item);
        flightIsland->Present(flightIsland->Resting(), 0);
        flightIsland->Rearrange();
        Pump(450);
    }

    static void MakeFlightActivity(HWND& own, const AppWindow& identity, auto& item) {
        item.kind = activity::Kind::OpenCode;
        item.key = L"fixture:owning-window";
        item.title = L"OpenCode";
        item.sourceWindow = own;
        item.launchTarget = identity.executable;
        item.sourceStarted = identity.started;
    }

    static void BuildFlightRoutes(auto& item, bool& available, auto& none, auto& selected, auto& keyed, auto& routes) {
        routes.media = [](HWND) { return false; };
        routes.target = [](HMONITOR, RECT&, HWND&) { return false; };
        clock_flight::Extend(routes, none, selected, keyed, [] { return false; }, [&] {
            return available ? std::vector<activity::Item>{item} : std::vector<activity::Item>{};
        });
    }
};

static bool ExerciseWindowFlights(auto& kind, NowBar& bar) {
    bar.ProbeShow(false);
    HWND own = CreateWindowExW(WS_EX_TOPMOST, kind.lpszClassName, L"One TaskBar flight test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 500, 120, 1100, 760,
                               nullptr, nullptr, kind.hInstance, nullptr);
    SetForegroundWindow(own);
    Pump(1500);
    int bumps = 0;
    bool enabled = true;
    std::unique_ptr<Island> flightIsland;
    std::unique_ptr<ActivityChips> flightChips;
    int sourceTargets = 0;
    MediaFlight::Hooks hooks;
    hooks.enabled = [&enabled] { return enabled; };
    FlightChecks::PlaceFlightChips(bar, own, bumps, flightIsland, flightChips, sourceTargets, hooks);
    bool passed = true;
    FlightChecks::CheckFlightCorners(bar, own, bumps, enabled, flightIsland, flightChips, sourceTargets, hooks, passed);
    // All windows and the synthetic activity belong to this isolated probe. No real app is minimized, restored or launched.
    const auto identity = WindowIdentity(own);
    activity::Item item;
    FlightChecks::MakeFlightActivity(own, identity, item);
    HWND sibling = CreateWindowExW(WS_EX_TOOLWINDOW, kind.lpszClassName, L"Unrelated sibling", WS_OVERLAPPEDWINDOW,
                                   0, 0, 200, 200, nullptr, nullptr, kind.hInstance, nullptr);
    FlightChecks::ConfigureFlightIsland(flightIsland, item);
    bool available = true, motion = true;
    auto none = [] { return std::vector<ActivityChips*>{}; };
    auto selected = [&] { return flightIsland.get(); };
    auto keyed = clock_flight::Targets(none, selected, {});
    MediaFlight::Hooks routes;
    routes.enabled = [&] { return motion; };
    FlightChecks::BuildFlightRoutes(item, available, none, selected, keyed, routes);
    auto checkpoint = [&](const char* name, bool value) {
        passed = passed && value;
        Log("flight-test", std::string(name) + (value ? " PASS" : " FAIL"));
    };
    routes.activityChanged();
    return FlightChecks::CheckKeyedRoutes(own, flightIsland, passed, identity, item, sibling, motion, available, keyed, routes, checkpoint);
}

bool RunFlightTest() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    WNDCLASSW kind{};
    FlightChecks::DrawFlightFixture(kind);
    NowBar bar([] { return 700.f; }, [] {
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
        UINT x = 96, y = 96;
        GetDpiForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), MDT_EFFECTIVE_DPI, &x, &y);
        return (info.rcMonitor.bottom - info.rcMonitor.top) * 96.f / y - 56;
    });
    return ExerciseWindowFlights(kind, bar);
}

void RunNowBarInkTest() {
    style::Reload();
    for (int round = 1; round <= 2; ++round) {
        NowBar bar([] { return 700.f; }, [] {
            HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(monitor, &info);
            UINT x = 96, y = 96;
            GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
            return (info.rcMonitor.bottom - info.rcMonitor.top) * 96.f / y - 56;
        });
        bar.ProbeShow(false, round == 1);
        Pump(1400);
        SaveScreen(DataFolder() + L"\\native-panel-nowbar-ink-" + std::to_wstring(round) + L".png");
    }
}

void RunBandTest() {
    WNDCLASSW browser{};
    browser.lpfnWndProc = DefWindowProcW;
    browser.hInstance = GetModuleHandleW(nullptr);
    browser.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    browser.lpszClassName = L"Chrome_WidgetWin_OneTaskBarTest";
    RegisterClassW(&browser);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    HWND own = CreateWindowExW(0, browser.lpszClassName, L"One TaskBar band test", WS_POPUP | WS_VISIBLE, info.rcMonitor.left, info.rcMonitor.top,
                               info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top, nullptr, nullptr, browser.hInstance,
                               nullptr);
    HWND plain = CreateWindowExW(0, L"Static", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, browser.hInstance, nullptr);
    Log("band-test", std::string("browser ") + (FullscreenBand::Friendly(own) ? "yes" : "no") + ", plain " + (FullscreenBand::Friendly(plain) ? "yes" : "no"));
    {
        TopBar top(false);
        FullscreenBand band;
        band.reveal = [&top](bool shown) {
            top.OnBlack(true);
            top.Conceal(!shown);
            if (shown) top.Raise();
        };
        Pump(600);
        band.Show(own, 26, true);
        Pump(900);
        SaveScreen(DataFolder() + L"\\native-panel-band.png");
        band.Hide();
    }
    DestroyWindow(plain);
    DestroyWindow(own);
}

namespace {
// With a long sample title (ONETASKBAR_PROBE_LONG) the island stays until the title has run, for a second picture.
void PumpLongTitle(const wchar_t* name) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_PROBE_LONG", nullptr, 0)) return;
    Pump(2200);
    SaveScreen(DataFolder() + name);
}
}  // namespace

static void ExerciseIslandActivities(Island& island) {
    // Activities of its own only on a test data folder (it closes them again).
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return;
    activity::Probe(true);
    activity::oriel::Probe(true);
    Pump(1200);
    SaveScreen(DataFolder() + L"\\native-panel-island-timer.png");
    island.SetExpanded(true);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-timercard.png");
    island.SetExpanded(false);
    Pump(900);
    // The pill changes activity (the sliver of the squircle island, a circle of the other).
    island.ProbeSwitch(1);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-switched.png");
    island.ProbeSwitch(1);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-switched2.png");
    activity::Probe(false);
    activity::oriel::Probe(false);
    Pump(600);
    activity::Shutdown();
}

void RunIslandTest() {
    Island island;
    Pump(900);
    // Oriel's pill at rest: the date and the time.
    SaveScreen(DataFolder() + L"\\native-panel-island-idle.png");
    island.ProbeDashboard(true);
    Pump(1100);
    SaveScreen(DataFolder() + L"\\native-panel-island-dashboard.png");
    island.ProbeDashboard(false);
    Pump(800);
    island.ProbeMedia(MediaCard::Sample());
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-media.png");
    PumpLongTitle(L"\\native-panel-island-media-run.png");
    island.ShowCharge(77);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-charge.png");
    island.ShowVolume(42, false);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-volume.png");
    // Low levels keep shrinking the bar.
    for (int level : {12, 6, 2}) {
        island.ShowVolume(level, false);
        Pump(700);
        SaveScreen(DataFolder() + L"\\native-panel-island-volume-" + std::to_wstring(level) + L".png");
    }
    island.ShowBrightness(80);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-brightness.png");
    Pump(1500);
    island.SetExpanded(true);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-island-card.png");
    PumpLongTitle(L"\\native-panel-island-card-run.png");
    island.SetExpanded(false);
    Pump(900);
    return ExerciseIslandActivities(island);
}

static void ExerciseLaunchAnimation(Pin& pin, RECT& icon, const HWND& own, auto& bloom) {
    // The same for a minimised window brought back.
    ShowWindow(own, SW_SHOWMINNOACTIVE);
    Pump(900);
    bloom.Open(pin, icon, own, [own] { ShowWindow(own, SW_SHOWNOACTIVATE); });
    Pump(1800);
    // A maximized window coming back: its sheet is as large as the work area.
    ShowWindow(own, SW_SHOWMAXIMIZED);
    Pump(600);
    ShowWindow(own, SW_SHOWMINNOACTIVE);
    Pump(900);
    Log("launch-test", "maximized restore");
    bloom.Open(pin, icon, own, [own] { ShowWindow(own, SW_RESTORE); });
    Pump(1800);
    // A window only behind another one (a cover pressed for an app that is open): its sheet goes to where it is.
    HWND front = CreateWindowExW(0, L"Static", L"One TaskBar launch test cover", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 150, 1700, 1100, nullptr,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
    Pump(700);
    Log("launch-test", "behind");
    bloom.Open(pin, icon, own, [own] { SetWindowPos(own, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); });
    Pump(1800);
    DestroyWindow(front);
    Log("launch-test", "done");
}

void RunLaunchTest() {
    style::Reload();
    auto pins = LoadDockPins();
    Pin pin = pins.empty() ? Pin{L"test", L"시험 앱", L"", L"", L""} : pins.front();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    LONG cx = (info.rcMonitor.left + info.rcMonitor.right) / 2, bottom = info.rcMonitor.bottom - 40;
    RECT icon{cx - 22, bottom - 44, cx + 22, bottom};
    HWND own = CreateWindowExW(0, L"Static", L"One TaskBar launch test", WS_OVERLAPPEDWINDOW, 300, 220, 1300, 900, nullptr, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    // An appbar of the test's own hears what the dock would: a window that covers the monitor makes the dock hide.
    WNDCLASSW type{};
    type.lpfnWndProc = [](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
        if (message == WM_APP + 9 && w == ABN_FULLSCREENAPP) Log("launch-test", l ? "fullscreen reported" : "fullscreen over");
        return DefWindowProcW(window, message, w, l);
    };
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.LaunchTestBar";
    RegisterClassW(&type);
    HWND listener = CreateWindowExW(0, type.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
    APPBARDATA bar{sizeof(bar)};
    bar.hWnd = listener;
    bar.uCallbackMessage = WM_APP + 9;
    SHAppBarMessage(ABM_NEW, &bar);
    LaunchBloom bloom;
    Pump(800);
    Log("launch-test", std::string("shown ") + (bloom.Open(pin, icon, nullptr, nullptr) ? "yes" : "no"));
    bloom.Expect(own);
    Pump(1200);
    ShowWindow(own, SW_SHOWNOACTIVATE);
    SetWindowPos(own, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Pump(1500);
    ExerciseLaunchAnimation(pin, icon, own, bloom);
    SHAppBarMessage(ABM_REMOVE, &bar);
    DestroyWindow(listener);
    DestroyWindow(own);
}

static void ExerciseLiveChips(auto& recordings, NowBar& bar, auto& chips) {
    // Oriel's code card: the digits in boxes, then green one after another once copied (no clipboard use).
    if (int code = chips.ProbeFind(activity::Kind::LoginCode); code >= 0) {
        chips.ProbeOpenWith([](const activity::Item&) { activity::oriel::ProbeCopied(); });
        chips.ProbeOpen(code);
        Pump(900);
        SaveScreen(DataFolder() + L"\\native-panel-chips-code.png");
        chips.ProbeCopy();
        Pump(140);
        SaveScreen(DataFolder() + L"\\native-panel-chips-code-copying.png");
        Pump(600);
        SaveScreen(DataFolder() + L"\\native-panel-chips-code-copied.png");
        Pump(900);
        chips.ProbeOpenWith(nullptr);
        activity::oriel::Probe(true);
        Pump(400);
    }
    // A file held open for writing in the test recordings folder is a screen recording.
    HANDLE recording = INVALID_HANDLE_VALUE;
    std::wstring file;
    if (GetEnvironmentVariableW(L"ONETASKBAR_RECORDINGS_FOLDER", recordings, MAX_PATH)) {
        file = std::wstring(recordings) + L"\\chips-test.mp4";
        recording = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    bar.ProbeShow(false);
    Pump(4000);
    Log("chips-test", "activities=" + std::to_string(activity::List().size()));
    SaveScreen(DataFolder() + L"\\native-panel-chips-media.png");
    chips.ProbeOpen(0);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-chips-media-card.png");
    chips.Fold();
    if (recording != INVALID_HANDLE_VALUE) {
        CloseHandle(recording);
        DeleteFileW(file.c_str());
    }
    activity::Probe(false);
}

static ActivityChips::Place DescribeChipRow(NowBar& bar) {
    NowBar::Line line = bar.DockLine();
    ActivityChips::Place at;
    at.shown = line.shown;
    at.media = line.media;
    at.mediaRight = line.right;
    at.mediaBottom = line.bottom;
    at.top = line.top;
    at.gap = line.gap;
    return at;
}

void RunChipsTest() {
    wchar_t recordings[MAX_PATH] = {};
    // Only on a test data folder: it starts and closes activities.
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return;
    Dock dock(false);
    NowBar bar([&dock] { return dock.StartX(); }, [&dock] { return dock.Top(); });
    ActivityChips chips(
        [&bar] {
            return DescribeChipRow(bar);
        },
        [] { return style::DockMonitor(); });
    bar.reserve = [&chips](float gap, float playing) { return chips.Reserved(gap, playing); };
    bar.spaceChanged = [&dock, &chips](float length) { dock.SetMediaSpace(length + chips.SideLength(length > 0)); };
    bar.placed = [&chips] { chips.Refresh(); };
    chips.changed = [&bar] { bar.Reload(); };
    dock.laidOut = [&bar] { bar.Reload(); };
    activity::Probe(true);
    Pump(1500);
    SaveScreen(DataFolder() + L"\\native-panel-chips.png");
    chips.ProbeOpen(0);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-chips-card.png");
    chips.Fold();
    Pump(500);
    activity::oriel::Probe(true);
    Pump(600);
    ExerciseLiveChips(recordings, bar, chips);
    Pump(600);
    bar.placed = nullptr;
    bar.reserve = nullptr;
    chips.changed = nullptr;
    dock.laidOut = nullptr;
    activity::Shutdown();
}

static void ExerciseDockDisplays(bool& passed, int& side) {
    Dock dock(false);
    NowBar bar([&dock] { return dock.StartX(); }, [&dock] { return dock.Top(); });
    bar.spaceChanged = [&dock](float length) { dock.SetMediaSpace(length); };
    DockDisplays displays(dock, bar, false, [](HWND) {});
    displays.Rebuild();
    displays.ApplySettings();
    Log("dock-displays-test", "actual secondary hosts=" + std::to_string(displays.Count()));
    bar.ProbeShow(false);
    Pump(700);
    std::string result = dock.CheckGeometry();
    passed = passed && result == "PASS";
    Log("dock-edges-test", std::to_string(side) + " " + result);
    std::wstring stem = DataFolder() + L"\\native-dock-edge-" + std::to_wstring(side);
    SaveScreen(stem + L".png");
    bar.ProbeShow(true);
    Pump(700);
    SaveScreen(stem + L"-media.png");
    bar.Fold();
    dock.ProbeOverflow(4);
    Pump(500);
    SaveScreen(stem + L"-overflow.png");
    dock.ProbeOverflow(0);
    {
        QuickPanel quick;
        quick.Open();
        Pump(2500);
        SaveScreen(stem + L"-quick.png");
        quick.HideNow();
    }
}

bool RunDockEdgesTest() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    Json original;
    if (!data::Load(L"settings.json", original)) return false;
    bool passed = DockDisplays::CheckSelection();
    for (int side : {0, 2, 1, 3}) {
        Json fixture = original;
        fixture.Set("DockEdge", Json::Of(double(side)));
        fixture.Set("DexDesktop", Json::Of(false));
        fixture.Set("NowBarSideCapsule", Json::Of(true));
        fixture.Set("UIVersion", Json::Of(GetEnvironmentVariableW(L"ONETASKBAR_PROBE_FLUID", nullptr, 0) ? 100.0 : 95.0));
        if (!data::Save(L"settings.json", fixture)) { passed = false; break; }
        style::Reload();
        if (side == 0) passed = DockDisplays::CheckRouting() && passed;
        {
            ExerciseDockDisplays(passed, side);
        }
        Pump(100);
    }
    passed = data::Save(L"settings.json", original) && passed;
    style::Reload();
    return passed;
}

bool RunReferenceTest() {
    style::Reload();
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor);
    Surface background(L"One TaskBar reference fixture backdrop", false, false);
    background.Place(monitor.rcMonitor.left, monitor.rcMonitor.top, monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top);
    background.Draw([&](ID2D1DeviceContext* context) {
        D2D1_GRADIENT_STOP stops[] = {{0, D2D1::ColorF(0x6FBEC4)}, {.45f, D2D1::ColorF(0x95C1C8)}, {1, D2D1::ColorF(0xCCABB6)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> brush;
        context->CreateGradientStopCollection(stops, 3, collection.Put());
        if (collection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(900, 900)), collection.Get(), brush.Put());
        if (brush) context->FillRectangle(D2D1::RectF(0, 0, 6000, 6000), brush.Get());
    });
    background.Show();
    QuickPanel quick;
    quick.FromTop(2);
    quick.Open();
    quick.ProbeMedia();
    Pump(1000);
    RECT bounds{};
    bool passed = quick.Visible() && GetWindowRect(quick.Handle(), &bounds) && bounds.right > bounds.left && bounds.bottom > bounds.top;
    passed = SaveProbeWindow(quick.Handle(), DataFolder() + L"\\reference-quick.png") && passed;
    quick.ProbeExpand();
    Pump(850);
    passed = SaveProbeWindow(quick.Handle(), DataFolder() + L"\\reference-quick-expanded.png") && passed;
    quick.HideNow();
    background.Hide();
    Log("reference-ui", passed ? "PASS" : "FAIL");
    return passed;
}

static bool ExerciseFullscreenMedia(bool& packed, FullscreenMedia& screen) {
    screen.Open(nullptr);
    std::string edits = screen.CheckEdits();
    Log("fullscreen-test", "edits " + edits);
    screen.Probe(false);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-full-open.png");
    screen.Probe(false, false);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-full-no-cover.png");
    screen.Probe(true);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-full-folded.png");
    screen.ProbeEditing();
    Pump(250);
    SaveScreen(DataFolder() + L"\\native-panel-full-editing.png");
    screen.ProbeTilePicker();
    Pump(250);
    SaveScreen(DataFolder() + L"\\native-panel-full-tile-picker.png");
    screen.ProbeAppPicker();
    Pump(400);
    SaveScreen(DataFolder() + L"\\native-panel-full-app-picker.png");
    screen.Close();
    screen.Open(nullptr);
    screen.Probe(false);
    screen.ProbeViewport(450, 900);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-full-portrait-open.png");
    screen.Probe(true);
    Pump(900);
    SaveScreen(DataFolder() + L"\\native-panel-full-portrait-folded.png");
    screen.Close();
    return packed && edits == "PASS";
}

bool RunFullscreenTest() {
    // C# first-fit placement: upper-row preference, fill a lower gap, centre a lone one-row tile, reject overflow.
    auto cells = FullscreenTiles::Place({2, 1, 1, 1, 4}, {2, 1, 1, 1, 2}, 4);
    auto lone = FullscreenTiles::Place({2, 1}, {2, 1}, 3);
    bool packed = cells.size() == 5 && cells[0].column == 0 && cells[1].column == 2 && cells[1].row == 0 &&
                  cells[2].column == 3 && cells[2].row == .5f && cells[3].column == 2 && cells[3].row == 1 && cells[4].column == -1 &&
                  lone[1].column == 2 && lone[1].row == .5f;
    Log("fullscreen-test", packed ? "placement PASS" : "placement FAIL");
    style::Reload();
    FullscreenMedia screen;
    // ONETASKBAR_PROBE_FILM: the arrival, folding, opening and departure for a screen recording.
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_FILM", nullptr, 0)) {
        Pump(1500);
        Log("fullscreen-test", "film start");
        screen.Open(nullptr);
        screen.Probe(false);
        Pump(2000);
        screen.ProbeAim(true);
        Pump(1500);
        screen.ProbeAim(false);
        Pump(1500);
        screen.Leave();
        Pump(1200);
        Log("fullscreen-test", "film done");
        return packed;
    }
    return ExerciseFullscreenMedia(packed, screen);
}

void RunHudTest() {
    style::Reload();
    Hud hud;
    LARGE_INTEGER frequency, a, b;
    QueryPerformanceFrequency(&frequency);
    double first = 0, worst = 0, total = 0;
    for (int i = 0; i < 21; ++i) {
        QueryPerformanceCounter(&a);
        hud.Show(false, 20 + i * 3, false);
        QueryPerformanceCounter(&b);
        double took = double(b.QuadPart - a.QuadPart) * 1000 / double(frequency.QuadPart);
        if (i == 0) first = took;
        else {
            worst = std::max(worst, took);
            total += took;
        }
        Pump(40);
    }
    Pump(2200);
    hud.Show(false, 50, false);
    int before = FrameClock::Instance().Frames();
    Pump(700);
    char text[200];
    std::snprintf(text, sizeof(text), "first %.1f ms, next ones %.1f ms on average (worst %.1f), %d arrival frames in 700 ms", first, total / 20,
                  worst, FrameClock::Instance().Frames() - before);
    Log("hud-test", text);
}

namespace {
// ONETASKBAR_PROBE_STRESS: opens, closes and reopens the launcher panels at awkward moments, moves a pretended pointer
// over them (a message to our own window; no input) and saves what is left on the screen after each.
void ProbePanelStress(LauncherPanel& panel, const std::wstring& file) {
    auto hover = [&panel] {
        RECT box{};
        GetClientRect(panel.Handle(), &box);
        for (int i = 1; i <= 6; ++i) {
            PostMessageW(panel.Handle(), WM_MOUSEMOVE, 0, MAKELPARAM(box.right * i / 7, box.bottom * i / 7));
            Pump(90);
        }
        Pump(500);
    };
    // A close without an unfold (under the top bar) fades the panel to nothing; the next unfold must not keep that.
    panel.FromTop(1);
    panel.Open();
    Pump(900);
    panel.Close();
    Pump(900);
    panel.Open();
    Pump(2600);
    hover();
    SaveScreen(file + L"-hover.png");
    panel.Close();
    Pump(900);
    panel.Open();
    Pump(150);
    panel.Close();
    Pump(80);
    panel.Open();
    Pump(2600);
    hover();
    SaveScreen(file + L"-quick-turn.png");
    panel.Close();
    Pump(360);
    panel.Open();
    Pump(2600);
    hover();
    SaveScreen(file + L"-late-turn.png");
    panel.Close();
    Pump(900);
}
}  // namespace

static void SamplePanelMemory(std::wstring& folder) {
    // The desktop overview.
    {
        Overview sheet;
        sheet.ProbeShow();
        Pump(900);
        SaveScreen(folder + L"/native-panel-overview.png");
        sheet.HideNow();
        Pump(200);
    }
    // The Alt+Tab strip over whatever windows are open (no keys are sent).
    {
        WindowSwitcher strip;
        strip.ProbeShow();
        Pump(900);
        SaveScreen(folder + L"/native-panel-switcher.png");
        strip.Finish(false);
        Pump(200);
    }
    // A glass menu (the quick settings power menu) at the screen centre, saved and dismissed from a timer.
    {
        static std::wstring menuShot;
        menuShot = folder + L"\\native-panel-menu.png";
        SetTimer(nullptr, 0, 700, [](HWND, UINT, UINT_PTR id, DWORD) {
            KillTimer(nullptr, id);
            SaveScreen(menuShot);
            glass_menu::Cancel();
        });
        POINT centre{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
        glass_menu::Run({{3, L"전원 끄기", "power"}, {4, L"다시 시작", "rotation"}, {2, L"절전", "moon"}, {1, L"잠금", "lock"}, {}, {5, L"배터리 및 전원", "battery"}}, centre);
    }
    // What the process still holds with every panel closed again.
    Pump(2000);
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)))
        Log("panel-probe", "closed: private " + std::to_string(memory.PrivateUsage >> 20) + " MB, working set " + std::to_string(memory.WorkingSetSize >> 20) + " MB");
}

static void CaptureNotificationPanel(NoticePanel& notice, std::wstring& folder) {
    // The notification centre as it is (this copy may have no identity), then the C# stack check's four items folded and
    // with the three-item group unfolded.
    notice.Open();
    Settle(notice, "notice");
    SaveScreen(folder + L"\\native-panel-notice.png");
    notice.HideNow();
    Pump(200);
    notice.ProbeSample(false);
    notice.Open();
    Settle(notice, "notice");
    SaveScreen(folder + L"\\native-panel-notice-stacked.png");
    notice.HideNow();
    Pump(200);
    notice.ProbeSample(true);
    notice.Open();
    Settle(notice, "notice");
    SaveScreen(folder + L"\\native-panel-notice-expanded.png");
    // The group folding: on the way.
    notice.ProbeGroup(L"id:browser");
    Pump(70);
    SaveScreen(folder + L"\\native-panel-notice-folding.png");
    Pump(400);
    SaveScreen(folder + L"\\native-panel-notice-folded.png");
    notice.HideNow();
    Pump(200);
    notice.ProbeSample(false);
    notice.ProbeDetail(4);
    notice.Open();
    Settle(notice, "notice");
    SaveScreen(folder + L"\\native-panel-notice-detail.png");
    notice.HideNow();
    Pump(300);
    notice.ProbeSample(false);
    notice.Open();
    Settle(notice, "notice");
    notice.ProbeSwipe(-130);
}

static void CheckConnectionPanel(NoticePanel& notice, NoticeBanners& banners, NowBar& nowBar, std::wstring& folder) {
    Pump(800);
    SaveScreen(folder + L"\\native-panel-calendar.png");
    if (notice.openCalendar) notice.openCalendar(notice.Handle());
    notice.HideNow();
    Pump(400);
    // The Now Bar with the sample track: the capsule, then the open player.
    nowBar.ProbeShow(false);
    Pump(900);
    SaveScreen(folder + L"\\native-panel-nowbar.png");
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_LONG", nullptr, 0)) {
        Pump(2500);
        SaveScreen(folder + L"\\native-panel-nowbar-scrolled.png");
    }
    nowBar.ProbeShow(true);
    Pump(900);
    SaveScreen(folder + L"\\native-panel-nowbar-open.png");
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_LONG", nullptr, 0)) {
        Pump(2500);
        SaveScreen(folder + L"\\native-panel-nowbar-open-scrolled.png");
    }
    // A popup with the first sample item (no filters; its own 7 s expiry closes it).
    banners.Probe(notice.SampleItem());
    Pump(700);
    SaveScreen(folder + L"\\native-panel-banner.png");
    // And Galaxy Connect's small popup at the bottom centre.
    {
        NotificationFeed::Item connect = notice.SampleItem();
        connect.id += 7;
        connect.app = L"Galaxy Connect";
        connect.appId = L"probe.galaxy.connect";
        connect.title = L"새 사진이 도착했습니다";
        connect.body = L"휴대전화에서 보낸 알림";
        banners.Probe(connect);
        Pump(700);
        SaveScreen(folder + L"\\native-panel-banner-compact.png");
    }
}

static void CaptureWindowPreviews(std::wstring& folder) {
    // Window previews for the windows of the app in front (whatever the PC shows), above a stand-in button at the
    // bottom centre.
    {
        WindowPreviews previews;
        HWND front = GetForegroundWindow();
        DWORD process = 0;
        GetWindowThreadProcessId(front, &process);
        std::vector<HWND> windows;
        for (const auto& window : ListAppWindows()) {
            DWORD owner = 0;
            GetWindowThreadProcessId(window.handle, &owner);
            if (owner == process) windows.push_back(window.handle);
        }
        if (windows.empty() && front) windows.push_back(front);
        int cx = GetSystemMetrics(SM_CXSCREEN), cy = GetSystemMetrics(SM_CYSCREEN);
        previews.ProbeShow(L"미리보기", windows, RECT{cx / 2 - 30, cy - 70, cx / 2 + 30, cy - 10});
        Pump(900);
        SaveScreen(folder + L"\\native-panel-previews.png");
        previews.Close();
        Pump(200);
    }
}

static void CheckQuickPanel(StartMenu& start, QuickPanel& quick, DetailPanel& detail, NoticePanel& notice,
    NoticeBanners& banners) {
    Log("panel-probe", "film start");
    // First the notification centre with a player and cards, then quick settings, from the dock as a press would.
    notice.ProbeSample(false);
    notice.Open();
    Pump(3000);
    notice.Close();
    Pump(800);
    quick.ProbeMedia();
    quick.Open();
    Pump(3000);
    quick.Close();
    Pump(800);
    // 1 s: Start. 4 s: quick settings. 6.5 s: the sound page. 9 s: app volumes. 11 s: another row. 13.5 s: popup.
    start.Open();
    Pump(2000);
    start.Close();
    Pump(1000);
    quick.Open();
    Pump(2500);
    detail.OpenPage(L"sound", &quick);
    Pump(2500);
    detail.ProbeApps(-1);
    Pump(2000);
    detail.ProbeApps(1);
    Pump(1500);
    detail.Close();
    Pump(1000);
    NotificationFeed::Item note;
    note.id = 91;
    note.app = L"One TaskBar";
    note.appId = L"probe.film";
    note.title = L"알림 팝업 점검";
    note.body = L"글자가 끝까지 또렷하게 보여야 합니다.";
    banners.Probe(note);
    Pump(2500);
    Log("panel-probe", "film done");
}

static void CaptureTrayPanel(auto& dock, std::wstring& folder) {
    if (dock) {
        dock->PlayCharge();
        Pump(1200);
        SaveScreen(folder + L"\\native-panel-charge.png");
        Pump(2900);
        // The hidden icons panel from Explorer's overflow (nothing is pressed).
        TrayPanel tray;
        tray.Toggle(dock->TrayChevron(), false);
        Pump(2500);
        SaveScreen(folder + L"\\native-panel-tray.png");
        Log("panel-probe", "tray icons " + std::to_string(tray.Visible() ? tray.Count() : 0));
        tray.Close();
        Pump(300);
    }
    {
        // The volume and brightness bar with the current volume and a sample level; nothing is changed.
        Hud hud;
        AudioWatcher audio(hud.Handle());
        int volume = 40;
        bool muted = false;
        audio.Read(volume, muted);
        hud.Show(false, volume, muted);
        Pump(500);
        SaveScreen(folder + L"\x5cnative-panel-hud.png");
        hud.Show(true, 64, false);
        Pump(500);
        SaveScreen(folder + L"\x5cnative-panel-hud-brightness.png");
        Pump(1300);
    }
}

static void CaptureQuickPages(QuickPanel& quick, std::wstring& folder) {
    // The toggle group unfolding: on the way and settled, then folded again.
    quick.ProbeExpand();
    Pump(90);
    SaveScreen(folder + L"\\native-panel-quick-unfolding.png");
    Pump(700);
    SaveScreen(folder + L"\\native-panel-quick-unfolded.png");
    quick.ProbeExpand();
    Pump(500);
    // Edit mode, the group's contents and the add picker (nothing is saved).
    const wchar_t* edits[] = {L"\\native-panel-quick-edit.png", L"\\native-panel-quick-contents.png", L"\\native-panel-quick-picker.png"};
    for (int stage = 1; stage <= 3; ++stage) {
        quick.ProbeEdit(stage);
        Pump(600);
        SaveScreen(folder + edits[stage - 1]);
    }
    quick.Close();
    Pump(400);
    // The media card with the C# media9 check's sample track (no real playback is touched).
    quick.ProbeMedia();
    quick.Open();
    Settle(quick, "quick");
}

static void SamplePanelPower(QuickPanel& quick, DetailPanel& detail, std::wstring& folder) {
    // Quick settings -> the power page -> back, as PanelMorph.Replace: frames while the outline moves.
    quick.Open();
    Pump(900);
    detail.OpenPage(L"power", &quick);
    Pump(60);
    SaveScreen(folder + L"\\native-panel-replace-1.png");
    Pump(90);
    SaveScreen(folder + L"\\native-panel-replace-2.png");
    Pump(600);
    SaveScreen(folder + L"\\native-panel-replace-3.png");
    quick.OpenReplacing(detail);
    Pump(60);
    SaveScreen(folder + L"\\native-panel-replace-4.png");
    Pump(90);
    SaveScreen(folder + L"\\native-panel-replace-5.png");
    Pump(600);
    SaveScreen(folder + L"\\native-panel-replace-6.png");
    quick.HideNow();
    Pump(300);
}

static void CheckPanelPins(StartMenu& start, AppDrawer& drawer, DesktopWidgets& widgets, auto& dock,
    std::wstring& folder) {
    auto pins = LoadStartTiles();
    if (pins.size() > 2 && !pins[1].Folder() && !pins[2].Folder()) data::CombineInFolder(L"start-pins.json", pins[2].key, pins[1].key);
    ProbeFolders(start, folder + L"\\native-panel-start");
    ProbeFolders(drawer, folder + L"\\native-panel-drawer");
    ProbeDragged(start, folder + L"\\native-panel-start");
    ProbeDragged(drawer, folder + L"\\native-panel-drawer");
    Log("panel-probe", "folders done");
    Log("panel-probe", "widget edits " + widgets.EditTest());
    if (dock) {
        dock->ProbeDrag(1, 5);
        Pump(500);
        SaveScreen(folder + L"\\native-panel-start-dock-drag.png");
        dock->ProbeDrag(-1, -1);
        // Eight places only: the rest move to the "more" panel.
        dock->ProbeOverflow(8);
        Pump(700);
        SaveScreen(folder + L"\\native-panel-dock-overflow.png");
        dock->ProbeOverflow(0);
    }
    return;
}

static void CaptureBluetoothDetails(DetailPanel& detail, DesktopWidgets& widgets, std::wstring& folder) {
    // The widget gallery (nothing is added).
    widgets.ProbeGallery(true);
    Pump(1500);
    SaveScreen(folder + L"\\native-panel-widget-gallery.png");
    widgets.ProbeGallery(false);
    Pump(300);
    // The Bluetooth page after its scan (registered devices and a short inquiry; nothing is paired or connected).
    detail.OpenPage(L"bluetooth");
    Pump(2000);
    SaveScreen(folder + L"\\native-panel-bluetooth-scanning.png");
    Pump(5000);
}

static void CheckSearchResults(SearchPanel& search, QuickPanel& quick, std::wstring& folder) {
    // Oriel's answers in the search: a sum and a timer.
    search.OpenWith(L"18% of 240");
    Settle(search, "sum", 900);
    SaveScreen(folder + L"\\native-panel-search-sum.png");
    search.OpenWith(L"타이머 10분");
    Settle(search, "timer", 900);
    SaveScreen(folder + L"\\native-panel-search-timer.png");
    search.HideNow();
    quick.Open();
    Settle(quick, "quick");
}

static void CheckNoticeStack(NoticePanel& notice, std::wstring& folder) {
    Pump(300);
    SaveScreen(folder + L"\\native-panel-notice-swipe.png");
    notice.HideNow();
    Pump(300);
    // The calendar beside the notification centre, as its clock opens it.
    notice.Open();
    Pump(600);
    if (notice.openCalendar) notice.openCalendar(notice.Handle());
}

static void StressPanels(StartMenu& start, AppDrawer& drawer, SearchPanel& search, std::wstring& folder) {
    ProbePanelStress(start, folder + L"\\native-stress-start");
    ProbePanelStress(drawer, folder + L"\\native-stress-apps");
    ProbePanelStress(search, folder + L"\\native-stress-search");
    Log("panel-probe", "stress done");
    return;
}

static void CapturePowerDetails(DetailPanel& detail, std::wstring& folder) {
    detail.ShowApps(true);
    Pump(500);
    SaveScreen(folder + L"\\native-panel-apps.png");
    detail.HideNow();
    Pump(300);
    detail.OpenPage(L"power");
    Pump(1500);
}

static void CaptureSoundDetails(DetailPanel& detail) {
    detail.HideNow();
    Pump(300);
    // The sound page (it reads the outputs; nothing is switched).
    detail.OpenPage(L"sound");
    Pump(900);
}

static void CaptureWifiScan(QuickPanel& quick, DetailPanel& detail) {
    quick.Close();
    Pump(400);
    // The Wi-Fi page after its scan (it reads the list; nothing is connected).
    detail.OpenPage(L"wifi");
    Pump(6000);  // the scan waits up to 4.5 s
}

static void CheckDrawerRecents(StartMenu& start, AppDrawer& drawer, std::wstring& folder) {
    start.ProbeRecent();
    Pump(300);
    SaveScreen(folder + L"\\native-panel-start-recent.png");
    start.HideNow();
    drawer.Open();
    Settle(drawer, "drawer", 1000);
}

static bool CheckAppArrivals(StartMenu& start, QuickPanel& quick, DetailPanel& detail, NoticePanel& notice,
    NoticeBanners& banners) {
    // ONETASKBAR_PROBE_FILM: arrivals, a page change and departures at rest in between, for a screen recording.
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_FILM", nullptr, 0)) {
        CheckQuickPanel(start, quick, detail, notice, banners);
        return true;
    }
    return false;
}

static void RunPanelScenarios(StartMenu& start, AppDrawer& drawer, SearchPanel& search, QuickPanel& quick,
    DetailPanel& detail, NoticePanel& notice, NoticeBanners& banners, NowBar& nowBar, DesktopWidgets& widgets,
    std::wstring& folder) {
    Settle(start, "start", 1000);
    bool startShot = SaveScreen(folder + L"\\native-panel-start.png");
    CheckDrawerRecents(start, drawer, folder);
    bool drawerShot = SaveScreen(folder + L"\\native-panel-drawer.png");
    drawer.HideNow();
    search.OpenWith(L"");
    Settle(search, "search", 1000);
    bool searchShot = SaveScreen(folder + L"\\native-panel-search.png");
    search.OpenWith(L"qmfkdnwj");
    Settle(search, "query", 1800);  // includes the delayed file search
    bool queryShot = SaveScreen(folder + L"\\native-panel-query.png");
    CheckSearchResults(search, quick, folder);
    bool quickShot = SaveScreen(folder + L"\\native-panel-quick.png");
    CaptureQuickPages(quick, folder);
    bool mediaShot = SaveScreen(folder + L"\\native-panel-quick-media.png");
    CaptureWifiScan(quick, detail);
    bool wifiShot = SaveScreen(folder + L"\\native-panel-wifi.png");
    CaptureSoundDetails(detail);
    bool soundShot = SaveScreen(folder + L"\\native-panel-sound.png");
    CapturePowerDetails(detail, folder);
    bool powerShot = SaveScreen(folder + L"\\native-panel-power.png");
    detail.HideNow();
    Pump(300);
    SamplePanelPower(quick, detail, folder);
    CaptureNotificationPanel(notice, folder);
    CheckNoticeStack(notice, folder);
    CheckConnectionPanel(notice, banners, nowBar, folder);
    CaptureBluetoothDetails(detail, widgets, folder);
    bool bluetoothShot = SaveScreen(folder + L"\\native-panel-bluetooth.png");
    detail.HideNow();
    Pump(300);
    CaptureWindowPreviews(folder);
    SamplePanelMemory(folder);
    Log("panel-probe", "widgets saved " + std::to_string(widgets.SavePictures(folder)));
    Log("panel-probe", std::string("shots ") + (startShot ? "start " : "") + (drawerShot ? "drawer " : "") + (searchShot ? "search " : "") +
                           (queryShot ? "query " : "") + (quickShot ? "quick " : "") + (mediaShot ? "media " : "") + (wifiShot ? "wifi " : "") + (soundShot ? "sound " : "") + (bluetoothShot ? "bluetooth " : "") + (powerShot ? "power" : ""));
}

void RunPanelProbe(StartMenu& start, AppDrawer& drawer, SearchPanel& search, QuickPanel& quick, DetailPanel& detail, NoticePanel& notice, NoticeBanners& banners, NowBar& nowBar, DesktopWidgets& widgets, Dock* dock) {
    // Opens Start, then all apps, the way the dock and "모든 앱" do, and saves the screen after each has settled. No
    // input is sent anywhere.
    LauncherPanel::KeepOnDeactivate(true);
    Pump(4000);  // the icon prefetch finishes first
    std::wstring folder = DataFolder();
    if (CheckAppArrivals(start, quick, detail, notice, banners)) return;
    if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_STRESS", nullptr, 0)) {
        return StressPanels(start, drawer, search, folder);
    }
    // ONETASKBAR_PROBE_STYLE: the whole probe on a data copy (to see another UI version).
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) && !GetEnvironmentVariableW(L"ONETASKBAR_PROBE_STYLE", nullptr, 0)) {
        return CheckPanelPins(start, drawer, widgets, dock, folder);
    }
    CaptureTrayPanel(dock, folder);
    start.Open();
    RunPanelScenarios(start, drawer, search, quick, detail, notice, banners, nowBar, widgets, folder);
}

}  // namespace otb
