#include "launcher/StartMenu.h"
#include "shell/DataStore.h"
#include "gfx/FrameClock.h"
#include "core/Log.h"
#include "PanelProbe.h"
#include "ui/MediaCard.h"

#include <filesystem>
#include <fstream>

namespace otb {
namespace {
void SettleStart() {
    ULONGLONG until = GetTickCount64() + 2100;
    while (GetTickCount64() < until) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active())
            FrameClock::Instance().Tick();
        Sleep(4);
    }
}
}

Json StartMenu::PhoneRow(StartMenu& start, int step, ULONGLONG openMs, bool valid) {
    Json row = Json::Object();
    row.Set("phase", Json::Of(double(step)));
    row.Set("openMs", Json::Of(double(openMs)));
    row.Set("recentSettled", Json::Of(!start.documents.Loading()));
    row.Set("passed", Json::Of(valid));
    row.Set("phoneEnabled", Json::Of(start.phoneEnabled));
    row.Set("widthDip", Json::Of(double(start.width)));
    row.Set("hitTargets", Json::Of(double(start.SpotCount())));
    row.Set("phoneImageHeld", Json::Of(bool(start.phone.image) || bool(start.phoneImage)));
    return row;
}

void StartMenu::CheckMediaPane(StartMenu& start, int step, bool& passed, Json& row) {
    start.track = MediaCard::Sample();
    start.Refit();
    SettleStart();
    const auto field = start.searchField.drawn;
    const auto media = start.SidePane(true);
    const auto phone = start.SidePane(false);
    const bool fits = start.mediaColumn && start.height <= start.AvailableHeight() &&
        media.left == phone.top && media.top == phone.top && media.bottom == phone.bottom &&
        media.right - media.left == phone.right - phone.left && media.left == start.width - phone.right &&
        field.left > media.right && field.right > field.left + 350 &&
        (step == 1 || field.right < phone.left);
    const auto picture = step == 1 ? L"\\start-media.png" : L"\\start-media-phone.png";
    passed = passed && fits && SaveProbeWindow(start.Handle(), DataFolder() + picture);
    row.Set("mediaFits", Json::Of(fits));
}

void StartMenu::CheckPhoneRow(bool& passed, auto& cases, auto& start, float& fullWidth, float& compactWidth,
    size_t& fullSpots, size_t& compactSpots, int& step) {
    const auto before = GetTickCount64();
    start.Open();
    const auto openMs = GetTickCount64() - before;
    SettleStart();
    bool visible = start.Visible();
    bool enabled = step != 1;
    bool valid = visible && start.phoneEnabled == enabled && !start.documents.Loading();
    if (step == 0) {
        fullWidth = start.width;
        fullSpots = start.SpotCount();
    } else if (step == 1) {
        compactWidth = start.width;
        compactSpots = start.SpotCount();
        valid = valid && compactWidth <= fullWidth && !start.phone.image && !start.phoneImage && start.phone.actions.empty();
        if (fullWidth >= 830)
            valid = valid && compactWidth < fullWidth && compactSpots + 2 <= fullSpots;
    } else {
        valid = valid && start.width == fullWidth;
        if (start.width >= 830)
            valid = valid && start.SpotCount() >= compactSpots + 2;
    }
    const wchar_t* name = step == 0 ? L"start-phone-default.png" : step == 1 ? L"start-phone-off.png" : L"start-phone-on.png";
    valid = SaveProbeWindow(start.Handle(), DataFolder() + L"\\" + name) && valid;
    Json row = PhoneRow(start, step, openMs, valid);
    if (step == 1 || step == 2) {
        CheckMediaPane(start, step, passed, row);
    }
    cases.Push(std::move(row));
    passed = valid && passed;
    start.HideNow();
}

bool StartMenu::CheckPhoneSetting() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (original.Type() != Json::Kind::Object)
        return false;
    std::string pins = Json::ReadFile(LegacyDataFolder() + L"\\start-pins.json").Serialize();
    bool oldKeep = keepOnDeactivate;
    KeepOnDeactivate(true);
    bool passed = true;
    Json cases = Json::Array();
    {
        StartMenu start;
        float fullWidth = 0, compactWidth = 0;
        size_t fullSpots = 0, compactSpots = 0;
        for (int step = 0; step < 3; ++step) {
            Json fixture = original;
            if (step == 0)
                fixture.Remove("StartPhonePanel");
            else
                fixture.Set("StartPhonePanel", Json::Of(step == 2));
            passed = data::Save(L"settings.json", fixture) && passed;
            CheckPhoneRow(passed, cases, start, fullWidth, compactWidth, fullSpots, compactSpots, step);
        }
    }
    bool restored = data::Save(L"settings.json", original) &&
                    Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize();
    bool pinsKept = Json::ReadFile(LegacyDataFolder() + L"\\start-pins.json").Serialize() == pins;
    KeepOnDeactivate(oldKeep);
    passed = passed && restored && pinsKept;
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("restored", Json::Of(restored));
    report.Set("pinsPreserved", Json::Of(pinsKept));
    report.Set("cases", std::move(cases));
    std::ofstream(std::filesystem::path(DataFolder()) / L"start-phone.json", std::ios::binary) << report.Serialize();
    Log("start-phone-test", passed ? "PASS" : "FAIL");
    return passed;
}

}  // namespace otb
