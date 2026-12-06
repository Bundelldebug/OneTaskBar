#include "launcher/BudsPopup.h"
#include "system/NotificationImages.h"
#include "system/BudsModel.h"
#include "desktop/WidgetTiles.h"
#include "gfx/FrameClock.h"
#include "core/Log.h"
#include "core/Json.h"
#include "PanelProbe.h"

#include <filesystem>
#include <fstream>
#include <vector>

namespace otb {
namespace {
void Advance(DWORD milliseconds) {
    auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(6);
    }
}
bool PictureFile(const std::wstring& path, UINT width, UINT height) {
    std::vector<BYTE> pixels(size_t(width) * height * 4, 255);
    for (UINT y = 0; y < height; ++y)
        for (UINT x = 0; x < width; ++x) {
            size_t at = (size_t(y) * width + x) * 4;
            int band = int(x * 3 / width);
            pixels[at] = band == 2 ? 255 : 0;
            pixels[at + 1] = band == 1 ? 255 : 0;
            pixels[at + 2] = band == 0 ? 255 : 0;
        }
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmap> image;
    Com<IWICStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    return SUCCEEDED(wic->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppPBGRA, width * 4, UINT(pixels.size()), pixels.data(), image.Put())) &&
           SUCCEEDED(wic->CreateStream(stream.Put())) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) &&
           SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(frame.Put(), nullptr)) &&
           SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->WriteSource(image.Get(), nullptr)) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}
COLORREF At(Surface& surface, float x, float y) {
    RECT box{};
    GetWindowRect(surface.Handle(), &box);
    HDC screen = GetDC(nullptr);
    COLORREF value = GetPixel(screen, box.left + int(x * surface.Scale()), box.top + int(y * surface.Scale()));
    ReleaseDC(nullptr, screen);
    return value;
}
}

bool BudsPopup::Check() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    bool passed = true;
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json item = Json::Object();
        item.Set("name", Json::Of(std::wstring(name)));
        item.Set("passed", Json::Of(ok));
        checks.Push(std::move(item));
        passed = passed && ok;
    };
    for (const wchar_t* name : {L"Galaxy Buds3 Pro", L"갤럭시 버즈3 프로", L"LE_Galaxy Buds3 Pro"})
        record(name, BudsModelName(name) == L"Buds3Pro");
    for (const wchar_t* name : {L"Galaxy Buds On", L"BudsAble", L"갤럭시 버즈 온", L"버즈 에이블", L"Headphones (Galaxy Buds On)", L"헤드폰 (갤럭시 버즈 온)", L"Galaxy Buds On (Hands-Free)"})
        record(name, BudsModelName(name) == L"BudsOn");
    record(L"Onyx is not the On model", BudsModelName(L"Galaxy Buds Onyx") != L"BudsOn");
    bool modelAvailable = false;
    {
        BudsPopup card;
        card.Probe();
        Advance(2600);
        modelAvailable = bool(card.picture);
        auto retained = card.modelBitmap.Get();
        card.Paint();
        record(L"Existing model bitmap is reused between paints", !modelAvailable || (retained && card.modelBitmap.Get() == retained));
        record(L"Model popup picture saved", SaveProbeScreen(DataFolder() + L"\\native-buds-model.png"));
        card.Hide(false);
        for (bool tall : {false, true}) {
            std::wstring path = DataFolder() + (tall ? L"\\buds-tall.png" : L"\\buds-wide.png");
            record(L"Synthetic marked image saved", PictureFile(path, tall ? 120 : 480, tall ? 480 : 120));
            std::wstring xml = L"<toast><visual><binding><image placement=\"appLogoOverride\" src=\"" + path +
                               L"\"/><image placement=\"hero\" src=\"" + path + L"\"/></binding></visual></toast>";
            Info info;
            info.name = L"Galaxy Buds3 Pro";
            info.detail = L"연결됨 · 배터리 99%";
            info.native = true;
            info.source.picture = notification_images::ReadXml(L"fixture!App", xml, &info.source.artwork);
            UINT w = 0, h = 0, thumbWidth = 0, thumbHeight = 0;
            if (info.source.artwork)
                info.source.artwork->GetSize(&w, &h);
            if (info.source.picture)
                info.source.picture->GetSize(&thumbWidth, &thumbHeight);
            record(tall ? L"Tall original is kept beside the unchanged square icon" : L"Wide original is kept beside the unchanged square icon",
                   w == (tall ? 120u : 480u) && h == (tall ? 480u : 120u) && thumbWidth > 0 && thumbWidth == thumbHeight);
            card.Present(info);
            Advance(2600);
            float inset = tall ? 17.f : 130.f;
            float middle = card.width / 2, y = card.headerHeight + card.heroHeight / 2;
            auto left = At(*card.surface, middle - inset, y), right = At(*card.surface, middle + inset, y);
            record(tall ? L"Tall image keeps both authored edges on screen" : L"Wide image keeps both authored edges on screen",
                   GetRValue(left) > 200 && GetBValue(left) < 60 && GetBValue(right) > 200 && GetRValue(right) < 60);
            record(L"Rich image fits below the header without changing its aspect", card.headerHeight == 82 &&
                   card.heroHeight == (tall ? 180.f : 78.f) && card.height == card.headerHeight + card.heroHeight + 12);
            auto bitmap = card.heroBitmap.Get();
            card.Paint();
            record(L"Rich bitmap is reused between paints", bitmap && bitmap == card.heroBitmap.Get());
            record(L"Rich popup screenshot saved", SaveProbeScreen(DataFolder() + (tall ? L"\\native-buds-rich-tall.png" : L"\\native-buds-rich-wide.png")));
            card.Hide(false);
            record(L"Hidden popup releases images and entrance clocks", !card.heroBitmap && !card.modelBitmap && !card.picture &&
                   !card.current.source.artwork && !FrameClock::Instance().Running(&card));
        }
    }
    bool widgets = WidgetTile::CheckBuds();
    record(L"Actual battery widget pictures pass", widgets);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("modelArtworkAvailable", Json::Of(modelAvailable));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Actual XML/file decoder, wide and tall original edges, own windows/data copy; no notification consent or hardware change")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"buds-window.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
