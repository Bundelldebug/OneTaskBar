// The reference DeX desktop: a full-width 42 DIP dock with Finder, apps and three navigation keys.
#include <algorithm>

#include "dock/Dock.h"
#include "gfx/Colours.h"
#include "dock/DexLayout.h"
#include "gfx/FrameClock.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"

namespace otb {

namespace {

// Dex: BarHeight, Pitch, GroupGap, PillWidth, PillHeight, StartLeft, GridLeft, AppsStart, TrailingPad.
constexpr float kBar = dex::Bar, kPillHeight = dex::PillHeight;

}  // namespace

void Dock::ReserveDexBand(const MONITORINFO& info, int& height) {
    int band = behindDock || autoHide ? 0 : height;
    if (appbar && (reservedSide != ABE_BOTTOM || reservedMonitor != Monitor())) Reserve(0);
    reservedSide = ABE_BOTTOM;
    reservedMonitor = Monitor();
    if (NeedsReservation(band, info.rcMonitor)) Reserve(band);
}

void Dock::PlaceDexMonitor(const MONITORINFO& info, float& scale, int& height) {
    if (replace) {
        ReserveDexBand(info, height);
    }
    if (edge) {
        int strip = std::max(2, int(2 * scale / style::DockZoom() + .5f));
        SetWindowPos(edge, HWND_TOPMOST, info.rcMonitor.left, info.rcMonitor.bottom - strip, info.rcMonitor.right - info.rcMonitor.left, strip,
                     SWP_NOACTIVATE | (away && !concealedFull && !concealedTray ? SWP_SHOWWINDOW : 0));
    }
    start.Hide();
    if(!style::companionBar)status.Hide(); // Companion owns the other (upper) status HWND.
}

void Dock::LayoutDex(const MONITORINFO& info) {
    if(!displayApps){apps.Hide();start.Hide();if(appbar)Reserve(0);if(lowerLaneChanged)lowerLaneChanged();return;}
    float scale = apps.Scale();
    float screenWidth = float(info.rcMonitor.right - info.rcMonitor.left) / scale;
    size_t pins=std::count_if(all.begin(),all.end(),[](const Item& item){return item.pinned;});
    dexRow=dex::Resolve(screenWidth,all.size(),pins,style::companionBar?lowerWidgetDips/style::DockZoom():0.f,
                        appsLeft||style::dockAlignLeft,forcedCapacity,style::companionBar);
    items.assign(all.begin(),all.begin()+dexRow.visible);
    hidden.assign(all.begin()+dexRow.visible,all.end());
    if(overflow)overflow->Update(OverflowEntries());
    groupGap=dexRow.gap;
    FrameClock::Instance().Stop(&rowKey);
    rowMotion.known = false;
    rowExtent = 0;
    appsWidth = screenWidth;
    dexLeft=dexRow.left;
    appFirst=dexLeft+dexRow.first;
    moreX=appFirst+pitch*float(items.size())+groupGap;
    int height = int(kBar * scale + .5f);
    int top = info.rcMonitor.bottom - height;
    pillTop = startTop = top;
    const auto oldStart=startDip,oldTop=topDip,oldRight=appsRightDip;
    startDip=(dexLeft+dexRow.start)*style::DockZoom();
    appsRightDip=dexRow.right*style::DockZoom();
    style::dockLift=0;
    topDip = float(top - info.rcMonitor.top) / (scale / style::DockZoom());
    PlaceDexMonitor(info, scale, height);
    RECT before{},desired{info.rcMonitor.left,top,info.rcMonitor.right,top+height};GetWindowRect(apps.Handle(),&before);
    if(!EqualRect(&before,&desired))apps.Place(desired.left,desired.top,desired.right-desired.left,height);
    apps.SetGlassShape(D2D1::RectF(0, 0, appsWidth, kBar), 0);
    apps.SetInputArea(D2D1::RectF(0, 0, appsWidth, kBar));
    if (presence < 1) ApplyPresence();
    if(laidOut && (oldStart!=startDip||oldTop!=topDip||oldRight!=appsRightDip))laidOut();
    if(lowerLaneChanged)lowerLaneChanged();
}

// The parts of the bar that are not apps.
int Dock::HitDex(float dip) const {
    for(int id:{kSearchSlot,kDexStartSlot,kDexAppsSlot}){const auto box=DexSlot(id);if(dip>=box.left&&dip<box.right)return id;}
    const float kNavKey=dexRow.key;
    float back = appsWidth - dexRow.end - kNavKey, show = back - kNavKey, desktops = show - kNavKey;
    if (dip >= back && dip < back + kNavKey) return kDexBackSlot;
    if (dip >= desktops && dip < show) return kDesktopsSlot;
    if (dip >= show && dip < show + kNavKey) return kDexShowSlot;
    return -1;
}

D2D1_RECT_F Dock::DexSlot(int slot) const {
    const float x=slot==kSearchSlot?0:slot==kDexStartSlot?dexRow.start:dexRow.grid;
    const float w=slot==kSearchSlot?dexRow.pill:std::min(34.f,(slot==kDexStartSlot?dexRow.grid:dexRow.first)-x);
    return {dexLeft+x,0,dexLeft+x+w,kBar};
}

void Dock::DrawDexSearch(ID2D1DeviceContext*& context, auto& brush) {
    const float kPillWidth=dexRow.pill;
    const DockPress* search = PressOf(kSearchSlot);
    float grow = search ? search->cell.scale.value * search->Scale() : 1.f;
    D2D1_POINT_2F centre = D2D1::Point2F(dexLeft + kPillWidth / 2, kBar / 2);
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Scale(grow, grow, centre) * outer);
    brush->SetColor(D2D1::ColorF(colour::kWhite, 0x59 / 255.f));
    D2D1_RECT_F pill = D2D1::RectF(dexLeft, (kBar - kPillHeight) / 2, dexLeft + kPillWidth, (kBar + kPillHeight) / 2);
    context->FillRoundedRectangle(D2D1::RoundedRect(pill, kPillHeight / 2, kPillHeight / 2), brush.Get());
    glyphs::Draw(context, "search", D2D1::ColorF(colour::kBlue), D2D1::Point2F(dexLeft + 11 + 7.5f, kBar / 2), 15);
    if(kPillWidth>60)draw::Label(context, L"파인더", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(dexLeft + 33, pill.top, pill.right - 8, pill.bottom),
                D2D1::ColorF(colour::kDexHint), false);
    context->SetTransform(outer);
}

