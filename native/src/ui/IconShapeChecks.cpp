#include "ui/IconShape.h"
#include "ui/Material.h"
#include "ui/Draw.h"
#include "ui/Style.h"
#include "launcher/FolderIcon.h"
#include "shell/Icons.h"
#include "shell/IconLoader.h"
#include "shell/ExecutableIcon.h"
#include "shell/Pins.h"
#include "shell/DataStore.h"
#include "gfx/Surface.h"
#include "core/Json.h"
#include "core/Log.h"
#include "PanelProbe.h"

#include <filesystem>
#include <fstream>
#include <vector>

namespace otb {
namespace {
void Pump(DWORD milliseconds) {
    auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        Sleep(8);
    }
}
Com<ID2D1Bitmap> Hold(ID2D1Bitmap* bitmap) {
    if (bitmap)
        bitmap->AddRef();
    return Com<ID2D1Bitmap>(bitmap);
}
std::vector<BYTE> Pixels(ID2D1Bitmap* bitmap, int size) {
    std::vector<BYTE> pixels(size_t(size) * size * 4);
    auto image = iconshape::ReadBack(bitmap, size);
    if (!image || FAILED(image->CopyPixels(nullptr, size * 4, UINT(pixels.size()), pixels.data())))
        pixels.clear();
    return pixels;
}
Com<ID2D1Bitmap> Paint(ID2D1DeviceContext* context, int size, const std::function<void()>& body) {
    Com<ID2D1Bitmap1> image;
    auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
                                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(context->CreateBitmap(D2D1::SizeU(size, size), nullptr, 0, properties, image.Put())))
        return {};
    context->SetTarget(image.Get());
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    context->BeginDraw();
    context->Clear(D2D1::ColorF(0, 0, 0, 0));
    body();
    HRESULT done = context->EndDraw();
    context->SetTarget(nullptr);
    return SUCCEEDED(done) ? image.As<ID2D1Bitmap>() : Com<ID2D1Bitmap>();
}
}

namespace iconshape {
static void CheckIconCorners(auto& record, auto& context) {
    // A tile of the same size with tighter corners (as Antigravity's) is reshaped; our own outline is kept as it is.
    for (bool tight : {true, false}) {
        const int size = 128;
        auto drawn = Paint(context.Get(), size, [&] {
            Com<ID2D1SolidColorBrush> white;
            context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), white.Put());
            auto box = D2D1::RectF(0, 0, float(size), float(size));
            if (tight)
                context->FillRoundedRectangle(D2D1::RoundedRect(box, size * .3f, size * .3f), white.Get());
            else
                FillSquircle(context.Get(), box, white.Get());
        });
        auto source = drawn ? ReadBack(drawn.Get(), size) : Com<IWICBitmap>();
        auto themed = source ? Theme(context.Get(), source.Get(), size, L"fixture:tile", true) : Com<ID2D1Bitmap>();
        auto before = Pixels(drawn.Get(), size), after = Pixels(themed.Get(), size);
        // 9.4 % in along the diagonal: inside the tight corner, outside ours.
        size_t corner = (size_t(12) * size + 12) * 4 + 3;
        bool ready = before.size() > corner && after.size() == before.size();
        if (tight)
            record(L"A rounded square with tighter corners takes the squircle outline", ready && before[corner] > 200 && after[corner] < 60);
        else
            record(L"Artwork already in the squircle outline is left as it is", ready && before == after);
    }
}

static void CheckAutomaticFolder(auto& record, auto& context, auto& executable, auto& blue, auto& folder, auto& folders,
    bool& category) {
    folder.key = category ? L"folder:auto:fixture" : L"folder:fixture";
    for (int size : {40, 48, 80, 96}) {
        auto image = Paint(context.Get(), size, [&] {
            DrawFolderIcon(context.Get(), folder, D2D1::RectF(0, 0, float(size), float(size)), float(size) / 48);
        });
        auto pixels = Pixels(image.Get(), size);
        auto app = Pixels(blue.Get(), size);
        int folderMax = 0, mismatched = 0;
        for (size_t index = 3; index < pixels.size(); index += 4)
            folderMax = std::max(folderMax, int(pixels[index]));
        if (pixels.size() == app.size() && folderMax > 0) {
            for (size_t index = 3; index < pixels.size(); index += 4)
                if ((int(pixels[index]) * 4 > folderMax) != (app[index] > 63))
                    ++mismatched;
        } else {
            mismatched = size * size;
        }
        std::wstring title = (category ? L"Automatic" : L"Manual") + std::wstring(L" folder matches the app outline at ") + std::to_wstring(size) + L" px";
        record(title.c_str(), folderMax > 0 && mismatched < size * size * .04);
        if (size == 96) {
            StartTile populated = folder;
            for (auto& child : populated.children) {
                child.target = executable;
                child.executable = executable;
            }
            folders.push_back(Paint(context.Get(), size, [&] {
                DrawFolderIcon(context.Get(), populated, D2D1::RectF(0, 0, float(size), float(size)), 2);
            }));
        }
    }
}

