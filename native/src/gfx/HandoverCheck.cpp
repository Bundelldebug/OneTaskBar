// Between a window that draws a part itself and a picture over it that shows the same part: every frame the desktop
// compositor made meanwhile is read, and the half clear part may not be missing or doubled in any of them.
#include <d3d11.h>
#include <dxgi1_2.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <thread>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/MovingPicture.h"
#include "gfx/MovingPictureChecks.h"
#include "gfx/Sprite.h"
#include "gfx/Surface.h"

namespace otb {
namespace {
struct Seen {
    int frames = 0, skipped = 0, once = 0, missing = 0, twice = 0, other = 0, longest = 0;
};

// Reads one point of the primary display in every frame until told to stop.
class Watcher {
public:
    explicit Watcher(POINT at) : at(at) {
        Com<IDXGIFactory1> factory;
        Com<IDXGIAdapter> adapter;
        Com<IDXGIOutput> output;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY), &info);
        corner = {info.rcMonitor.left, info.rcMonitor.top};
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.PutVoid()))) return;
        for (UINT a = 0; !copy && SUCCEEDED(factory->EnumAdapters(a, adapter.Put())); ++a)
            for (UINT o = 0; !copy && SUCCEEDED(adapter->EnumOutputs(o, output.Put())); ++o) {
                DXGI_OUTPUT_DESC desc{};
                output->GetDesc(&desc);
                if (desc.Monitor != MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY)) continue;
                auto one = output.As<IDXGIOutput1>();
                if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, device.Put(), nullptr, context.Put()))) continue;
                if (one) one->DuplicateOutput(device.Get(), copy.Put());
            }
        D3D11_TEXTURE2D_DESC desc{1, 1, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
        if (device) device->CreateTexture2D(&desc, nullptr, pixel.Put());
    }
    bool Ready() const { return copy && pixel; }
    void Start(int once, int none, int both) {
        worker = std::thread([=, this] {
            int wrong = 0;
            while (!stop) {
                DXGI_OUTDUPL_FRAME_INFO info{};
                Com<IDXGIResource> resource;
                if (FAILED(copy->AcquireNextFrame(100, &info, resource.Put()))) continue;
                if (info.LastPresentTime.QuadPart) {
                    const LONG x = at.x - corner.x, y = at.y - corner.y;
                    const D3D11_BOX box{UINT(x), UINT(y), 0, UINT(x + 1), UINT(y + 1), 1};
                    context->CopySubresourceRegion(pixel.Get(), 0, 0, 0, 0, resource.As<ID3D11Texture2D>().Get(), 0, &box);
                    D3D11_MAPPED_SUBRESOURCE map{};
                    if (SUCCEEDED(context->Map(pixel.Get(), 0, D3D11_MAP_READ, 0, &map))) {
                        const int red = static_cast<const BYTE*>(map.pData)[2];
                        context->Unmap(pixel.Get(), 0);
                        ++seen.frames;
                        seen.skipped += int(info.AccumulatedFrames) - 1;
                        const auto like = [red](int value) { return std::abs(red - value) <= 4; };
                        ++(like(once) ? seen.once : like(none) ? seen.missing : like(both) ? seen.twice : seen.other);
                        wrong = like(once) ? 0 : wrong + int(info.AccumulatedFrames);
                        seen.longest = std::max(seen.longest, wrong);
                    }
                }
                copy->ReleaseFrame();
            }
        });
    }
    Seen Stop() {
        stop = true;
        if (worker.joinable()) worker.join();
        return seen;
    }
    ~Watcher() { Stop(); }

private:
    POINT at{}, corner{};
    Com<ID3D11Device> device;
    Com<ID3D11DeviceContext> context;
    Com<IDXGIOutputDuplication> copy;
    Com<ID3D11Texture2D> pixel;
    std::thread worker;
    std::atomic<bool> stop{false};
    Seen seen;
};
}  // namespace

