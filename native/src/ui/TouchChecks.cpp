#include "ui/TouchChecks.h"
#include "ui/TouchInput.h"
#include "gfx/Surface.h"
#include "gfx/FrameClock.h"
#include "launcher/TileDrag.h"
#include "shell/DataStore.h"
#include "PanelProbe.h"
#include "core/Log.h"

#include <windowsx.h>
#include <filesystem>
#include <fstream>

namespace otb::input {

static void CheckHeldDrag(bool& passed, auto& record, Surface& surface, auto& touch, auto& mode, bool& tiles,
    bool& held, auto& drag, auto& feed, Json& layout) {
    for (const wchar_t* key : {L"test:touch:a", L"test:touch:b"}) {
        Json item = Json::Object();
        item.Set("Key", Json::Of(std::wstring(key)));
        layout.Push(std::move(item));
    }
    passed = data::Save(L"touch-layout.json", layout) && passed;
    tiles = true;
    mode = TouchScroll::Pixels;
    drag.Begin(L"touch-layout.json", L"", D2D1::RectF(0, 170, 480, 290), {});
    drag.Slot(L"test:touch:a", false, D2D1::RectF(20, 180, 100, 260));
    drag.Slot(L"test:touch:b", false, D2D1::RectF(200, 180, 280, 260));
    feed(WM_POINTERDOWN, 60, 220, 2000);
    feed(WM_POINTERUPDATE, 275, 220, 2450);
    record(L"Holding then moving starts the actual launcher tile drag", drag.Dragging());
    ULONGLONG until = GetTickCount64() + 100;
    while (GetTickCount64() < until) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active())
            FrameClock::Instance().Tick();
        Sleep(4);
    }
    SaveProbeScreen(DataFolder() + L"\\touch-drag.png");
    feed(WM_POINTERUP, 275, 220, 2500);
    Json after = Json::ReadFile(LegacyDataFolder() + L"\\touch-layout.json");
    record(L"Touch tile drop persists the reordered layout", after.Items().size() == 2 && after.Items()[0]["Key"].String() == L"test:touch:b" && !drag.Dragging());
    feed(WM_POINTERDOWN, 60, 220, 3000);
    feed(WM_POINTERUPDATE, 275, 220, 3450);
    feed(WM_POINTERCAPTURECHANGED, 275, 220, 3500);
    record(L"Cancelling an actual tile drag preserves the saved layout", !drag.Dragging() && after.Serialize() == Json::ReadFile(LegacyDataFolder() + L"\\touch-layout.json").Serialize());
    tiles = false;
    mode = TouchScroll::None;
    feed(WM_POINTERDOWN, 40, 40, 3600);
    surface.Hide();
    record(L"Hiding a touched surface releases its contact", !held && !touch->Active());
}

static bool SendHeldPointer(Surface& surface, int& moves, int& clicked, int& wheels, int& context, bool& held,
    bool& heldByTouch, bool& correctPoint, UINT& message, WPARAM& wParam, POINT& at) {
    if (message == WM_LBUTTONDOWN) {
        held = true;
        SetCapture(surface.Handle());
        return true;
    }
    if (message == WM_MOUSEMOVE && held) {
        ++moves;
        heldByTouch = LeftPressed();
        POINT point{};
        ClientToScreen(surface.Handle(), &at);
        PointerPosition(&point);
        correctPoint = correctPoint && point.x == at.x && point.y == at.y;
        return true;
    }
    if (message == WM_LBUTTONUP) {
        if (held)
            ++clicked;
        held = false;
        if (GetCapture() == surface.Handle())
            ReleaseCapture();
        return true;
    }
    if (message == WM_MOUSEWHEEL) {
        wheels += GET_WHEEL_DELTA_WPARAM(wParam);
        return true;
    }
    if (message == WM_RBUTTONUP) {
        ++context;
        return true;
    }
    return false;
}

