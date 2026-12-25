#include "dock/PinnedTrayView.h"
#include "ui/Tip.h"
#include "ui/Draw.h"
#include "ui/Loc.h"
#include "ui/TrayArtwork.h"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace otb {
PinnedTrayView::~PinnedTrayView() { Detach(); }
void PinnedTrayView::Attach(HWND host, std::shared_ptr<PinnedTraySource> value) {
    if (window == host && source == value)
        return;
    Detach();
    window = host;
    source = std::move(value);
    if (source)
        source->Subscribe(window);
    Update();
}
void PinnedTrayView::Detach() {
    Cancel();
    if (source)
        source->Unsubscribe(window);
    source.reset();
    if (tip)
        DestroyWindow(tip);
    tip = nullptr;
    window = nullptr;
    items.clear();
    artwork.clear();
    device.Reset();
    hoverBrush.Reset();
    slots = 0;
}
bool PinnedTrayView::Update() {
    auto next = source ? source->Items() : std::vector<PinnedTrayItem>();
    if (next == items)
        return false;
    std::vector<Art> kept(next.size());
    for (size_t i = 0; i < next.size(); ++i)
        for (size_t j = 0; j < items.size(); ++j)
            if (next[i].key == items[j].key && next[i].image == items[j].image) {
                kept[i] = artwork[j];
                break;
            }
    Cancel();
    items = std::move(next);
    artwork = std::move(kept);
    return true;
}
float PinnedTrayView::Layout(float at, float available, bool side, float across) {
    start = at;
    vertical = side;
    cross = across;
    slots = std::min<int>(int(items.size()), std::max(0, int(available / 24)));
    return Length();
}
D2D1_RECT_F PinnedTrayView::Cell(int index, float shift) const {
    float at = start + index * 24 + shift;
    return vertical ? D2D1::RectF(0, at, cross, at + 24) : D2D1::RectF(at, 0, at + 24, cross);
}
int PinnedTrayView::Hit(float x, float y) const {
    float at = (vertical ? y : x) - start, across = vertical ? x : y;
    return at >= 0 && at < Length() && across >= 0 && across < cross ? int(at / 24) : -1;
}
void PinnedTrayView::DrawTrayArtwork(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& shift) {
    for (int i = 0; i < slots; ++i) {
        auto cell = Cell(i, shift);
        D2D1_POINT_2F centre = D2D1::Point2F((cell.left + cell.right) / 2, (cell.top + cell.bottom) / 2);
        if (i == hover || i == down)
            context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(centre.x - 11, centre.y - 10, centre.x + 11, centre.y + 10), 7, 7), hoverBrush.Get());
        if (HasMore() && i == slots - 1) {
            draw::Label(context, L"···", 15, DWRITE_FONT_WEIGHT_BOLD, Align::Center, cell, ink, false);
            continue;
        }
        auto& art = artwork[size_t(i)];
        const auto& image = items[size_t(i)].image;
        if (art.neutral && (ink.r != art.ink.r || ink.g != art.ink.g || ink.b != art.ink.b))
            art.bitmap.Reset();
        if (!art.bitmap && image.width) {
            art.neutral = tray_art::Neutral(image);
            art.bitmap = tray_art::Bitmap(context, image, ink);
            if (art.bitmap)
                ++builds;
            art.ink = ink;
        }
        if (art.bitmap) {
            float size = cross <= 26 ? 16.f : 18.f;
            float factor = size / std::max(image.width, image.height), w = image.width * factor, h = image.height * factor;
            context->DrawBitmap(art.bitmap.Get(), D2D1::RectF(centre.x - w / 2, centre.y - h / 2, centre.x + w / 2, centre.y + h / 2),
                                i == down ? .6f : 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            draw::Label(context, L"•", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, cell, ink, false);
        }
    }
}

void PinnedTrayView::Draw(ID2D1DeviceContext* context, D2D1_COLOR_F ink, float shift) {
    Com<ID2D1Device> native;
    context->GetDevice(native.Put());
    auto identity = native.As<IUnknown>();
    if (identity.Get() != device.Get()) {
        device = std::move(identity);
        artwork.assign(items.size(), Art{});
        hoverBrush.Reset();
    }
    if (!hoverBrush)
        context->CreateSolidColorBrush(D2D1::ColorF(ink.r, ink.g, ink.b, .12f), hoverBrush.Put());
    else
        hoverBrush->SetColor(D2D1::ColorF(ink.r, ink.g, ink.b, .12f));
    DrawTrayArtwork(context, ink, shift);
}
void PinnedTrayView::Cancel() {
    bool held = down >= 0;
    down = hover = -1;
    heldKey.clear();
    Tip(-1);
    // The capture may belong to a press the host started; only give back our own.
    if (held && window && GetCapture() == window)
        ReleaseCapture();
}
void PinnedTrayView::Tip(int index) {
    if (!window)
        return;
    if (index < 0) {
        if (tip)
            SendMessageW(tip, TTM_POP, 0, 0);
        return;
    }
    tipText = HasMore() && index == slots - 1 ? loc::T(L"시스템 트레이") : items[size_t(index)].name;
    TOOLINFOW info{sizeof(info)};
    info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd = window;
    info.uId = reinterpret_cast<UINT_PTR>(window);
    info.lpszText = tipText.data();
    if (tip) ui::StyleTip(tip);
    if (!tip) {
        tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                              CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
        ui::StyleTip(tip);
    } else {
        SendMessageW(tip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
    }
}
bool PinnedTrayView::ActivateTrayCell(UINT& message, float& scale, int& at) {
    if (message == WM_LBUTTONDOWN && at >= 0) {
        down = at;
        heldKey = HasMore() && at == slots - 1 ? L"" : items[size_t(at)].key;
        SetCapture(window);
        if (repaint)
            repaint();
        return true;
    }
    if (message == WM_LBUTTONUP || message == WM_RBUTTONUP) {
        bool context = message == WM_RBUTTONUP;
        bool active = at >= 0 && (context || down == at);
        std::wstring key = heldKey;
        bool held = down >= 0;
        down = -1;
        heldKey.clear();
        if (held && GetCapture() == window)
            ReleaseCapture();
        if (!active)
            return false;
        Tip(-1);
        if (HasMore() && at == slots - 1) {
            auto cell = Cell(at);
            RECT anchor{LONG(cell.left * scale), LONG(cell.top * scale), LONG(cell.right * scale), LONG(cell.bottom * scale)};
            MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
            if (more)
                more(anchor);
        } else if (source && (context || key == items[size_t(at)].key)) {
            source->Invoke(items[size_t(at)].key, context);
        }
        if (repaint)
            repaint();
        return true;
    }
    return false;
}

bool PinnedTrayView::Message(UINT message, LPARAM point, float scale) {
    int at = Hit(GET_X_LPARAM(point) / scale, GET_Y_LPARAM(point) / scale);
    if (message == WM_CANCELMODE || message == WM_CAPTURECHANGED || message == WM_SHOWWINDOW) {
        if (down >= 0 || hover >= 0)
            Cancel();
        return false;
    }
    if (message == WM_MOUSELEAVE || message == WM_MOUSEMOVE) {
        int next = message == WM_MOUSELEAVE ? -1 : at;
        if (next != hover) {
            hover = next;
            Tip(next);
            if (repaint)
                repaint();
        }
        if (at >= 0 && message == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
        }
        // The host still clears its other hover state.
        return false;
    }
    return ActivateTrayCell(message, scale, at);
}
}
