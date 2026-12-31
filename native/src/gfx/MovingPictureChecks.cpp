// A MovingPicture beside a Sprite on the screen: the same picture at the same place has to look the same, on whole pixels
// and between them. The two go to the desktop compositor by different ways.
#include <cmath>
#include <string>
#include <vector>

#include "core/Log.h"
#include "gfx/MovingPicture.h"
#include "gfx/MovingPictureChecks.h"
#include "gfx/RunningLight.h"
#include "gfx/Sprite.h"
#include "gfx/Surface.h"
#include "gfx/ProbeScreen.h"

namespace otb {
constexpr int kLeast = 200;  // pixels that have to show the picture at all
static D2D1_MATRIX_3X2_F Transform(ID2D1DeviceContext* context) {
    D2D1_MATRIX_3X2_F now{};
    context->GetTransform(&now);
    return now;
}

std::vector<UINT32> ReadScreen(const RECT& area) {
    const int width = area.right - area.left, height = area.bottom - area.top;
    std::vector<UINT32> pixels(size_t(width) * height);
    HDC screen = probe_screen::Read(), copy = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ old = SelectObject(copy, bitmap);
    BitBlt(copy, 0, 0, width, height, screen, area.left, area.top, SRCCOPY);
    SelectObject(copy, old);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    GetDIBits(copy, bitmap, 0, UINT(height), pixels.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(copy);
    ReleaseDC(nullptr, screen);
    return pixels;
}

void CheckMovingPicture(const std::function<void(const wchar_t*, bool)>& check, const std::function<void(DWORD)>& pump) {
    constexpr int kSide = 48, kRoom = 16, kField = kSide + kRoom * 2;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY), &info);
    Surface window(L"pictures", true);
    window.Place((info.rcWork.left + info.rcWork.right) / 2 - kField, (info.rcWork.top + info.rcWork.bottom) / 2, kField * 2, kField);
    window.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(.2f, .2f, .2f)); });
    window.Show();
    const auto paint = [scale = window.Scale()](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(1, .5f, .1f), brush.Put());
        if (!brush) return;
        const float side = kSide / scale;
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(side * .1f, side * .2f, side * .9f, side * .7f), side * .1f, side * .1f), brush.Get());
        brush->SetColor(D2D1::ColorF(.3f, .8f, 1, .6f));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(side * .5f, side * .5f), side * .2f, side * .3f), brush.Get());
    };
    Sprite sprite;
    MovingPicture picture;
    const RECT left{0, 0, kField, kField}, right{kField, 0, kField * 2, kField};
    if (!sprite.Make(window, kSide, kSide) || !picture.Make(window, kSide, kSide)) return check(L"Both kinds of moving picture can be made", false);
    sprite.Draw(0, {0, 0, kSide, kSide}, paint);
    picture.Draw(paint);
    sprite.Window(left);
    picture.Window(right);
    sprite.Show(true);
    picture.Show();
    // The largest difference of a channel between the two halves of the window.
    const auto differs = [&](const char* name, int least = kLeast) {
        pump(40);
        RECT at{};
        GetWindowRect(window.Handle(), &at);
        const auto seen = ReadScreen(at);
        int most = 0, shows = 0;
        for (int y = 0; y < kField; ++y)
            for (int x = 0; x < kField; ++x) {
                const UINT32 a = seen[size_t(y) * kField * 2 + x], b = seen[size_t(y) * kField * 2 + x + kField];
                if (std::abs(int(a & 255) - int(a >> 16 & 255)) > 16) ++shows;
                for (int shift : {0, 8, 16}) most = std::max(most, std::abs(int(a >> shift & 255) - int(b >> shift & 255)));
            }
        Log("pictures", std::string(name) + ": " + std::to_string(shows) + " pixels, differ by at most " + std::to_string(most));
        return shows < least ? 255 : most;
    };
    constexpr int kSame = 2;  // of 255: rounding in the compositor's own blending
    const auto move = [&](float x, float y) { sprite.Move(0, x, y), picture.Move(x, y); };
    move(kRoom, kRoom);
    check(L"On whole pixels a moving picture is the sprite's", differs("whole") <= kSame);
    move(kRoom + .37f, kRoom);
    check(L"Between two pixels it is the sprite's", differs("between") <= kSame);
    move(kRoom + 3.5f, kRoom + .25f);
    check(L"Between four pixels it is the sprite's", differs("between four") <= kSame);
    move(kRoom, kRoom);
    // The light along a chip at each scale Windows offers: a bar 2.5 high with round ends, cut by a track of the same shape
    // whose edges are on pixels and between them. The sprite it was and the running light, both against the same shape
    // drawn by Direct2D where it stands: the light may not be further from that than the sprite.
    constexpr float kLight = 20;
    picture.Close();
    window.Place((info.rcWork.left + info.rcWork.right) / 2 - kField, (info.rcWork.top + info.rcWork.bottom) / 2, kField * 3, kField);
    double wasOff = 0, isOff = 0;
    int wasMost = 0, isMost = 0, places = 0;
    for (const float dpi : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f, 3.f})
        for (const float edge : {0.f, .3f, .5f, .8f}) {
            const float high = 2.5f * dpi, round = 1.25f * dpi, top = kRoom * 2 + edge;
            const auto track = D2D1::RectF(kRoom + edge, top, float(kField - kRoom) - edge, top + high);
            const auto over = [](const D2D1_RECT_F& box, float x) { return D2D1::RectF(box.left + x, box.top, box.right + x, box.bottom); };
            const D2D1_COLOR_F colour = D2D1::ColorF(1, .5f, .1f);
            sprite.Draw(0, {0, 0, kSide, kSide}, [&](ID2D1DeviceContext* context) {
                Com<ID2D1SolidColorBrush> brush;
                context->SetTransform(D2D1::Matrix3x2F::Scale(1 / window.Scale(), 1 / window.Scale()) * Transform(context));
                context->CreateSolidColorBrush(colour, brush.Put());
                if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0, edge, kLight, edge + high), round, round), brush.Get());
            });
            Com<ID2D1RoundedRectangleGeometry> ends;
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(track, round, round), ends.Put());
            sprite.Window({kRoom, kRoom * 2, kField - kRoom, LONG(std::ceil(track.bottom))}, ends.Get());
            RunningLight light;
            if (!light.Make(window, over(track, kField), kLight, colour)) return check(L"A running light can be made", false);
            light.Show();
            const float wide = track.right - track.left;
            for (const float x : {-kLight + .7f, -kLight + round, -kLight / 2, .4f, 13.7f, wide - kLight - .6f, wide - kLight / 2, wide - round, wide - .7f}) {
                window.Draw([&](ID2D1DeviceContext* context) {
                    context->Clear(D2D1::ColorF(.2f, .2f, .2f));
                    const auto there = over(track, kField * 2);
                    running_light::Fill(context, D2D1::RectF(there.left + x, there.top, there.left + x + kLight, there.bottom), there, round, colour, window.Scale());
                });
                sprite.Move(0, edge + x, 0);
                light.Move(x);
                pump(40);
                RECT at{};
                GetWindowRect(window.Handle(), &at);
                const auto seen = ReadScreen(at);
                for (int y = 0; y < kField; ++y)
                    for (int column = 0; column < kField; ++column) {
                        const auto channel = [&](int part) { return int(seen[size_t(y) * kField * 3 + size_t(column) + size_t(part) * kField] >> 16 & 255); };
                        const int was = std::abs(channel(0) - channel(2)), is = std::abs(channel(1) - channel(2));
                        wasOff += was;
                        isOff += is;
                        wasMost = std::max(wasMost, was);
                        isMost = std::max(isMost, is);
                    }
                ++places;
            }
        }
    char text[200];
    std::snprintf(text, sizeof(text), "light in %d places, off Direct2D's own drawing: sprite %.1f a place, at most %d; running light %.1f, at most %d", places, wasOff / places, wasMost,
                  isOff / places, isMost);
    Log("pictures", text);
    check(L"The running light is as true to its shape as the sprite was", places > 0 && wasOff > 0 && isOff <= wasOff && isMost <= wasMost);
}
}  // namespace otb