static void MakeTouchSample(Surface& surface, auto& touch, UINT& message, int& x, int& y, ULONGLONG& time, UINT32& id,
    bool& primary, bool& cancelled) {
    POINT at{x, y};
    ClientToScreen(surface.Handle(), &at);
    POINTER_FLAGS flags = POINTER_FLAG_INCONTACT;
    if (primary)
        flags |= POINTER_FLAG_PRIMARY;
    if (cancelled)
        flags |= POINTER_FLAG_CANCELED;
    touch->Feed({message, id, flags, at, time});
}

static bool CheckSystemMouse(Json& checks, bool& passed, POINT& mouseBefore) {
    POINT mouseAfter{};
    GetCursorPos(&mouseAfter);
    Json report = Json::Object();
    report.Set("systemMouseMovedDuringCheck", Json::Of(mouseAfter.x != mouseBefore.x || mouseAfter.y != mouseBefore.y));
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("physicalTouchTested", Json::Of(false));
    std::ofstream(std::filesystem::path(DataFolder()) / L"touch-checks.json", std::ios::binary) << report.Serialize();
    Log("touch-test", passed ? "PASS" : "FAIL");
    return passed;
}

static void RouteTouchMessage(Surface& surface, int& cancels, int& moves, int& clicked, int& wheels, int& context,
    bool& held, bool& tiles, bool& heldByTouch, bool& correctPoint, auto& drag) {
    TileDrag::Host host;
    host.render = [] {};
    host.resetPresses = [&] { held = false; };
    host.changed = [](bool) {};
    host.scroll = [](float) {};
    host.draw = [](ID2D1DeviceContext* dc, const std::wstring&, const D2D1_RECT_F& rect) {
        Com<ID2D1SolidColorBrush> brush;
        dc->CreateSolidColorBrush(D2D1::ColorF(.25f, .55f, 1.f), brush.Put());
        dc->FillRoundedRectangle(D2D1::RoundedRect(rect, 16, 16), brush.Get());
    };
    drag.Bind(surface.Handle(), std::move(host));
    surface.OnMessage([&](UINT message, WPARAM w, LPARAM l, LRESULT&) {
        POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (message == WM_CANCELMODE) {
            held = false;
            ++cancels;
            drag.Cancel();
            if (GetCapture() == surface.Handle())
                ReleaseCapture();
            return true;
        }
        if (message == WM_CAPTURECHANGED) {
            drag.Cancel();
            return true;
        }
        if (tiles && (message == WM_LBUTTONDOWN || message == WM_MOUSEMOVE || message == WM_LBUTTONUP) &&
            drag.Pointer(message, float(at.x), float(at.y)))
            return true;
        return SendHeldPointer(surface, moves, clicked, wheels, context, held, heldByTouch, correctPoint, message, w, at);
    });
}

static void CheckSecondContact(auto& record, Surface& surface, auto& touch, auto& mode, int& clicked, int& context,
    int& wheels, bool& held, auto& feed) {
    feed(WM_POINTERUP, 600, 80, 370);
    feed(WM_POINTERDOWN, 40, 40, 400);
    feed(WM_POINTERDOWN, 80, 80, 410, 2, false);
    feed(WM_POINTERUP, 80, 80, 420, 2, false);
    record(L"A second contact cannot end the primary drag", touch->Active() && held);
    feed(WM_POINTERCAPTURECHANGED, 40, 40, 430);
    record(L"Lost pointer capture cancels without a click", !touch->Active() && !held && clicked == 2);
    feed(WM_POINTERDOWN, 40, 40, 500);
    feed(WM_POINTERUPDATE, 50, 50, 550, 0xFFFC, true, true);
    record(L"Cancelled pointer releases all input state", !touch->Active() && !held && GetCapture() != surface.Handle());
    feed(WM_POINTERDOWN, 40, 40, 600);
    feed(WM_POINTERUP, 40, 40, 1300);
    record(L"Press and hold opens context once without clicking", context == 1 && clicked == 2);
    mode = TouchScroll::Pages;
    wheels = 0;
    feed(WM_POINTERDOWN, 220, 80, 1400);
    feed(WM_POINTERUPDATE, 100, 80, 1450);
    feed(WM_POINTERUP, 100, 80, 1500);
    // A page for every 48 DIP of the 120 pixels fed, so the count follows the display's scale.
    int pages = int(120 / (GetDpiForWindow(surface.Handle()) / 96.0) / 48);
    record(L"Horizontal page swipes accumulate by distance", wheels == -pages * WHEEL_DELTA && clicked == 2);
}

