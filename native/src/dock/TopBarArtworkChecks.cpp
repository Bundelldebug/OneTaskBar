#include "dock/TopBar.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "ui/Style.h"
#include "PanelProbe.h"
#include "gfx/ProbeScreen.h"
#include <filesystem>
#include <fstream>

namespace otb::top_art_checks {
void Pump(DWORD milliseconds) {
    auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(5);
    }
}
Com<IWICBitmapSource> Picture(UINT width, UINT height, uint32_t color) {
    std::vector<uint32_t> pixels(size_t(width) * height, color);
    Com<IWICBitmap> bitmap;
    Graphics::Instance().Wic()->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppPBGRA,
        width * 4, UINT(pixels.size() * 4), reinterpret_cast<BYTE*>(pixels.data()), bitmap.Put());
    return bitmap.As<IWICBitmapSource>();
}
COLORREF Pixel(HWND window, float x, float y, float scale) {
    POINT point{LONG(x * scale), LONG(y * scale)};
    ClientToScreen(window, &point);
    HDC screen = probe_screen::Read();
    COLORREF color = GetPixel(screen, point.x, point.y);
    ReleaseDC(nullptr, screen);
    return color;
}
}

namespace otb {
void TopBar::CheckArtworkBeforeOpen(auto& record, auto& cachedBuilds, auto& chargeKey, bool& connected, auto& bar,
    auto& notices, auto& builds) {
    using namespace top_art_checks;
    auto* cover = bar.coverArt.bitmap.Get();
    auto* first = bar.noticeArt[0].bitmap.Get();
    for (int i = 0; i < 100; ++i)
        bar.DrawRight();
    record(L"One hundred real redraws reuse the same Direct2D images", bar.artworkBuilds == builds &&
           bar.coverArt.bitmap.Get() == cover && bar.noticeArt[0].bitmap.Get() == first);
    record(L"Artwork before picture", SaveProbeWindow(bar.right->Handle(), DataFolder() + L"\\topbar-art-before.png"));
    float x = 0;
    for (const auto& part : bar.parts)
        if (part.id == 5)
            x = part.left + 16.5f;
    bar.Raise();
    Pump(50);
    COLORREF before = Pixel(bar.right->Handle(), x, 13, bar.right->Scale());
    notices[0].logo = Picture(256, 256, 0xFF28DC5A);
    bar.SetNotices(notices);
    Pump(100);
    bar.Raise();
    COLORREF after = Pixel(bar.right->Handle(), x, 13, bar.right->Scale());
    record(L"A new logo for the same app actually changes the visible pixels", before != CLR_INVALID && after != CLR_INVALID &&
           GetRValue(before) > GetGValue(before) + 60 && GetGValue(after) > GetRValue(after) + 60);
    record(L"Only the changed notice bitmap is rebuilt", bar.artworkBuilds == builds + 1 && bar.coverArt.bitmap.Get() == cover);
    record(L"Artwork after picture", SaveProbeWindow(bar.right->Handle(), DataFolder() + L"\\topbar-art-after.png"));
    builds = bar.artworkBuilds;
    std::swap(notices[0], notices[2]);
    bar.SetNotices(notices);
    record(L"Reordered app icons reuse their retained images", bar.artworkBuilds == builds);
    connected = true;
    chargeKey = &bar.charge;
    SendMessageW(bar.right->Handle(), WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0);
    Pump(1000);
    record(L"Actual charge frames do not recreate unchanged artwork", bar.artworkBuilds == builds && bar.charging >= 0);
    cachedBuilds = bar.artworkBuilds;
    bar.Conceal(true);
    bar.DrawRight();
    bar.DrawLeft();
}

void TopBar::CheckOwnedArtwork(auto& record, auto& cachedBuilds, auto& chargeKey) {
    using namespace top_art_checks;
    {
        bool connected = false;
        TopBar bar(false, [&](bool& ac) { ac = connected; return 70; });
        bar.probe = true;
        bar.media = {};
        bar.media.active = true;
        bar.media.title = L"Owned artwork fixture";
        bar.media.cover = Picture(768, 384, 0xFF406FE0);
        std::vector<NotificationFeed::Item> notices(3);
        uint32_t colors[] = {0xFFE13C4B, 0xFF43B47D, 0xFFAB6BE0};
        for (size_t i = 0; i < notices.size(); ++i) {
            notices[i].appId = L"Owned fixture " + std::to_wstring(i);
            notices[i].logo = Picture(256, 256, colors[i]);
        }
        bar.SetNotices(notices);
        bar.Layout();
        Pump(180);
        record(L"Artwork cache holds one cover and at most three notice images",
               bar.coverArt.bitmap && bar.noticeArt.size() == 3 && bar.noticeArt[0].bitmap && bar.noticeArt[1].bitmap && bar.noticeArt[2].bitmap);
        auto size = bar.coverArt.bitmap ? bar.coverArt.bitmap->GetPixelSize() : D2D1::SizeU();
        record(L"Tiny topbar artwork is bounded while preserving aspect", size.width == 96 && size.height == 48 &&
               bar.noticeArt[0].bitmap->GetPixelSize().width == 96);
        unsigned builds = bar.artworkBuilds;
        CheckArtworkBeforeOpen(record, cachedBuilds, chargeKey, connected, bar, notices, builds);
        record(L"Hidden topbar releases images and late redraws cannot rebuild them", !bar.coverArt.bitmap && !bar.coverArt.source &&
               bar.noticeArt.empty() && !bar.artworkDevice && bar.artworkBuilds == builds);
        bar.Conceal(false);
        record(L"Reveal reconstructs only the four current images", bar.artworkBuilds == builds + 4 && bar.noticeArt.size() == 3);
        bar.media.cover.Reset();
        bar.media.active = false;
        bar.SetNotices({});
        bar.Layout();
        record(L"Removed media and notices release their cached image references", !bar.coverArt.source && !bar.coverArt.bitmap && bar.noticeArt.empty());
    }
}

bool TopBar::CheckArtwork() {
    using namespace top_art_checks;
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("ChargeAnimation", Json::Of(true));
    fixture.Set("DexDesktop", Json::Of(true));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json item = Json::Object();
        item.Set("name", Json::Of(std::wstring(name)));
        item.Set("passed", Json::Of(ok));
        checks.Push(std::move(item));
        passed = ok && passed;
    };
    unsigned cachedBuilds = 0;
    const void* chargeKey = nullptr;
    CheckOwnedArtwork(record, cachedBuilds, chargeKey);
    record(L"Owner retirement releases its frame subscription", !FrameClock::Instance().Running(chargeKey));
    record(L"Copied settings restored", data::Save(L"settings.json", original) &&
           Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize());
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("buildsBeforeHide", Json::Of(double(cachedBuilds)));
    report.Set("scope", Json::Of(std::wstring(L"Actual owned topbar redraws, visible pixel changes and own power event; synthetic WIC images, no hardware or owner state change")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"topbar-artwork.json", std::ios::binary) << report.Serialize();
    return passed;
}
}
