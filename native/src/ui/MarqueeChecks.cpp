#include "ui/Marquee.h"

#include <filesystem>
#include <fstream>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/Surface.h"
#include "ui/Style.h"

namespace otb {
bool Marquee::CheckCache() {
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
    LARGE_INTEGER began{}, ended{}, frequency{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&began);
    {
        Surface a(L"One TaskBar title cache A", false, false), b(L"One TaskBar title cache B", false, false);
        a.Place(100, 100, 300, 70);
        b.Place(410, 100, 300, 70);
        Marquee title;
        const auto box = D2D1::RectF(10, 10, 280, 40);
        auto draw = [&](Surface& surface, const std::wstring& text, D2D1_RECT_F at, D2D1_COLOR_F ink) {
            surface.Draw([&](ID2D1DeviceContext* context) { title.Draw(context, text, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, at, ink); });
        };
        for (int i = 0; i < 120; ++i) draw(i % 2 ? a : b, L"짧은 제목", box, D2D1::ColorF(1, 1, 1));
        check(L"120 real same-device submissions create one text layout", title.layouts == 1 && title.layout && !title.moving);
        check(L"Borrowed paint contexts share one canonical-device brush", title.brushes == 1 && title.brush);
        draw(a, L"짧은 제목", D2D1::RectF(20, 20, 290, 50), D2D1::ColorF(1, .5f, .2f));
        check(L"Translation and ink change reuse unchanged text", title.layouts == 1 && title.brushes == 1);
        const std::wstring longText = L"A deliberately long media title scrolls without rebuilding its DirectWrite layout for each animation frame";
        draw(a, longText, box, D2D1::ColorF(1, 1, 1));
        check(L"Changed text builds one replacement layout", title.layouts == 2 && title.moving == style::Animations());
        for (int i = 0; i < 60; ++i) draw(i % 2 ? a : b, longText, box, D2D1::ColorF(1, 1, 1));
        check(L"Scrolling frames keep that same layout and brush", title.layouts == 2 && title.brushes == 1);
        draw(a, longText, D2D1::RectF(10, 10, 180, 40), D2D1::ColorF(1, 1, 1));
        check(L"Changed available width rebuilds once", title.layouts == 3);
        title.Rest();
        check(L"Hidden title releases retained graphics and text", !title.layout && !title.brush && !title.device && !title.moving);
    }
    QueryPerformanceCounter(&ended);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("submissionsMs", Json::Of((ended.QuadPart - began.QuadPart) * 1000.0 / frequency.QuadPart));
    report.Set("scope", Json::Of(std::wstring(L"Actual borrowed Surface draw contexts on the same D2D device; no frame rate or input delay changed")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"marquee-cache.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