static void CheckIconRequest(auto& record, auto& context, auto& executable) {
    auto* wic = Graphics::Instance().Wic();
    const auto initial = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    bool decoded = true;
    for (int i = 0; i < 64; ++i)
        decoded &= bool(ExecutableIcon(wic, executable, 32 + i));
    record(L"Repeated embedded icon decoding keeps GDI usage bounded",
           decoded && GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= initial + 3);
    // Use the actual shell loader. Repeated renders must share a decode and a single signal.
    HWND target = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    auto request = [&] { return Icons::Get(context.Get(), executable, 48, L"fixture:red", true, target); };
    auto waitReady = [&] {
        MSG message{};
        const auto until = GetTickCount64() + 4000;
        while (GetTickCount64() < until) {
            if (PeekMessageW(&message, target, Icons::kReady, Icons::kReady, PM_REMOVE))
                return true;
            Sleep(5);
        }
        return false;
    };
    const bool deferred = target && !request();
    for (int i = 0; i < 512 && target; ++i)
        request();
    const bool completed = deferred && waitReady();
    ID2D1Bitmap* loaded = completed ? request() : nullptr;
    MSG duplicate{};
    record(L"512 redraws share one async icon and one completion",
           loaded && request() == loaded && !PeekMessageW(&duplicate, target, Icons::kReady, Icons::kReady, PM_REMOVE));
    for (int round = 0; round < 16; ++round) {
        for (int pixels = 20; pixels < 80; ++pixels)
            icon_loader::Prefetch(executable, pixels);
        Icons::Clear();
    }
    record(L"Clearing queued decodes preserves later requests", target && !request() && waitReady() && request());
    icon_loader::Forget(target);
    DestroyWindow(target);
}

static void CaptureIconScene(auto& record, auto& red, auto& blue, auto& folders) {
    Surface scene(L"One TaskBar icon and folder checks", false);
    scene.Place(500, 250, 850, 320);
    scene.Draw([&](ID2D1DeviceContext* draw) {
        Com<ID2D1SolidColorBrush> ground;
        draw->CreateSolidColorBrush(D2D1::ColorF(.18f, .2f, .24f), ground.Put());
        draw->FillRectangle(D2D1::RectF(0, 0, 850, 320), ground.Get());
        std::vector<ID2D1Bitmap*> pictures{red.Get(), blue.Get(), folders.size() > 0 ? folders[0].Get() : nullptr,
                                        folders.size() > 1 ? folders[1].Get() : nullptr};
        const wchar_t* labels[] = {L"App identity A", L"App identity B", L"Manual folder", L"Automatic folder"};
        for (size_t index = 0; index < pictures.size(); ++index) {
            float left = 36 + float(index) * 200;
            if (pictures[index])
                draw->DrawBitmap(pictures[index], D2D1::RectF(left + 30, 60, left + 126, 156), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            draw::Label(draw, labels[index], 15, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                        D2D1::RectF(left, 180, left + 160, 220), D2D1::ColorF(1, 1, 1), false);
        }
    });
    scene.Show();
    Pump(150);
    record(L"Actual app and folder comparison screenshot saved", SaveProbeWindow(scene.Handle(), DataFolder() + L"\\icons-and-folders.png"));
    scene.Hide();
}

static void CheckMissingIcon(auto& record, auto& context, std::wstring& latePath, auto& executable, auto& red, auto& blue) {
    // Empty child images isolate the actual folder background from miniature artwork.
    StartTile folder;
    folder.key = L"folder:fixture";
    for (int child = 0; child < 9; ++child)
        folder.children.push_back(StartTile{});
    std::vector<Com<ID2D1Bitmap>> folders;
    for (bool category : {false, true}) {
        CheckAutomaticFolder(record, context, executable, blue, folder, folders, category);
    }
    {
        CaptureIconScene(record, red, blue, folders);
    }
    DeleteFileW(latePath.c_str());
    bool initiallyMissing = Icons::Get(context.Get(), latePath, 48) == nullptr;
    bool copied = CopyFileW(executable, latePath.c_str(), FALSE);
    bool boundedRetry = copied && Icons::Get(context.Get(), latePath, 48) == nullptr;
    Pump(1250);
    record(L"Idle dock receives a retry signal after sign-in", Icons::RefreshStale());
    record(L"A missing icon is retried after becoming available without clearing all icons",
           initiallyMissing && boundedRetry && Icons::Get(context.Get(), latePath, 48));
}

static void CheckUnthemed(Json& fixture, auto& record, auto& context, const wchar_t* executable, auto& red) {
    auto plainA = Icons::Get(context.Get(), executable, 64, L"fixture:red", false);
    auto plainB = Icons::Get(context.Get(), executable, 64, L"fixture:blue", false);
    record(L"Plain shell icons share their own unthemed cache", plainA && plainA == plainB && plainA != red.Get());
    auto plainPixels = Pixels(plainA, 64);
    auto originalIcon = Icons::Original(executable, 64);
    auto automatic = originalIcon ? Theme(context.Get(), originalIcon.Get(), 64, L"fixture:auto", true) : Com<ID2D1Bitmap>();
    record(L"Automatic theme produces a reusable app bitmap", bool(automatic));
    fixture.Set("SquircleIcons", Json::Of(false));
    bool disabled = data::Save(L"settings.json", fixture);
    Icons::Clear();
    auto off = Icons::Get(context.Get(), executable, 64, L"fixture:blue");
    record(L"Turning squircle off restores the original artwork", disabled && !plainPixels.empty() && Pixels(off, 64) == plainPixels);
    fixture.Set("SquircleIcons", Json::Of(true));
    record(L"Squircle fixture restored", data::Save(L"settings.json", fixture));
    Icons::Clear();
}

static void CheckAppIdentity(Json& fixture, auto& record, auto& context) {
    Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, context.Put());
    std::wstring latePath = LegacyDataFolder() + L"\\native-late-icon-fixture.exe";
    if (context) {
        wchar_t executable[MAX_PATH]{};
        GetModuleFileNameW(nullptr, executable, MAX_PATH);
        auto red = Hold(Icons::Get(context.Get(), executable, 64, L"fixture:red"));
        auto blue = Hold(Icons::Get(context.Get(), executable, 64, L"fixture:blue"));
        auto redAgain = Icons::Get(context.Get(), executable, 64, L"FIXTURE:RED");
        auto a = Pixels(red.Get(), 64), b = Pixels(blue.Get(), 64);
        size_t edge = (8 * 64 + 32) * 4;
        record(L"One executable keeps different per-app icon rules", a.size() > edge + 3 && b.size() > edge + 3 &&
               a[edge + 2] > a[edge] + 80 && b[edge] > b[edge + 2] + 80);
        record(L"The same identity ignoring case reuses its bitmap", red && redAgain == red.Get());
        CheckIconRequest(record, context, executable);
        CheckUnthemed(fixture, record, context, executable, red);
        CheckIconCorners(record, context);
        CheckMissingIcon(record, context, latePath, executable, red, blue);
        Icons::Clear();
        auto oldest = Hold(Icons::Get(context.Get(), executable, 48, L"fixture:cold"));
        Sleep(20);
        for (int i = 0; i < 180; ++i)
            Icons::Get(context.Get(), executable, 48, L"fixture:page" + std::to_wstring(i));
        Sleep(20);
        auto recent = Hold(Icons::Get(context.Get(), executable, 48, L"fixture:hot"));
        Icons::ReleaseIdle();
        auto reloaded = Hold(Icons::Get(context.Get(), executable, 48, L"fixture:cold"));
        record(L"Idle cache retains recent artwork and retires older pages",
               recent && oldest && Icons::Get(context.Get(), executable, 48, L"fixture:hot") == recent.Get() &&
               reloaded && reloaded.Get() != oldest.Get());
    } else {
        record(L"Own graphics context available", false);
    }
    Icons::Clear();
    DeleteFileW(latePath.c_str());
}

