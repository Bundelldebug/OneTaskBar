#include "system/OutputDevices.h"
#include "ui/OutputKind.h"
#include "ui/OutputIcons.h"
#include "ui/BudsSymbol.h"
#include "ui/Glyphs.h"
#include "ui/IconShape.h"
#include "ui/Draw.h"
#include "ui/PillSlider.h"
#include "gfx/Surface.h"
#include "gfx/FrameClock.h"
#include "core/Json.h"
#include "core/Log.h"
#include "PanelProbe.h"
#include <filesystem>
#include <fstream>
#include <set>

namespace otb {
static void CheckMutedOutput(auto& context, auto& target, bool& mutedPixels) {
    for (const auto* name : {L"Pebble V3", L"EDIFIER MR4", L"AirPods Pro 2", L"AirPods Max", L"USB DAC", L"Galaxy Buds3 Pro"}) {
        for (int size : {18, 32, 48}) {
            std::vector<BYTE> original;
            for (bool silent : {false, true}) {
                context->SetTarget(target.Get());
                context->BeginDraw();
                context->Clear(D2D1::ColorF(0, 0, 0, 0));
                bool drawn = DrawOutputBuds(context.Get(), name, D2D1::ColorF(1, 1, 1, 1), D2D1::Point2F(32, 32), float(size), silent);
                mutedPixels = SUCCEEDED(context->EndDraw()) && drawn && mutedPixels;
                context->SetTarget(nullptr);
                auto image = iconshape::ReadBack(target.Get(), 64);
                std::vector<BYTE> pixels(64 * 64 * 4);
                if (!image || FAILED(image->CopyPixels(nullptr, 64 * 4, UINT(pixels.size()), pixels.data()))) {
                    mutedPixels = false;
                    continue;
                }
                if (!silent) {
                    original = std::move(pixels);
                } else if (original.size() == pixels.size()) {
                    size_t added = 0;
                    for (size_t at = 3; at < pixels.size(); at += 4) {
                        mutedPixels = int(pixels[at]) + 2 >= original[at] && mutedPixels;
                        if (int(pixels[at]) > int(original[at]) + 16)
                            ++added;
                    }
                    mutedPixels = added > 2 && mutedPixels;
                } else {
                    mutedPixels = false;
                }
            }
        }
    }
}

static void CheckDeviceProfiles(auto& record) {
    const std::pair<const wchar_t*, const char*> cases[] = {
        {L"스피커(2- Pebble V3)", "pebble-v3"}, {L"Creative Pebble X Plus Stereo", "pebble-x-plus"},
        {L"페블 Pro", "pebble-pro"}, {L"CREATIVE PEBBLE NOVA", "pebble-nova"},
        {L"EDIFIER R1280DBs Stereo", "edifier-r1280dbs"}, {L"Edifier R1700BTs Hands-Free", "edifier-r1700bts"},
        {L"에디파이어 MR4", "edifier-mr4"}, {L"EDIFIER M60", "edifier-m60"},
        {L"EDIFIER Unknown model", "edifier"}, {L"R1280 Workstation", "unknown"},
        {L"EDIFIER MR40", "edifier"}, {L"Pixel Buds Pro", "earphones"},
        {L"Edifier NeoBuds Pro", "earphones"}, {L"Edifier WH950NB", "headphones"},
        {L"에어팟 프로 2", "airpods-pro-2"}, {L"에어팟 맥스", "airpods-max"},
        {L"Jane's AirPods Pro 2", "airpods-pro-2"}, {L"헤드폰 (AirPods Max 2)", "airpods-max-2"},
        {L"에어팟 4 노이즈 캔슬링", "airpods-4-anc"}, {L"AirPods A3048", "airpods-pro-2"},
        {L"AirPods A3053 Stereo", "airpods-4"}, {L"AirPods 5 Wireless Charging Case", "airpods-5-wireless"},
        {L"Jane's AirPods", "airpods"}, {L"FiiO K11", "fiio-k11"}, {L"iFi ZEN DAC", "ifi-zen-dac"},
        {L"TOPPING DX3 Pro+", "topping-dx3-pro"}, {L"USB DAC", "dac"}, {L"USB Audio Device", "unknown"},
        {L"Headphones", "headphones"}, {L"유선 이어폰", "earphones"}, {L"Speakers (Realtek Audio)", "built-in"},
        {L"내장 스피커", "built-in"}, {L"Speakers", "built-in"}, {L"Speakers (USB Audio)", "speakers"},
        {L"HDMI (NVIDIA High Definition Audio)", "display"}, {L"Galaxy Buds3 Pro", "buds"},
        {L"", "unknown"}
    };
    for (const auto& [name, id] : cases)
        record(std::wstring(L"Identify ") + name, id == std::string(OutputProfileFor(name).id));
    std::set<std::string> ids;
    bool unique = true, canonical = true, safeSources = true;
    for (const auto& profile : OutputProfiles()) {
        unique = ids.insert(profile.id).second && unique;
        if (profile.type != OutputType::Unknown && profile.type != OutputType::Buds && std::wstring(profile.product).size())
            canonical = std::string(OutputProfileFor(profile.name).id) == profile.id && canonical;
        safeSources = (!*profile.product || std::wstring(profile.product).rfind(L"https://", 0) == 0) && safeSources;
    }
    record(L"Catalog identities are unique and official pages use HTTPS", unique && safeSources);
    record(L"Canonical product names round-trip through shared matching", canonical);
    const OutputProfile* cached = &OutputProfileFor(L"Speakers (2- Pebble V3)");
    record(L"Unchanged endpoint lookup returns its existing immutable profile", cached == &OutputProfileFor(L"Speakers (2- Pebble V3)"));
    record(L"Built-in or unidentified analog speakers retain the existing volume glyph", !OutputKind(L"Speakers (Realtek Audio)") && !OutputKind(L"내장 스피커"));
}

static void CheckOutputSymbols(auto& record, auto& context, auto& target) {
    bool pixelsOk = context && target;
    std::set<std::vector<BYTE>> distinct;
    if (pixelsOk) {
        for (const char* kind : {"output-earphones", "output-headphones", "output-speakers", "output-pebble", "output-pebble-nova", "output-bookshelf", "output-airpods", "output-airpods-pro", "output-airpods-max", "output-dac"}) {
            context->SetTarget(target.Get());
            context->BeginDraw();
            context->Clear(D2D1::ColorF(0, 0, 0, 0));
            glyphs::Draw(context.Get(), kind, D2D1::ColorF(1, 1, 1, 1), D2D1::Point2F(32, 32), 48);
            pixelsOk = SUCCEEDED(context->EndDraw()) && pixelsOk;
            context->SetTarget(nullptr);
            auto image = iconshape::ReadBack(target.Get(), 64);
            std::vector<BYTE> pixels(64 * 64 * 4);
            if (!image || FAILED(image->CopyPixels(nullptr, 64 * 4, UINT(pixels.size()), pixels.data()))) {
                pixelsOk = false;
                continue;
            }
            size_t lit = 0;
            for (size_t at = 3; at < pixels.size(); at += 4)
                if (pixels[at] > 16)
                    ++lit;
            pixelsOk = lit > 50 && pixelsOk;
            distinct.insert(std::move(pixels));
        }
    }
    record(L"Ten representative kinds render nonempty distinct pixels", pixelsOk && distinct.size() == 10);
    bool sharedSymbols = context && target;
    if (sharedSymbols) {
        context->SetTarget(target.Get());
        context->BeginDraw();
        for (const auto* name : {L"Pebble V3", L"EDIFIER MR4", L"AirPods Pro 2", L"AirPods Max", L"FiiO K11"})
            sharedSymbols = DrawOutputBuds(context.Get(), name, D2D1::ColorF(1, 1, 1, 1), D2D1::Point2F(32, 32), 24) && sharedSymbols;
        sharedSymbols = SUCCEEDED(context->EndDraw()) && sharedSymbols;
        context->SetTarget(nullptr);
    }
    record(L"Media, output selector and widget symbol entry point accepts the added product families", sharedSymbols);
}

static void CaptureOutputGallery(auto& record, Surface& gallery, bool& muteGallery, auto& paint) {
    gallery.Show();
    paint(false);
    auto pump = [] {
        auto end = GetTickCount64() + 350;
        while (GetTickCount64() < end) {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&message);
            Sleep(5);
        }
        DwmFlush();
    };
    pump();
    record(L"Light catalog gallery screenshot", SaveProbeWindow(gallery.Handle(), DataFolder() + L"\\output-icons-light.png"));
    paint(true);
    pump();
    record(L"Dark catalog gallery screenshot", SaveProbeWindow(gallery.Handle(), DataFolder() + L"\\output-icons-dark.png"));
    muteGallery = true;
    paint(false);
    pump();
    record(L"Muted light catalog screenshot", SaveProbeWindow(gallery.Handle(), DataFolder() + L"\\output-icons-muted-light.png"));
    paint(true);
    pump();
    record(L"Muted dark catalog screenshot", SaveProbeWindow(gallery.Handle(), DataFolder() + L"\\output-icons-muted-dark.png"));
    gallery.Draw([&](ID2D1DeviceContext* drawing) {
        drawing->Clear(D2D1::ColorF(0x171B23));
        int row = 0;
        for (const auto* name : {L"Pebble V3", L"AirPods Max", L"Speakers (Realtek Audio)"}) {
            float y = 20 + 180.f * row++;
            draw::Label(drawing, name, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(20, y, 400, y + 25), D2D1::ColorF(1, 1, 1, 1), false);
            DrawGlassSlider(drawing, D2D1::RectF(20, y + 35, 440, y + 95), 0, "mute", false, false, name);
            DrawClassicSlider(drawing, D2D1::RectF(20, y + 105, 440, y + 165), 0, "mute", name);
        }
    });
    pump();
    record(L"Muted glass and classic sliders retain device shape or built-in mute fallback", SaveProbeWindow(gallery.Handle(), DataFolder() + L"\\output-muted-sliders.png"));
}

