#include <utility>
#include "dock/TopBar.h"
#include "dock/MediaDrop.h"
#include "system/AudioWatcher.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "PanelProbe.h"

#include <dwmapi.h>
#include <filesystem>
#include <fstream>

namespace otb {
namespace {
void PumpOutput(MediaDrop* drop, DWORD minimum = 150) {
    const auto start = GetTickCount64();
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active()) {
            FrameClock::Instance().Tick();
            DwmFlush();
        } else {
            Sleep(10);
        }
    } while (GetTickCount64() - start < minimum || (drop && FrameClock::Instance().Running(drop) && GetTickCount64() - start < 6000));
    DwmFlush();
}
}  // namespace

void TopBar::CheckExistingAudioRoute(auto& check, auto& bar, int& opened) {
    LRESULT result = 0;
    // A probe bar ignores the device event; this check is about that very path, which only reads the endpoint.
    const bool probing = std::exchange(bar.probe, false);
    bar.Message(false, AudioWatcher::kDeviceMessage, 0, 0, result);
    bar.probe = probing;
    check(L"Existing audio device event refreshes the card", bar.drop->Output() == bar.audio->DeviceName());
    RECT bounds{};
    GetWindowRect(bar.drop->Handle(), &bounds);
    const float scale = (bounds.right - bounds.left) / 464.f;
    LPARAM at = MAKELPARAM(int(430 * scale), int(25 * scale));
    SendMessageW(bar.drop->Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
    SendMessageW(bar.drop->Handle(), WM_LBUTTONUP, 0, at);
    check(L"Output button keeps its existing sound selector route", opened == 1);
    bar.CloseMedia();
    check(L"Closed card is hidden", !bar.drop->Visible());
    int sourceOpened = 0;
    Bud source;
    bar.drop->openOutput = [&](const Bud& origin) {
        ++sourceOpened;
        source = origin;
        if (source.take) source.take(1);
    };
    bar.ProbeMedia();
    PumpOutput(bar.drop.get(), 700);
    bar.drop->source = nullptr;
    GetWindowRect(bar.drop->Handle(), &bounds);
    SendMessageW(bar.drop->Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
    SendMessageW(bar.drop->Handle(), WM_LBUTTONUP, 0, at);
    if (style::Version() == 95) {
        check(L"DeX95 output receives the real player rectangle and permits a narrower sheet", sourceOpened == 1 &&
              EqualRect(&source.source, &bounds) && source.attachment == Bud::Attachment::Top && !source.keepSourceWidth);
        if (source.release) source.release();
        check(L"Source route keeps the player available for Back", bar.drop->Visible() && opened == 1);
    } else {
        check(L"Other UI versions retain their existing sound route", sourceOpened == 0 && opened == 2);
    }
    bar.CloseMedia();
    if (source.release) source.release();
    check(L"Retiring a source ignores a late release", !bar.drop->Visible());
}

void TopBar::CheckOutputCard(auto& check) {
    TopBar bar(false);
    int opened = 0;
    bar.openSound = [&] { ++opened; };
    bar.ProbeMedia();
    PumpOutput(bar.drop.get(), 900);
    check(L"Opening card uses actual default endpoint name", bar.drop && bar.drop->Output() == bar.audio->DeviceName());
    if (bar.drop) {
        // Never let a fixture coordinate control the owner's media session.
        bar.drop->source = nullptr;
        int index = 0;
        for (const wchar_t* device : {L"스피커 (Pebble V3)", L"AirPods Pro 2", L"스피커 (Realtek Audio)"}) {
            bar.drop->SetOutput(device);
            PumpOutput(bar.drop.get());
            check(L"Endpoint metadata reaches the open player", bar.drop->Output() == device && bar.drop->Visible());
            check(L"Device card capture saved", SaveProbeWindow(bar.drop->Handle(), DataFolder() + L"\\topbar-output-" + std::to_wstring(index++) + L".png"));
        }
        bar.drop->SetOutput(bar.drop->Output());
        check(L"Unchanged metadata does not restart opening animation", !FrameClock::Instance().Running(bar.drop.get()));
        CheckExistingAudioRoute(check, bar, opened);
    }
}

bool TopBar::CheckOutput() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        return false;
    }
    Json original;
    if (!data::Load(L"settings.json", original)) {
        return false;
    }
    Json fixture = original;
    fixture.Set("DexDesktop", Json::Of(true));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    LauncherPanel::KeepOnDeactivate(true);
    {
        CheckOutputCard(check);
    }
    LauncherPanel::KeepOnDeactivate(false);
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Owned topbar/card, actual read-only endpoint metadata, synthetic device labels and owned output-button callback; no physical device or playback changes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"topbar-output.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