void CheckHandover(const std::function<void(const wchar_t*, bool)>& check, const std::function<void(DWORD)>& pump) {
    constexpr int kSide = 60, kRounds = 60;
    constexpr float kGround = .2f, kClear = .5f;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY), &info);
    Surface window(L"handover", true);
    window.Place((info.rcWork.left + info.rcWork.right) / 2, (info.rcWork.top + info.rcWork.bottom) / 2, kSide, kSide);
    const auto part = [](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, kClear), brush.Put());
        if (brush) context->FillRectangle(D2D1::RectF(0, 0, kSide, kSide), brush.Get());
    };
    const auto paint = [&](bool itself) {
        window.Draw([&](ID2D1DeviceContext* context) {
            context->Clear(D2D1::ColorF(kGround, kGround, kGround));
            if (itself) part(context);
        });
    };
    window.SetInputArea(D2D1::RectF(0, 0, kSide / window.Scale(), kSide / window.Scale()));  // what a window that comes back is cut to
    paint(true);
    window.Show();
    pump(300);
    RECT at{};
    GetWindowRect(window.Handle(), &at);
    const float once = kGround + (1 - kGround) * kClear, both = once + (1 - once) * kClear;
    const auto run = [&](const char* name, const std::function<void(bool)>& show, bool inFrame) {
        Watcher watcher({(at.left + at.right) / 2, (at.top + at.bottom) / 2});
        if (!watcher.Ready()) {
            Log("pictures", std::string("handover ") + name + ": the display cannot be read");
            return Seen{};
        }
        watcher.Start(int(std::lround(once * 255)), int(std::lround(kGround * 255)), int(std::lround(both * 255)));
        for (int round = 0; round < kRounds; ++round)
            for (const bool on : {true, false}) {
                const auto turn = [&, on] { show(on), paint(!on); };
                if (inFrame) FrameClock::Instance().Run(&window, [&, turn](double) { turn(); return false; });
                else turn();
                pump(DWORD(23 + round % 7));
            }
        const auto seen = watcher.Stop();
        Log("pictures", std::string("handover ") + name + ": " + std::to_string(seen.frames) + " frames, " + std::to_string(seen.skipped) + " not read, right in " + std::to_string(seen.once) +
                            ", missing in " + std::to_string(seen.missing) + ", twice in " + std::to_string(seen.twice) + ", other " + std::to_string(seen.other) + ", longest wrong " + std::to_string(seen.longest));
        return seen;
    };
    const RECT all{0, 0, kSide, kSide};
    Sprite sprite;
    MovingPicture picture;
    if (!sprite.Make(window, kSide, kSide) || !picture.Make(window, kSide, kSide)) return check(L"Both kinds of picture can be made for a handover", false);
    sprite.Draw(0, all, part);
    sprite.Window(all);
    picture.Draw(part);
    picture.Window(all);
    pump(100);
    const auto old = run("sprite", [&](bool on) { sprite.Show(on); }, true);
    check(L"The frames can be read and a sprite is whole in all of them", old.once > kRounds && old.longest == 0);
    const auto moving = [&](bool on) { on ? picture.Show() : picture.Hide(); };
    static const char endless = 0;
    FrameClock::Instance().Run(&endless, [](double) { return true; });
    const auto frames = run("picture, in a frame", moving, true), message = run("picture, from a message", moving, false);
    FrameClock::Instance().Stop(&endless);
    const auto alone = run("picture, nothing else moving", moving, true);
    // One frame with both or neither cannot be seen, least of all as the light has the same colour in both.
    for (const auto& seen : {frames, message, alone}) check(L"The handover to a moving picture is wrong for one frame at most", seen.once > kRounds && seen.longest <= 1);
    // The window fades and comes back, and its picture with it. A black window lies under it.
    Surface below(L"below", true);
    below.Place(at.left, at.top, kSide, kSide);
    below.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0, 0, 0)); });
    below.Show();
    SetWindowPos(window.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    picture.Show(), paint(false);
    const auto red = [&] {
        pump(100);
        return int(ReadScreen(at)[size_t(kSide / 2) * kSide + kSide / 2] >> 16 & 255);
    };
    const int whole = red();
    // Not SetPresentation(0): that cuts the whole window away, and the picture with it either way.
    window.SetScenePresentation(.5f, true);
    const int half = red();
    window.SetScenePresentation(0, true);
    const int faded = red();
    window.SetScenePresentation(1, true);
    const int again = red();
    Log("pictures", "a window that fades: " + std::to_string(whole) + ", half " + std::to_string(half) + ", " + std::to_string(faded) + ", " + std::to_string(again));
    check(L"The picture fades and comes back with its window", std::abs(whole - int(std::lround(once * 255))) <= 4 && half > 2 && half < whole * 2 / 3 && faded <= 2 && again == whole);
}

}  // namespace otb