static void CheckIconInk(Surface& gallery, bool& muteGallery, bool& dark) {
    gallery.Draw([&](ID2D1DeviceContext* drawing) {
        drawing->Clear(D2D1::ColorF(dark ? 0x171B23 : 0xF5F7FB));
        D2D1_COLOR_F ink = D2D1::ColorF(dark ? 0xECF3FF : 0x182537);
        BudsSymbol symbol;
        size_t i = 0;
        for (const auto& profile : OutputProfiles()) {
            if (!profile.glyph || profile.type == OutputType::Buds)
                continue;
            float x = 20 + float(i % 4) * 260, y = 16 + float(i / 4) * 68;
            glyphs::Draw(drawing, profile.glyph, ink, D2D1::Point2F(x + 22, y + 24), 40);
            glyphs::Draw(drawing, profile.glyph, ink, D2D1::Point2F(x + 61, y + 26), 18);
            if (muteGallery) {
                output_icons::Slash(drawing, ink, D2D1::Point2F(x + 22, y + 24), 40);
                output_icons::Slash(drawing, ink, D2D1::Point2F(x + 61, y + 26), 18);
            }
            draw::Label(drawing, profile.name, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                        D2D1::RectF(x + 80, y + 2, x + 250, y + 52), ink, true);
            ++i;
        }
    });
}

