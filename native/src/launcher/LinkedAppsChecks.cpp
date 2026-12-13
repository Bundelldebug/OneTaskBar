#include "launcher/QuickPanel.h"

#include <filesystem>
#include <fstream>
#include <thread>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "system/AudioWatcher.h"
#include "ui/Style.h"

namespace otb {
namespace {
void PumpLinks(DWORD milliseconds) {
    const auto end = GetTickCount64() + milliseconds;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
}  // namespace

void QuickPanel::CheckQuickShare(auto& check, auto& state) {
    using linked::CameraConnected;
    using linked::StorageDevice;
    QuickPanel panel;
    panel.Open();
    panel.linkedApps.reset();
    panel.audio.reset();
    panel.linkedState = state;
    panel.budsNames = L"Jiho의 Buds On";
    check(L"Actual Quick On maps every connected feature", panel.On(L"second-screen") && panel.On(L"camera-share") && panel.On(L"storage-share") && panel.On(L"buds"));
    check(L"Actual captions show device names", panel.Caption(L"second-screen") == state.second && panel.Caption(L"storage-share") == state.storage && panel.Caption(L"camera-share") == state.camera);
    std::vector<QuickSlot> layout;
    for (const auto& item : panel.board.Items()) {
        auto slot = item;
        slot.hidden = true;
        layout.push_back(slot);
    }
    int y = 0;
    for (const auto* key : {L"second-screen", L"storage-share", L"camera-share", L"buds"}) {
        for (auto& slot : layout) {
            if (slot.key == key) slot = {key, 0, y++, 4, 1, false};
        }
    }
    panel.board.Restore(layout);
    panel.Render();
    PumpLinks(100);
    check(L"Connected Quick scene captured", SaveProbeWindow(panel.Handle(), DataFolder() + L"\\linked-on.png"));
    panel.linkedState = {};
    panel.budsNames.clear();
    check(L"Disconnect clears every actual Quick state", !panel.On(L"second-screen") && !panel.On(L"camera-share") && !panel.On(L"storage-share") && !panel.On(L"buds"));
    check(L"Disconnect clears stale device caption", panel.Caption(L"storage-share") == L"연결 안 됨");
    panel.Render();
    PumpLinks(100);
    check(L"Disconnected Quick scene captured", SaveProbeWindow(panel.Handle(), DataFolder() + L"\\linked-off.png"));
    panel.HideNow();
}

bool QuickPanel::CheckWorkerLifetime(bool& passed, auto& checks, auto& check, auto& state) {
    using linked::CameraConnected;
    using linked::StorageDevice;
    auto began = GetTickCount64();
    {
        LinkedApps reader(nullptr);
        check(L"Worker remains asleep before demand", reader.Reads() == 0);
        check(L"Initial request accepted and coalesced", reader.Refresh() && !reader.Refresh());
        while (reader.Reads() == 0 && GetTickCount64() - began < 10000) Sleep(10);
        check(L"Read-only live source scan completes", reader.Reads() == 1);
        auto real = reader.Read();
        check(L"Immediate reread does not rescan", !reader.Refresh());
        PumpLinks(100);
        check(L"No unsolicited repeat scan", reader.Reads() == 1);
    }
    Json original;
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Set("Animations", Json::Of(false));
    check(L"Fixture settings saved on copy", data::Save(L"settings.json", fixture));
    style::Reload();
    KeepOnDeactivate(true);
    {
        CheckQuickShare(check, state);
    }
    KeepOnDeactivate(false);
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Synthetic Samsung connection/disconnection evidence, real Quick renderer and one read-only live PnP/log/BT scan; no connection or app data modified")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"linked-apps.json", std::ios::binary) << report.Serialize();
    return passed;
}

void QuickPanel::CheckLogTail(auto& check) {
    using linked::CameraConnected;
    using linked::StorageDevice;
    const auto tailPath = DataFolder() + L"\\linked-tail.txt";
    {
        std::ofstream file(std::filesystem::path(tailPath), std::ios::binary);
        file << "partial event\nUpdating system tray tooltip to: old\nlast\n";
    }
    check(L"Bounded log tail discards a partial first line", linked::Tail(tailPath, 8) == L"last\n");
    check(L"Oversized and missing log requests are rejected", linked::Tail(tailPath, 6000001).empty() && linked::Tail(tailPath + L"missing", 100).empty());
    {
        std::ofstream file(std::filesystem::path(tailPath), std::ios::binary);
        const std::wstring text = L"\ufeffNew state = Opened\n";
        for (auto c : text) {
            file.put(char(c & 255));
            file.put(char(c >> 8));
        }
    }
    check(L"UTF16 log decoding preserves last event", CameraConnected(linked::Tail(tailPath, 1000)));
    std::filesystem::remove(std::filesystem::path(tailPath));
}

bool QuickPanel::CheckConnections() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    using linked::CameraConnected;
    using linked::StorageDevice;
    check(L"Absent app evidence stays disconnected", linked::Resolve({}, L"", L"") == linked::State{});
    check(L"Camera newest closed overrides earlier connected", !CameraConnected(L"connection state = 2\nNew state = Closed"));
    check(L"Camera newest open overrides earlier closed", CameraConnected(L"New state = Closed\nNew state = Opened"));
    check(L"Camera disabled toggle and shutdown override open", !CameraConnected(L"New state = Opened\nToggle state: 0") && !CameraConnected(L"connection state = 2\nGracefully Shutting Down"));
    check(L"Camera enabled toggle overrides earlier shutdown", CameraConnected(L"Gracefully Shutting Down\nToggle state: 1"));
    check(L"Camera malformed state does not imply connection", !CameraConnected(L"connection state = unknown"));
    const std::wstring connected = L"Updating system tray tooltip to: 저장공간 공유 - Galaxy S26 Ultra에 연결됨\n";
    check(L"Storage uses newest tooltip device", StorageDevice(connected) == L"Galaxy S26 Ultra");
    check(L"Storage newest empty tooltip clears old connection", StorageDevice(connected + L"Updating system tray tooltip to: 저장공간 공유\n").empty());
    std::vector<linked::Node> nodes = {
        {L"Galaxy Tab S11", L"Miracast", L"SWD\\fixture#MIRACAST"},
        {L"Display (SecondScreen)", L"Monitor", L"DISPLAY\\fixture"},
        {L"Galaxy S26 Ultra (Camera Share)", L"Camera", L"ROOT\\CAMERASHAREDRIVERSOURCE\\fixture"}};
    auto state = linked::Resolve(nodes, L"New state = Opened", connected);
    check(L"Second Screen uses actual tablet and connected monitor", state.second == L"Galaxy Tab S11");
    check(L"Camera requires both present camera and live log", state.camera == L"Galaxy S26 Ultra" && linked::Resolve({}, L"New state = Opened", L"").camera.empty());
    check(L"Persisting camera node alone stays disconnected", linked::Resolve(nodes, L"New state = Closed", L"").camera.empty());
    nodes.erase(nodes.begin() + 1);
    check(L"Miracast pairing alone stays disconnected", linked::Resolve(nodes, L"", L"").second.empty());

    CheckLogTail(check);

    return CheckWorkerLifetime(passed, checks, check, state);
}
}  // namespace otb
