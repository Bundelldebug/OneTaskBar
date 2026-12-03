#include "launcher/LauncherPanel.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include "PanelProbe.h"

#include <filesystem>
#include <fstream>

namespace otb {
namespace {
void PumpLoading(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) {
            FrameClock::Instance().Tick();
        }
        Sleep(4);
    } while (GetTickCount64() < end);
}
}  // namespace

bool LauncherPanel::CheckLoading() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        return false;
    }
    class LoadingPanel : public LauncherPanel {
    public:
        LoadingPanel() : LauncherPanel(L"One TaskBar loading fixture", 30, Style::Rise) {}
        bool waiting = true;
    private:
        bool FluidLoading() const override { return waiting; }
        void Load() override {}
        void Pressed(int) override {}
        D2D1_SIZE_F Preferred() override { return D2D1::SizeF(380, 540); }
        bool OrbTarget(D2D1_RECT_F& box, float& radius) const override {
            box = D2D1::RectF(18, 80, 362, 136);
            radius = 20;
            return true;
        }
        void Content(ID2D1DeviceContext* context) override {
            draw::Label(context, L"Wi-Fi", 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                        D2D1::RectF(40, 22, 300, 54), material::Text(), false);
            const auto row = D2D1::RectF(18, 80, 362, 136);
            Element(context, 1, row, 20, [&] {
                material::Card(context, row, 20);
                draw::Label(context, L"인스턴트 핫스팟", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                            D2D1::RectF(70, 91, 350, 125), material::Text(), false);
            });
            draw::Label(context, waiting ? L"Wi-Fi 네트워크를 다시 검색하는 중…" : L"검색 완료", 11, DWRITE_FONT_WEIGHT_NORMAL,
                        Align::Leading, D2D1::RectF(22, 505, 360, 531), material::Muted(), false);
        }
    };
    Json original;
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("LightEffects", Json::Of(false));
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
    KeepOnDeactivate(true);
    {
        LoadingPanel panel;
        panel.Open();
        PumpLoading(2300);
        const bool fluid = style::Fluid();
        check(L"Loading indicator is tucked above the content", fluid ? panel.orbTucked && panel.ringActive && panel.ringAt.y < 0 : !panel.ringActive);
        check(L"Shared loading clock owns frame delivery", fluid ? panel.HasLoadingClock() : !panel.HasLoadingClock());
        check(L"Waiting scene captured", SaveProbeWindow(panel.Handle(), DataFolder() + L"\\loading-wait.png"));
        if (fluid) {
            panel.orbSpun = 9;
            panel.StepArrival(.02);
            check(L"Long work retains a tucked spinner beyond the former 8s cap", panel.ringActive && panel.orbTucked && panel.orbMorph < 0 && panel.ringAt.y < 0);
        }
        panel.waiting = false;
        PumpLoading(800);
        check(L"Completed work withdraws the ring and stops its clock", !panel.ringActive && !panel.orbTucked && !FrameClock::Instance().Running(&panel));
        check(L"Complete scene captured", SaveProbeWindow(panel.Handle(), DataFolder() + L"\\loading-done.png"));
        panel.waiting = true;
        panel.RestartOrb();
        PumpLoading(100);
        check(L"Refresh restarts at the top without covering the first row", fluid ? panel.orbTucked && panel.ringAt.y < 0 : !panel.ringActive);
        panel.HideNow();
        check(L"Hidden owner retires loading and motion", !panel.ringActive && !panel.orbTucked && !FrameClock::Instance().Running(&panel));
    }
    KeepOnDeactivate(false);
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Real shared launcher renderer with controlled work completion/refresh/hide; no radio scans or system settings changed")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"loading.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