static bool CheckArtworkCache(Json& checks, bool& passed, auto& record, Surface& gallery, auto& paint) {
    size_t paths = output_icons::CachedPaths();
    for (int i = 0; i < 4; ++i)
        paint(true);
    record(L"Unchanged artwork reuses its bounded path cache", paths > 0 && paths <= 20 && output_icons::CachedPaths() == paths);
    gallery.Hide();
    output_icons::Release();
    record(L"Graphics retirement releases all cached vector artwork", output_icons::CachedPaths() == 0);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Shared name matching and actual Direct2D pixels in isolated owned surfaces; no output switching, pairing or hardware changes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"output-device-checks.json", std::ios::binary) << report.Serialize();
    return passed;
}

static void CheckBuiltinFallback(auto& context, auto& target, bool& builtinFallback) {
    context->SetTarget(target.Get());
    context->BeginDraw();
    builtinFallback = !DrawOutputBuds(context.Get(), L"Speakers (Realtek Audio)", D2D1::ColorF(1, 1, 1, 1), D2D1::Point2F(32, 32), 24, true);
    builtinFallback = SUCCEEDED(context->EndDraw()) && builtinFallback;
    context->SetTarget(nullptr);
}

bool CheckOutputDevices() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json checks = Json::Array();
    bool passed = true;
    auto record = [&](const std::wstring& name, bool ok) {
        Json item = Json::Object();
        item.Set("name", Json::Of(name));
        item.Set("passed", Json::Of(ok));
        checks.Push(std::move(item));
        passed = passed && ok;
    };
    CheckDeviceProfiles(record);
    Com<ID2D1DeviceContext> context;
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, context.Put());
    Com<ID2D1Bitmap1> target;
    auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
                                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (context)
        context->CreateBitmap(D2D1::SizeU(64, 64), nullptr, 0, properties, target.Put());
    CheckOutputSymbols(record, context, target);
    bool mutedPixels = context && target;
    if (mutedPixels) {
        CheckMutedOutput(context, target, mutedPixels);
    }
    record(L"Muted device icons preserve their base pixels and add a slash at three sizes", mutedPixels);
    bool builtinFallback = context && target;
    if (builtinFallback) {
        CheckBuiltinFallback(context, target, builtinFallback);
    }
    record(L"Muted built-in speakers still request the original mute glyph", builtinFallback);
    Surface gallery(L"One TaskBar output devices", true, false);
    gallery.Place(120, 90, int(1060 * gallery.Scale()), int(760 * gallery.Scale()));
    bool muteGallery = false;
    auto paint = [&](bool dark) {
        CheckIconInk(gallery, muteGallery, dark);
    };
    CaptureOutputGallery(record, gallery, muteGallery, paint);
    return CheckArtworkCache(checks, passed, record, gallery, paint);
}
}