// Behind the apps: the bar's tint and top edge, the finder pill and the keys.
void Dock::DrawDexBar(ID2D1DeviceContext* context) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kDexField, 0x44 / 255.f), brush.Put());
    context->FillRectangle(D2D1::RectF(0, 0, appsWidth, kBar), brush.Get());
    brush->SetColor(D2D1::ColorF(colour::kWhite, 0x20 / 255.f));
    context->FillRectangle(D2D1::RectF(0, 0, appsWidth, 1), brush.Get());
    // A key scales and fades with Motion.Dock like the other buttons.
    // The dock ink: dark over a light backdrop.
    auto Ink = [this](float alpha) { return darkInk[1] ? D2D1::ColorF(colour::kDarkInk, alpha) : D2D1::ColorF(colour::kWhite, alpha); };
    auto key = [&](int slot, const char* glyph, float centre, float size) {
        const DockPress* motion = PressOf(slot);
        float cell = motion ? motion->cell.scale.value : 1.f;
        glyphs::Draw(context, glyph, Ink(motion ? motion->cell.opacity.value : 1.f),
                     D2D1::Point2F(centre, kBar / 2 + (motion ? motion->lift : 0) * cell), size * cell * (motion ? motion->Scale() : 1.f));
    };
    // The finder pill keeps its own colours on any wallpaper.
    if(dexRow.pill>0){
    DrawDexSearch(context, brush);
    }
    const auto startBox=DexSlot(kDexStartSlot),gridBox=DexSlot(kDexAppsSlot);
    key(kDexStartSlot,"windows-start",(startBox.left+startBox.right)/2,19);
    key(kDexAppsSlot,"apps",(gridBox.left+gridBox.right)/2,23);
    const float kNavKey=dexRow.key;
    float back = appsWidth - dexRow.end - kNavKey, show = back - kNavKey;
    key(kDexBackSlot, "back", back + kNavKey / 2, 20);
    key(kDesktopsSlot, "dex-recents", show - kNavKey / 2, 20);
    key(kDexShowSlot, "dex-home", show + kNavKey / 2, 20);
}

void Dock::ShowSides() {
    if(style::DexLowerBar()){
        start.Hide();
        if(!style::companionBar)status.Hide();
        else if(displayStatus && !concealedFull && !concealedTray && !IsRectEmpty(&companionStatusLane))status.Show();
        return;
    }
    if (displayApps) start.Show();
    else start.Hide();
    if (displayStatus) status.Show();
    else status.Hide();
}

}  // namespace otb