static void DrawTouchSurface(Surface& surface) {
    surface.Draw([](ID2D1DeviceContext* dc) {
        Com<ID2D1SolidColorBrush> brush;
        dc->CreateSolidColorBrush(D2D1::ColorF(.92f, .95f, 1.f), brush.Put());
        dc->FillRectangle(D2D1::RectF(0, 0, 480, 320), brush.Get());
    });
}

static void CheckSingleTap(auto& record, Surface& surface, auto& touch, auto& mode, int& clicked, bool& held,
    auto& feed) {
    surface.Show();
    feed(WM_POINTERDOWN, 40, 40, 100);
    feed(WM_POINTERUP, 40, 40, 150);
    record(L"One tap produces one click and releases capture", clicked == 1 && !held && !touch->Active() && GetCapture() != surface.Handle());
    record(L"Ended contacts consume their remaining pointer notifications", touch->Message(WM_POINTERLEAVE, 0xFFFC, 0) && clicked == 1);
    record(L"Windows retains pointer activation and non-client behavior", !touch->Message(WM_POINTERACTIVATE, 0xFFFC, 0));
    mode = TouchScroll::Pixels;
    feed(WM_POINTERDOWN, 40, 160, 200);
    feed(WM_POINTERUPDATE, 40, 60, 250);
    feed(WM_POINTERUP, 40, 60, 280);
}

static void CheckVerticalPan(auto& record, auto& mode, int& wheels, int& clicked, int& cancels, int& moves, bool& held,
    bool& heldByTouch, bool& correctPoint, auto& feed) {
    record(L"Vertical pan scrolls and cancels the pending click", wheels < 0 && clicked == 1 && !held && cancels == 1);
    mode = TouchScroll::None;
    feed(WM_POINTERDOWN, 60, 80, 300);
    feed(WM_POINTERUPDATE, 600, 80, 340);
    record(L"Direct drag keeps the contact outside the client without a physical mouse button", moves > 0 && heldByTouch && correctPoint);
}

bool CheckTouch() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json checks = Json::Array();
    bool passed = true;
    auto record = [&](const wchar_t* name, bool valid) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(valid));
        checks.Push(std::move(row));
        passed = valid && passed;
    };
    POINT mouseBefore{};
    GetCursorPos(&mouseBefore);
    {
        Surface surface(L"One TaskBar touch checks", false);
        surface.Place(80, 100, 480, 320);
        auto* touch = TouchInput::For(surface.Handle());
        TouchScroll mode = TouchScroll::None;
        surface.TouchScroll([&] { return mode; });
        int clicked = 0, context = 0, wheels = 0, moves = 0, cancels = 0;
        bool held = false, heldByTouch = false, correctPoint = true, tiles = false;
        TileDrag drag;
        RouteTouchMessage(surface, cancels, moves, clicked, wheels, context, held, tiles, heldByTouch, correctPoint, drag);
        auto feed = [&](UINT message, int x, int y, ULONGLONG time, UINT32 id = 0xFFFC, bool primary = true, bool cancelled = false) {
            MakeTouchSample(surface, touch, message, x, y, time, id, primary, cancelled);
        };
        DrawTouchSurface(surface);
        CheckSingleTap(record, surface, touch, mode, clicked, held, feed);
        CheckVerticalPan(record, mode, wheels, clicked, cancels, moves, held, heldByTouch, correctPoint, feed);
        CheckSecondContact(record, surface, touch, mode, clicked, context, wheels, held, feed);

        Json layout = Json::Array();
        CheckHeldDrag(passed, record, surface, touch, mode, tiles, held, drag, feed, layout);
    }
    return CheckSystemMouse(checks, passed, mouseBefore);
}

}  // namespace otb::input
