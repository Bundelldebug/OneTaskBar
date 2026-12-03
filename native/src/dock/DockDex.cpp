// The reference DeX desktop: a full-width 42 DIP dock with Finder, apps and three navigation keys.
#include <algorithm>

#include "dock/Dock.h"
#include "dock/DexLayout.h"
#include "gfx/FrameClock.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"

namespace otb {

namespace {

// Dex: BarHeight, Pitch, GroupGap, PillWidth, PillHeight, StartLeft, GridLeft, AppsStart, TrailingPad.
constexpr float kBar = dex::Bar, kPillWidth = dex::PillWidth, kPillHeight = dex::PillHeight;
constexpr float kGridLeft = dex::GridLeft, kAppsStart = dex::AppsStart;
constexpr float kNavKey = dex::NavKey, kNavEnd = dex::NavEnd;

}  // namespace

void Dock::LayoutDex(const MONITORINFO& info) {
    float scale = apps.Scale();
    float screenWidth = float(info.rcMonitor.right - info.rcMonitor.left) / scale;
    bool separate = std::any_of(items.begin(), items.end(), [](const Item& item) { return item.pinned; }) &&
                    std::any_of(items.begin(), items.end(), [](const Item& item) { return !item.pinned; });
    groupGap = separate ? dex::GroupGap : 0;
    FrameClock::Instance().Stop(&rowKey);
    rowMotion.known = false;
    rowExtent = 0;
    appsWidth = screenWidth;
    dexLeft = dex::GroupLeft(screenWidth, items.size(), separate);
    appFirst = dexLeft + kAppsStart;
    int height = int(kBar * scale + .5f);
    int top = info.rcMonitor.bottom - height;
    pillTop = startTop = top;
    startDip = dexLeft * style::DockZoom();
    topDip = float(top - info.rcMonitor.top) / (scale / style::DockZoom());
    if (replace) {
        int band = behindDock || autoHide ? 0 : height;
        if (appbar && (reservedSide != ABE_BOTTOM || reservedMonitor != Monitor())) Reserve(0);
        reservedSide = ABE_BOTTOM;
        reservedMonitor = Monitor();
        if (NeedsReservation(band, info.rcMonitor)) Reserve(band);
    }
    if (edge) {
        int strip = std::max(2, int(2 * scale / style::DockZoom() + .5f));
        SetWindowPos(edge, HWND_TOPMOST, info.rcMonitor.left, info.rcMonitor.bottom - strip, info.rcMonitor.right - info.rcMonitor.left, strip,
                     SWP_NOACTIVATE | (away && !concealedFull && !concealedTray ? SWP_SHOWWINDOW : 0));
    }
    start.Hide();
    status.Hide();
    apps.Place(info.rcMonitor.left, top, info.rcMonitor.right - info.rcMonitor.left, height);
    apps.SetGlassShape(D2D1::RectF(0, 0, appsWidth, kBar), 0);
    apps.SetInputArea(D2D1::RectF(0, 0, appsWidth, kBar));
    if (presence < 1) ApplyPresence();
}

// The parts of the bar that are not apps.
int Dock::HitDex(float dip) const {
    if (dip >= dexLeft && dip < dexLeft + kPillWidth) return kSearchSlot;
    if (dip >= dexLeft + kGridLeft && dip < dexLeft + kGridLeft + 34) return kDexAppsSlot;
    float back = appsWidth - kNavEnd - kNavKey, show = back - kNavKey, desktops = show - kNavKey;
    if (dip >= back && dip < back + kNavKey) return kDexBackSlot;
    if (dip >= desktops && dip < show) return kDesktopsSlot;
    if (dip >= show && dip < show + kNavKey) return kDexShowSlot;
    return -1;
}

D2D1_RECT_F Dock::DexSlot(int slot) const {
    float left = slot == kSearchSlot ? dexLeft : dexLeft + kGridLeft;
    return D2D1::RectF(left, 0, left + (slot == kSearchSlot ? kPillWidth : 34), kBar);
}

// Behind the apps: the bar's tint and top edge, the finder pill and the keys.
void Dock::DrawDexBar(ID2D1DeviceContext* context) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(0x14181E, 0x44 / 255.f), brush.Put());
    context->FillRectangle(D2D1::RectF(0, 0, appsWidth, kBar), brush.Get());
    brush->SetColor(D2D1::ColorF(0xFFFFFF, 0x20 / 255.f));
    context->FillRectangle(D2D1::RectF(0, 0, appsWidth, 1), brush.Get());
    // A key scales and fades with Motion.Dock like the other buttons.
    // The dock ink: dark over a light backdrop.
    auto Ink = [this](float alpha) { return darkInk[1] ? D2D1::ColorF(25 / 255.f, 34 / 255.f, 30 / 255.f, alpha) : D2D1::ColorF(0xFFFFFF, alpha); };
    auto key = [&](int slot, const char* glyph, float centre, float size) {
        const DockPress* motion = PressOf(slot);
        float cell = motion ? motion->cell.scale.value : 1.f;
        glyphs::Draw(context, glyph, Ink(motion ? motion->cell.opacity.value : 1.f),
                     D2D1::Point2F(centre, kBar / 2 + (motion ? motion->lift : 0) * cell), size * cell * (motion ? motion->Scale() : 1.f));
    };
    // The finder pill keeps its own colours on any wallpaper.
    const DockPress* search = PressOf(kSearchSlot);
    float grow = search ? search->cell.scale.value * search->Scale() : 1.f;
    D2D1_POINT_2F centre = D2D1::Point2F(dexLeft + kPillWidth / 2, kBar / 2);
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Scale(grow, grow, centre) * outer);
    brush->SetColor(D2D1::ColorF(0xFFFFFF, 0x59 / 255.f));
    D2D1_RECT_F pill = D2D1::RectF(dexLeft, (kBar - kPillHeight) / 2, dexLeft + kPillWidth, (kBar + kPillHeight) / 2);
    context->FillRoundedRectangle(D2D1::RoundedRect(pill, kPillHeight / 2, kPillHeight / 2), brush.Get());
    glyphs::Draw(context, "search", D2D1::ColorF(0x2F7FE0), D2D1::Point2F(dexLeft + 11 + 7.5f, kBar / 2), 15);
    draw::Label(context, L"파인더", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(dexLeft + 33, pill.top, pill.right - 8, pill.bottom),
                D2D1::ColorF(0x4E5A66), false);
    context->SetTransform(outer);
    key(kDexAppsSlot, "apps", dexLeft + kGridLeft + 17, 23);
    float back = appsWidth - kNavEnd - kNavKey, show = back - kNavKey;
    key(kDexBackSlot, "back", back + kNavKey / 2, 20);
    key(kDesktopsSlot, "dex-recents", show - kNavKey / 2, 20);
    key(kDexShowSlot, "dex-home", show + kNavKey / 2, 20);
}

void Dock::ShowSides() {
    if (style::dexStyle) return;
    if (displayApps) start.Show();
    else start.Hide();
    if (displayStatus) status.Show();
    else status.Hide();
}

}  // namespace otb