static void CheckIconRules(auto& record) {
    Json rules = Json::Array();
    for (auto [identity, color] : {std::pair{L"fixture:red", L"#EE2020"}, std::pair{L"fixture:blue", L"#2040EE"}}) {
        Json rule = Json::Object();
        rule.Set("Identity", Json::Of(std::wstring(identity)));
        rule.Set("Mode", Json::Of(2.0));
        rule.Set("Color", Json::Of(std::wstring(color)));
        rule.Set("ArtworkPercent", Json::Of(40.0));
        rules.Push(std::move(rule));
    }
    record(L"Per-app fixture rules saved", data::Save(L"icon-overrides\\icons.json", rules));
    ReloadRules();
    Icons::Clear();
}
}  // namespace iconshape

bool iconshape::Check() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto rulePath = std::filesystem::path(LegacyDataFolder()) / L"icon-overrides" / L"icons.json";
    bool hadRules = std::filesystem::exists(rulePath);
    Json originalRules = Json::ReadFile(rulePath.wstring());
    std::filesystem::create_directories(rulePath.parent_path());
    Json fixture = original;
    fixture.Set("SquircleIcons", Json::Of(true));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(ok));
        checks.Push(std::move(check));
        passed = passed && ok;
    };
    CheckIconRules(record);
    Com<ID2D1DeviceContext> context;
    CheckAppIdentity(fixture, record, context);
    bool restored = data::Save(L"settings.json", original);
    if (hadRules)
        restored = data::Save(L"icon-overrides\\icons.json", originalRules) && restored;
    else
        restored = DeleteFileW(rulePath.c_str()) && restored;
    ReloadRules();
    style::Reload();
    record(L"Isolated settings and icon rules restored", restored &&
           Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize() &&
           (hadRules ? Json::ReadFile(rulePath.wstring()).Serialize() == originalRules.Serialize() : !std::filesystem::exists(rulePath)));
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Actual shared-device bitmaps, per-identity cache and folder pixels; inert copy never executed; own window/data copy")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"icons.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
