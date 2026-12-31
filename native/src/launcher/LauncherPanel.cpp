#include "launcher/LauncherPanel.h"
#include "gfx/Colours.h"
#include "dock/TopBar.h"
#include "dock/Dock.h"

#include <windowsx.h>

#include <algorithm>
#include <bit>
#include <cmath>

#include "core/Log.h"
#include "shell/AdminSupport.h"
#include "settings/PrefSpecs.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "shell/IconLoader.h"
#include "gfx/FrameClock.h"
#include "ui/GlassMenu.h"
#include "ui/FluidLook.h"
#include "ui/Material.h"
#include "ui/DockLook.h"
#include "ui/Readability.h"
#include "ui/Access.h"
#include "ui/Style.h"
#include "ui/TileOptics.h"
#include "ui/Refraction.h"

namespace otb {

namespace {
constexpr UINT kCloseMessage = WM_APP + 52;
constexpr UINT_PTR kReadTimer = 91;
constexpr UINT kReadMessage = WM_APP + 291;
constexpr double kAppearSeconds = .23, kLeaveSeconds = .145, kReplaceSeconds = .32;
LauncherPanel* hooked = nullptr;

// PanelMorph.Smooth: smoothstep of x between a and b.
double Smooth(double a, double b, double x) {
    double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
}  // namespace

LauncherPanel::LauncherPanel(const wchar_t* title, float radius, Style style) : surface(title, false, true), radius(radius), style(style) {
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    OfferAccess();
    surface.TouchScroll([this] { return TouchScrolling(); });
}

void LauncherPanel::FromFixedCapsule(TopBar& bar,int id,const RECT& screen,bool speakerHover){
    FromStatusCapsule(screen);
    fixedNext={&bar,id,bar.FixedLifetime(),speakerHover};
}
void LauncherPanel::FromDockStatus(Dock& dock){
    const auto source=dock.CompanionStatusSource();
    if(IsRectEmpty(&source)){FromTop(2);return;}
    FromStatusCapsule(source);
    dockStatusNext={&dock,dock.StatusFaceLifetime()};
}
void LauncherPanel::PresentStatusFace(const RECT& box){
    if(dockStatus.Live()){
        if(IsRectEmpty(&box))dockStatus.dock->ReleaseStatusFace(this);
        else dockStatus.dock->ReflowStatusFace(this,box);
    }else if(fixed.Live())fixed.bar->ReflowFromFixed(this,fixed.id,statusButton,box);
    else StatusFaceVisible(statusButton,box);
}

LauncherPanel::~LauncherPanel() {
    icon_loader::Forget(surface.Handle());
    KillTimer(surface.Handle(), kArtworkTimer);
    KillTimer(surface.Handle(), kIconRetryTimer);
    if(fixed.Live()||dockStatus.Live())PresentStatusFace({});
    KillTimer(surface.Handle(), kDrawingTimer);
    ReleaseActivity();
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&drawSoon);
    FrameClock::Instance().Stop(unfold.get());
    if (outside) UnhookWindowsHookEx(outside);
    if (hooked == this) hooked = nullptr;
}

void LauncherPanel::Toggle() {
    if (Visible() && IsWindowVisible(surface.Handle()) && !IsIconic(surface.Handle())) Close();
    else Open();
}

bool LauncherPanel::VisibleFootprint(RECT& rect) const {
    if (!surface.VisibleFootprint(rect)) return false;
    if (statusSpringActive) {
        const float scale = surface.Scale();
        rect = {panelScreen.left + LONG(std::floor(statusPose.left * scale)),
                panelScreen.top + LONG(std::floor(statusPose.top * scale)),
                panelScreen.left + LONG(std::ceil(statusPose.right * scale)),
                panelScreen.top + LONG(std::ceil(statusPose.bottom * scale))};
    }
    return true;
}

D2D1_POINT_2F LauncherPanel::Position(float w, float h, float, float, const D2D1_RECT_F& work) {
    // LauncherPlacement.Fit: centred, its bottom on the work area's (or vertically centred beside a side dock).
    if (style::DockVertical()) {
        Json settings;
        data::Load(L"settings.json", settings);
        if (!prefs::kSidePanelBottom.Read(settings)) {
            sideCentered = true;
            return D2D1::Point2F(style::dockEdge == 0 ? work.left : work.right - w,
                                 work.top + std::max(0.f, (work.bottom - work.top - h) / 2));
        }
    }
    return D2D1::Point2F(work.left + (work.right - work.left - w) / 2, work.bottom - h);
}

void LauncherPanel::FindStatusAnchor(MONITORINFO& info, float& scale, float& sw, float& left, float& top, float& right,
    float& bottom, D2D1_RECT_F& work, D2D1_POINT_2F& at) {
    // (3: under the top bar, at a place of its own.)
    if (topSide == 1 || topSide == 2) {
        float margin = Reference95() ? 18.f : 8.f;
        float density = Density();
        at = D2D1::Point2F(topSide == 1 ? margin / density : std::max(0.f, sw - width - margin / density), TopBar::PanelTop() / density);
    }
    if (statusSpringActive) {
        const float cx = ((statusButton.left + statusButton.right) * .5f - info.rcMonitor.left) / scale;
        const float cy = ((IsOwnedStatusFace()?statusButton.top:statusButton.bottom) - info.rcMonitor.top) / scale;
        const float sourceLeft = (statusButton.left - info.rcMonitor.left) / scale;
        const float sourceRight = (statusButton.right - info.rcMonitor.left) / scale;
        const float lo = std::max(left, std::min(work.left, sourceLeft));
        const float hi = std::max(lo, std::min(right, std::max(work.right, sourceRight)) - width);
        at.x = std::clamp(EndsAtStatusRight()?sourceRight-width:(fixed.Live()||dockStatus.Live())?sourceLeft:cx-width*.72f,lo,hi);
        at.y = std::clamp(cy, 0.f, std::max(0.f, bottom - 1));
        availableHeight = std::max(1.f, bottom - at.y);
        height = std::min(height, availableHeight);
        statusAnchorX = std::clamp(cx - at.x, 0.f, width);
    } else if (statusActive) {
        const float cx = ((statusButton.left + statusButton.right) * .5f - info.rcMonitor.left) / scale;
        const float cy = (statusButton.bottom - info.rcMonitor.top) / scale + 7.f;
        at.x = std::clamp(cx - width * .72f, work.left, std::max(work.left, work.right - width));
        at.y = std::clamp(cy, top, std::max(top, bottom - height));
        statusPivot = std::clamp((cx - at.x) / std::max(1.f, width), 0.f, 1.f);
    }
    if(statusSpringActive && FromExpandedHome()){
        // Full-sized Home replaces its contents in place, rather than growing below a status icon.
        const float cx=((statusButton.left+statusButton.right)*.5f-info.rcMonitor.left)/scale;
        width=std::clamp((statusButton.right-statusButton.left)/scale,1.f,sw);
        at.x=std::clamp(cx-width*.5f,0.f,std::max(0.f,sw-width));
        at.y=std::clamp((statusButton.top-info.rcMonitor.top)/scale,0.f,std::max(0.f,bottom-1));
        availableHeight=std::max(1.f,bottom-at.y);
        height=std::min(std::max(Preferred().height,(statusButton.bottom-statusButton.top)/scale),availableHeight);
        statusAnchorX=width*.5f;
    }
    if (activitySource) at = ActivityPosition(info);
}

void LauncherPanel::ResolveReplacementScreen(MONITORINFO& info, float& scale, D2D1_POINT_2F& at, float& windowTop, float& tall) {
    replacePending = false;
    float ox = (replaceScreen.left - info.rcMonitor.left) / scale, oy = (replaceScreen.top - info.rcMonitor.top) / scale;
    float ow = (replaceScreen.right - replaceScreen.left) / scale, oh = (replaceScreen.bottom - replaceScreen.top) / scale;
    if (std::abs(ox - at.x) < 1.5f && std::abs(ow - width) < 1.5f && oh > 0) {
        originY = std::max(0.f, at.y - oy);
        windowTop = at.y - originY;
        tall = std::max(height + originY, oy + oh - windowTop);
        replaceFrom = D2D1::RectF(0, oy - at.y, width, oy + oh - at.y);
        replacing = true;
    }
}

void LauncherPanel::TrackPanelScreen(float& scale) {
    panelScreen.right = panelScreen.left + int(width * scale + .5f);
    panelScreen.bottom = panelScreen.top + int(height * scale + .5f);
    // Read before the panel shows: only the screen outside it is looked at.
    if (!surface.Visible()) Read(true);
    if (!statusSpringActive) DrawGlass(D2D1::RectF(0, 0, width, height));
}

void LauncherPanel::PlaceTallPanel(MONITORINFO& info, float& scale, D2D1_POINT_2F& at, float& windowTop, float& tall) {
    if (replacePending) {
        ResolveReplacementScreen(info, scale, at, windowTop, tall);
    }
    if (statusSpringActive) {
        statusPainted = false;
        windowTop = std::clamp((statusButton.top - info.rcMonitor.top) / scale, 0.f, at.y);
        originY = at.y - windowTop;
        tall = originY + std::min(availableHeight, height * 1.09f);
    }
    frameHeight=tall;
}

void LauncherPanel::MirrorPanelFoot(float& sh, float& top, float& bottom, bool& mirrored) {
    if (mirrored) {
        float foot = bottom;
        top = std::max(0.f, sh - foot);
        bottom = sh;
    }
}

void LauncherPanel::FitPreferredBounds(float& scale, float& sw, D2D1_RECT_F& work) {
    availableHeight = std::max(1.f, work.bottom - work.top);
    D2D1_SIZE_F preferred = Preferred();
    width = std::min(preferred.width, std::max(1.f, work.right - work.left));
    if(dockStatus.Live())width=std::max(width,std::min(sw,(statusButton.right-statusButton.left)/scale));
    height = std::min(preferred.height, std::max(1.f, work.bottom - work.top));
}

void LauncherPanel::ResolveButtonWorkArea(MONITORINFO& info, float& scale, float& sh, bool& mirrored, D2D1_RECT_F& work,
    D2D1_POINT_2F& at) {
    if (mirrored) at.y = sh - at.y - height;
    if (RECT button{}; leftAnchor && !style::DockVertical() && !topSide && !activitySource && leftAnchor(button))
        at.x = std::clamp((button.left - info.rcMonitor.left) / scale, work.left, std::max(work.left, work.right - width));
    if (style::DockVertical() && Mirrors() && !topSide && !activitySource)
        at = D2D1::Point2F(style::dockEdge == 0 ? work.left : work.right - width, std::clamp(at.y, work.top, work.bottom - height));
}

// While the size changes, the side the panel stands on keeps its place.
void LauncherPanel::HoldPanelFoot(const MONITORINFO&) {
    if (statusActive || seamActive || CompanionAnchorWidth() > 0) {
        surface.SetAnchor(0, 0);
        return;
    }
    float x = .5f, y = topSide || style::DockAtTop() ? 0.f : 1.f;
    if (activitySource) y = activityBud.attachment == Bud::Attachment::Top ? 0.f : 1.f;
    else if (topSide == 1) x = 0;
    else if (topSide == 2) x = 1;
    else if (style::DockVertical()) {
        x = style::dockEdge == 0 ? 0.f : 1.f;
        if (sideCentered) y = .5f;
    }
    else if (RECT button{}; leftAnchor && leftAnchor(button)) x = 0;
    surface.SetAnchor(x, y);
}

void LauncherPanel::PlaceWindow(const MONITORINFO& info, float scale, D2D1_POINT_2F at, float windowTop, float tall) {
    const int guard=CompanionAnchorWidth()>0 && !activitySource?int(std::ceil(9*scale)):0;
    seamPadding=guard/scale;surface.ResetElasticPose();
    HoldPanelFoot(info);
    surface.Place(info.rcMonitor.left + int(at.x*scale+.5f)-guard,info.rcMonitor.top+int(windowTop*scale+.5f),
                  int(width*scale+.5f)+guard*2,int(tall*scale+.5f)+(guard?int(std::ceil(height*scale*.10f)):0));
    if (!statusSpringActive) surface.SetInputArea(D2D1::RectF(0, originY, width, originY + height));
    panelScreen.left = info.rcMonitor.left + int(at.x * scale + .5f);
    panelScreen.top = info.rcMonitor.top + int(at.y * scale + .5f);
}

void LauncherPanel::Place() {
    surface.SetSmoothViewport(statusSpringActive || (CompanionAnchorWidth() > 0 && !activitySource));
    HMONITOR monitor = PlacementMonitor();
    surface.SetZoom(Density());
    surface.UseMonitorDpi(monitor);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float scale = surface.Scale();
    float sw = (info.rcMonitor.right - info.rcMonitor.left) / scale, sh = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    float left = std::max(0.f, (info.rcWork.left - info.rcMonitor.left) / scale), top = std::max(0.f, (info.rcWork.top - info.rcMonitor.top) / scale);
    float right = std::min(sw, (info.rcWork.right - info.rcMonitor.left) / scale);
    float bottom = std::min(sh, (info.rcWork.bottom - info.rcMonitor.top) / scale);
    // Above the dock band (68 DIP at 100 %), 16 / 8 DIP in from the work area (LauncherPlacement.Fit).
    // For a dock at the top everything is computed upside down (the work area's foot becomes the top) and turned back.
    bool mirrored = style::DockAtTop() && Mirrors() && !topSide && !activitySource;
    MirrorPanelFoot(sh, top, bottom, mirrored);
    if (style::dockEdge == 0) left = std::max(left, style::DockReserved());
    else if (style::dockEdge == 2) right = std::min(right, sw - style::DockReserved());
    else bottom = std::min(bottom, sh - style::DockReserved());
    float insetX = std::min(16.f, std::max(0.f, (right - left) / 8)), insetY = std::min(8.f, std::max(0.f, (bottom - top) / 8));
    D2D1_RECT_F work = D2D1::RectF(left + insetX, top + insetY, right - insetX, bottom - insetY);
    FitPreferredBounds(scale, sw, work);
    sideCentered = false;
    D2D1_POINT_2F at = Position(width, height, sw, sh, work);
    ResolveButtonWorkArea(info, scale, sh, mirrored, work, at);
    FindStatusAnchor(info, scale, sw, left, top, right, bottom, work, at);
    // OpenReplacing: when the outline taken over has the same sides, the window keeps room above (and below) the panel
    // for it until the panel is placed again; the input area stays the panel.
    originY = 0;
    replacing = false;
    float windowTop = at.y, tall = height;
    PlaceTallPanel(info, scale, at, windowTop, tall);
    PlaceWindow(info, scale, at, windowTop, tall);
    TrackPanelScreen(scale);
}

bool LauncherPanel::Read(bool fresh, const double* around) {
    if (fresh) brightness = -1;
    int level = PlainTint() ? -1 : 0;
    if (style::Fluid() && !PlainTint()) {
        double now = around ? *around : readability::Around(panelScreen, surface.Scale());
        // Small changes are ignored (LiquidReadability.Hysteresis).
        if (now < 0 || (brightness >= 0 && std::abs(now - brightness) < .045)) return false;
        brightness = now;
        level = readability::Level(now);
    }
    bool changed = level != legibility;
    legibility = level;
    return changed;
}

void LauncherPanel::Replace() {
    if (!surface.Visible()) return;
    PlaceAgain();
    Render();
}

Surface* LauncherPanel::Unveiled(const D2D1_RECT_F& box) {
    if (closing || inert || Arrived() < 100 || rise >= 0 || (reference && referencePhase.Moving()) || access::Asked()) return nullptr;
    if (ringActive || focusMove >= 0) return nullptr;
    const bool framed = KeepsFocus() && focusBox.right > focusBox.left && focusBox.left < box.right && focusBox.right > box.left &&
                        focusBox.top < box.bottom && focusBox.bottom > box.top;
    return framed ? nullptr : &surface;
}

void LauncherPanel::RenderSoon() {
    FrameClock::Instance().Soon(&drawSoon, [this] {
        if (surface.Visible()) Render();
    });
}

void LauncherPanel::PlaceAgain() {
    Place();
    if (seamActive || statusActive) StepMotion(0);  // Keep the currently visible pose through content refits.
    else if (reference) DrawReferencePose();
}

void LauncherPanel::DrawGlassShape(float& corner, D2D1_RECT_F& shape, const float& borrowed,
    ID2D1DeviceContext*& context) {
    if(borrowed>0)material::DockPlate(context,shape,corner);
    const auto panelFill=[&]{
    D2D1_COLOR_F solid{};
    if (!style::Fluid() && SolidPlate(solid)) {
        Com<ID2D1SolidColorBrush> fill;
        context->CreateSolidColorBrush(solid, fill.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(shape, corner, corner), fill.Get());
        return;
    }
    if (!TunedPlate(context, shape, corner)) material::GlassPlate(context, shape, corner, true, legibility);
    };
    if(borrowed<.999f){
        auto layer=D2D1::LayerParameters1();layer.opacity=1-borrowed;
        if(borrowed>.001f)context->PushLayer(layer,nullptr);
        panelFill();
        if(borrowed>.001f)context->PopLayer();
    }
    if(IsOwnedStatusFace()){
        const float alpha=companion_motion::CompactInk(float(statusMotion.value),float(statusMotion.Ink()));
        if(alpha>.001f){
            if(fixed.Live())fixed.bar->PaintFixedInk(context,fixed.id,shape,alpha,true);
            else if(dockStatus.Live()){
                if(!surface.Visible()||dockStatus.dock->OwnsStatusFace(this)){
                    const float scale=surface.Scale();
                    const float w=(statusButton.right-statusButton.left)/scale;
                    const float h=(statusButton.bottom-statusButton.top)/scale;
                    const float x=(shape.left+shape.right-w)*.5f;
                    dockStatus.dock->PaintStatusSource(context,{x,shape.top,x+w,shape.top+h},alpha);
                }
            }else PaintBorrowedStatusInk(context,shape,(statusButton.right-statusButton.left)/surface.Scale(),alpha);
        }
    }
    if (rimStill) {
        if (rimStillSource.Get() != rimStill.Get() || rimStillContext != context) {
            rimStillSource = rimStill;
            rimStillContext = context;
            rimStillBitmap.Reset();
            context->CreateBitmapFromWicBitmap(rimStill.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(rimStillBitmap.Put()));
        }
        if (rimStillBitmap) context->DrawBitmap(rimStillBitmap.Get(), shape, 1, D2D1_INTERPOLATION_MODE_LINEAR);
    }
    Lights(context, shape, corner);
}

void LauncherPanel::DrawGlass(const D2D1_RECT_F& panel, float corner) {
    if (corner < 0) corner = radius;
    // Panel DIPs; the window may have room above the panel (originY).
    D2D1_RECT_F shape = D2D1::RectF(panel.left, panel.top + originY, panel.right, panel.bottom + originY);
    surface.SetGlassShape(shape, corner);
    const float borrowed=(fixed.Live()||dockStatus.Live())&&statusSpringActive?1.f-float(Smooth(.12,.65,statusMotion.value)):0.f;
    surface.SetBackdropBlur(borrowed>.99f?dock_look::Blur():BackdropBlur());
    surface.SetBackdropHidden(borrowed>.99f?!dock_look::Blurred():!Blurred());
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        DrawGlassShape(corner, shape, borrowed, context);
    });
}

void LauncherPanel::Lights(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner) {
    if (lit < 0 || style::Light()) return;
    if (style::Fluid()) {
        double t = std::min(1.0, lit / optics::kPulseSeconds);
        fluid_look::Rim(context, box, corner, 2, float(lit) * 1.4f, float(1 - t * t));
        return;
    }
    optics::Pulse(context, box, corner, lit);
}

// One frame of the opening lights; true while they run.
bool LauncherPanel::StepLights(double seconds) {
    if (lit < 0) return false;
    lit += seconds;
    bool over = lit >= optics::kPulseSeconds || closing;
    if (over) lit = -1;
    // The unfold and the replace draw the glass each frame themselves.
    if (!(budded && bloom >= 0) && !(replacing && appear < 1) && !(reference && referencePhase.Moving()))
        DrawGlass(D2D1::RectF(0, 0, width, height));
    return !over;
}

void LauncherPanel::Motion(float opacity, float scale, float originX, float originYFraction, float shift) {
    // The content layer covers the window: its origin and shift are taken from the panel inside it.
    float tall = std::max(1.f, frameHeight);
    surface.SetContentMotion(opacity, scale, originX, (originY + originYFraction * height) / tall, shift + originY);
}

void LauncherPanel::BeginBudRing() {
    // The ring begins where this came from: the place pressed in the panel being replaced, else the edge nearest the
    // dock part, else the bottom.
    float scale = surface.Scale();
    auto inside = [&](float x, float y) {
        return D2D1::Point2F(std::clamp(x, 11.f, std::max(11.f, width - 11)), std::clamp(y, 11.f, std::max(11.f, height - 11)));
    };
    auto local = [&](float x, float y) { return inside((x - panelScreen.left) / scale, (y - panelScreen.top) / scale); };
    ringStart = inside(width / 2, height - 11);
    if (bud.sheet) {
        if (FolderOrigin()) ringStart = local((bud.source.left + bud.source.right) / 2.f, (bud.source.top + bud.source.bottom) / 2.f);
        else if (PtInRect(&morphFrom, pressedAt)) ringStart = local(float(pressedAt.x), float(pressedAt.y));
    } else if (!IsRectEmpty(&bud.source)) {
        ringStart = local((bud.source.left + bud.source.right) / 2.f, (bud.source.top + bud.source.bottom) / 2.f);
    }
    if (RingFromTop() && !bud.sheet) ringStart = inside(width / 2, 0);
    unfold->ringHome = RingFromTop() && !bud.sheet;
    ringAt = ringStart;
    ringActive = true;
    focusBox = D2D1_RECT_F{};
    focusMove = -1;
    unfold->waitAt = ringStart;
    unfold->ringTaken = false;
    unfold->ringAmount = 1;
    unfold->Begin(panelScreen, radius, IsRectEmpty(&bud.source) ? nullptr : &bud, legibility, Density());
    ShowUnfoldFrame();
}

// The search field both panels show travels with the outline.
void LauncherPanel::CarrySearchBar() {
    if (bud.sheet && hasSearchMorph) {
        D2D1_RECT_F destLocal{};
        if (SharedSearchBar(destLocal) && destLocal.right > destLocal.left && destLocal.bottom > destLocal.top) {
            float sc = surface.Scale();
            unfold->searchFrom = searchMorphFrom;
            unfold->searchTo = RECT{
                panelScreen.left + LONG(std::lround(destLocal.left * sc)),
                panelScreen.top + LONG(std::lround(destLocal.top * sc)),
                panelScreen.left + LONG(std::lround(destLocal.right * sc)),
                panelScreen.top + LONG(std::lround(destLocal.bottom * sc))};
            unfold->hasSearchBar = true;
            unfold->drawBar = [this](ID2D1DeviceContext* context, const D2D1_RECT_F& at) {
                const size_t kept = spots.size();
                DrawSharedBar(context, at);
                spots.erase(spots.begin() + ptrdiff_t(kept), spots.end());
            };
        }
    }
}

void LauncherPanel::ClearOwnMotion() {
    // The unfold moves the content itself. A fade left from a close without one would otherwise be applied again by
    // the next frame of the panel's own motion, leaving only its glass on the screen.
    opacity = Tween{};
    scale = Tween{};
    shift = Tween{};
    shift.from = shift.to = shift.value = 0;
    bloom = 0;
    arriving = -1;
    orbSpun = 0;
    orbMorph = -1;
    orbTucked = FluidLoading();
    rising = false;
    rise = -1;
    appear = 1;
}

void LauncherPanel::BeginUnfold() {
    bud = Bud{};
    // Under the top bar the drop comes out of the bar where it was pressed; the dock below gives nothing up.
    if (const auto* icon = FolderOrigin(); icon && !IsRectEmpty(icon)) {
        bud.source = *icon;
        bud.sheet = true;
    } else if (activitySource) {
        bud = activityBud;
        bud.release = nullptr;  // the source lease also covers disabled motion and destruction
    } else if (!style::FluidMotion()) {
        // Only one panel turning into another: the dock gives nothing up.
    } else if (topSide) bud.source = TopPart();
    else if (!budPlan || !budPlan(this, bud)) bud = Bud{};
    if (!IsRectEmpty(&morphFrom)) {
        // The dock part stays as it was given up; only the outline starts from the replaced panel.
        bud.source = morphFrom;
        bud.sheet = true;
    }
    if (!unfold) unfold = std::make_unique<FluidUnfold>();
    FrameClock::Instance().Stop(unfold.get());
    unfold->plain = !style::FluidMotion();
    unfold->solid = SolidPlate(unfold->plainColour);
    unfold->below = bud.sheet ? sheetUnder : nullptr;
    unfold->fromSolid = bud.sheet && sheetFromSolid;
    unfold->fromColour = sheetFromColour;
    unfold->hasSearchBar = false;
    unfold->drawBar = nullptr;
    CarrySearchBar();
    budded = true;
    sheetMorphOnly = bud.sheet && !style::FluidMotion() && !activitySource;
    ClearOwnMotion();
    surface.SetPlateOpacity(0);
    surface.SetBackdropOpacity(0);
    unfold->light = [this](ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner) { Lights(context, box, corner); };
    BeginBudRing();
}

RECT LauncherPanel::TopPart() const {
    float scale = surface.Scale();
    POINT pointer{};
    GetCursorPos(&pointer);
    // The pointer, while it is on the bar over this panel; else (a key, a probe) the middle of the panel's side of it.
    bool onBar = pointer.y < panelScreen.top && pointer.x >= panelScreen.left - LONG(60 * scale) && pointer.x <= panelScreen.right + LONG(60 * scale);
    LONG x = onBar ? pointer.x : (panelScreen.left + panelScreen.right) / 2;
    LONG y = panelScreen.top - LONG(17 * scale);
    return RECT{x - LONG(20 * scale), y - LONG(9 * scale), x + LONG(20 * scale), y + LONG(9 * scale)};
}

void LauncherPanel::ShowUnfoldFrame() {
    unfold->ringTaken = !closing && arriving != -1;
    unfold->ring = ringAt;
    unfold->ringAmount = !ringActive ? 0.f : orbMorph < 0 ? 1.f : float(std::max(0.0, 1 - orbMorph / .12));
    float taken = unfold->Frame(bloom);
    ClipLeaving();
    if (activitySource && !style::Fluid()) {
        // The player gives way to the page and comes back in a crossfade: its glass neither covers it at once nor pops.
        unfold->Fade(float(Smooth(0, .1, bloom)));
        taken = float(Smooth(.03, .15, bloom));
    }
    // A part another panel already took stays taken while this one opens.
    if (bud.take) bud.take(bud.carried && !closing ? 1.f : taken);
    // Only on the way back is the content cut by the shrinking sheet; on the way in the ring makes it in its place.
    if (activitySource && !style::Fluid()) {
        PoseActivityContent();
    } else if (closing || activitySource || sheetMorphOnly || FolderOrigin()) {
        if (auto cut = unfold->Cut()) surface.SetContentClip(cut.Get());
    } else {
        surface.SetContentClip(nullptr);
    }
    if (!(activitySource && !style::Fluid())) {
        // The new content comes in while the old one still goes: no empty glass between.
        float contentFade = sheetMorphOnly ? float(Smooth(.05, .25, bloom)) : float(Smooth(.14, .3, bloom));
        if (const auto* icon = FolderOrigin()) {
            const float x = std::clamp(((icon->left + icon->right) * .5f - panelScreen.left) / std::max(1L, panelScreen.right - panelScreen.left), 0.f, 1.f);
            const float y = std::clamp(((icon->top + icon->bottom) * .5f - panelScreen.top) / std::max(1L, panelScreen.bottom - panelScreen.top), 0.f, 1.f);
            Motion(contentFade, .72f + .28f * float(Smooth(.04, .38, bloom)), x, y, 0);
        } else {
            Motion(contentFade, 1, .5f, .5f, 0);
        }
    }
    if (!closing && arriving < 0 && arriving != -2 && bloom >= .22) arriving = 0;
}

void LauncherPanel::HideOutlineSoon() {
    // The outline window goes a few frames later: the compositor shows the plate after the call, and hiding at once left
    // a frame with neither.
    // By the clock: the frame clock runs a copy of each step, so a count kept in the step itself would be lost.
    FrameClock::Instance().Run(unfold.get(), [this, since = GetTickCount64(), nudges = std::make_shared<int>(0)](double) {
        // Its backdrop still holds the outline that lay under it, which shows as a darker panel: read it anew with the
        // very next frames instead of after the outline window has gone.
        if (*nudges < 2) {
            ++*nudges;
            surface.Nudge();
        }
        if (GetTickCount64() - since < 60) return true;
        unfold->Hide();
        return false;
    });
}

bool LauncherPanel::StepUnfold(double seconds) {
    if (closing) {
        folding += seconds;
        if (folding >= foldSpan) {
            // Gone at once: were the panel left closing while something else still moved, reopening it would find
            // neither an unfold to go on with nor its glass.
            HideNow();
            return false;
        }
        bloom = foldFrom * (1 - folding / foldSpan);
        ShowUnfoldFrame();
        return true;
    }
    // Quick settings and the notification centre unfold more slowly (the owner found theirs too quick to follow).
    bloom = std::min(FluidUnfold::kTotal, bloom + seconds * (RingFromTop() && style::FluidMotion() ? .66 : 1));
    ShowUnfoldFrame();
    if (bloom < FluidUnfold::kTotal) return true;
    // The outline has arrived: the panel takes its own glass back.
    bloom = -1;
    if (sheetMorphOnly) {
        const bool carried = unfold->hasSearchBar;
        budded = false;
        sheetMorphOnly = false;
        sheetOpened = true;
        if (carried) Render();  // its own field again, at the same place
    }
    surface.SetContentClip(nullptr);
    bud.carried = false;
    if (bud.take) bud.take(1);
    Motion(1, 1, .5f, .5f, 0);
    DrawGlass(D2D1::RectF(0, 0, width, height));
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    // Both in one composition commit: with the two glasses over each other the panel darkened for a moment.
    unfold->Fade(0);
    HideOutlineSoon();
    return false;
}

void LauncherPanel::EndUnfold(bool release) {
    if (unfold) {
        FrameClock::Instance().Stop(unfold.get());
        unfold->Hide();
    }
    if (!budded) return;
    budded = false;
    sheetMorphOnly = false;
    bloom = -1;
    surface.SetContentClip(nullptr);
    if (release && bud.release) bud.release();
    bud = Bud{};
}

void LauncherPanel::ReplacePanelBounds(auto& old) {
    // PanelMorph (taking the other panel's outline over) is 9.5's.
    if (!old.surface.Visible() || style == Style::Launcher || !style::Glass95() || !style::Animations()) {
        old.HideNow();
        Open();
        return;
    }
    RECT box;
    GetWindowRect(old.surface.Handle(), &box);
    float os = old.surface.Scale();
    replaceScreen = RECT{box.left, box.top + LONG(old.originY * os + .5f), box.right, box.top + LONG((old.originY + old.height) * os + .5f)};
    if (Visible()) HideNow();
    replacePending = true;
    Open();
    replacePending = false;
    old.FadeAway();
    // Old's picture lies above the new glass, as the C# adorner does.
    SetWindowPos(old.surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// The replaced panel stood in the place of a piece of the bar: this one opens out of the same piece.
void LauncherPanel::OpenFromStatusOf(LauncherPanel& old) {
    if(old.dockStatus.Live())FromDockStatus(*old.dockStatus.dock);
    else if(old.fixed.Live())FromFixedCapsule(*old.fixed.bar,old.fixed.id,old.statusButton);
    else if (old.statusSpringActive) FromStatusCapsule(old.statusButton);
    else FromStatusButton(old.statusButton);
    old.Close();
    Open();
}

void LauncherPanel::TakeSearchBarOf(LauncherPanel& old) {
    D2D1_RECT_F oldBar{};
    if (old.SharedSearchBar(oldBar) && oldBar.right > oldBar.left && oldBar.bottom > oldBar.top) {
        float os = old.surface.Scale();
        searchMorphFrom = RECT{
            old.panelScreen.left + LONG(std::lround(oldBar.left * os)),
            old.panelScreen.top + LONG(std::lround(oldBar.top * os)),
            old.panelScreen.left + LONG(std::lround(oldBar.right * os)),
            old.panelScreen.top + LONG(std::lround(oldBar.bottom * os))};
        hasSearchMorph = true;
    }
}

void LauncherPanel::OpenReplacing(LauncherPanel& old) {
    rimStill.Reset();
    topNext = old.topSide;
    if(old.statusActive)return OpenFromStatusOf(old);
    style::Reload();
    if (style::Animations() && old.surface.Visible() && (style::FluidMotion() || Reference95() || style == Style::Launcher || old.style == Style::Launcher)) {
        // Carry the dock part (in Fluid) and morph the 2D panel outline + shared search bar smoothly across Start/Apps/Search.
        auto held = old.bud.release;
        old.bud.take = nullptr;
        old.bud.release = nullptr;
        old.keepOnce = true;
        morphFrom = old.panelScreen;
        sheetUnder = old.surface.Handle();
        hasSearchMorph = false;
        sheetFromSolid = !style::Fluid() && old.SolidPlate(sheetFromColour);
        TakeSearchBarOf(old);
        Open();
        morphFrom = RECT{};
        sheetUnder = nullptr;
        hasSearchMorph = false;
        // (Giving back does nothing once another panel holds the part.)
        if (held && !bud.take) held();
        old.EndUnfold(false);
        old.FadeAway();
        if (BarCarried()) {
            old.barGiven = true;
            old.Render();
        }
        leaving = &old;
        leavingLife = old.life;
        ClipLeaving();
        SetWindowPos(old.surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    return ReplacePanelBounds(old);
}

void LauncherPanel::ClipLeaving() {
    if (!leaving) return;
    if (leavingLife.expired() || leaving->fade < 0 || !sheetMorphOnly || !unfold) {
        leaving = nullptr;
        return;
    }
    const auto shape = unfold->Shape();
    const float scale = surface.Scale(), theirs = leaving->surface.Scale();
    auto x = [&](float at) { return (panelScreen.left + at * scale - leaving->panelScreen.left) / theirs; };
    auto y = [&](float at) { return (panelScreen.top + at * scale - leaving->panelScreen.top) / theirs + leaving->originY; };
    const float corner = unfold->Corner() * scale / theirs;
    Com<ID2D1RoundedRectangleGeometry> outline;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(
        D2D1::RoundedRect(D2D1::RectF(x(shape.left), y(shape.top), x(shape.right), y(shape.bottom)), corner, corner), outline.Put());
    if (outline) leaving->surface.SetContentClip(outline.Get());
}

void LauncherPanel::FadeAway() {
    // The replaced panel: its glass goes at once (the new panel's takes its place); its content fades over 160 ms.
    if (!surface.Visible()) return;
    KillTimer(surface.Handle(), kReadTimer);
    closing = false;
    leave = -1;
    appear = 1;
    fade = 0;
    surface.SetPlateOpacity(0);
    surface.SetBackdropOpacity(0);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
    Animate();
}

void LauncherPanel::StartPanelRise(bool& unfolds) {
    rising = !replacePending && (style == Style::Rise || (style == Style::Appear && !style::Glass95()));
    rise = rising && style::Animations() ? 0 : -1;
    barGiven = false;
    Load();
    loadedAt = GetTickCount64();
    Place();
    ResetPresses();
    EndUnfold(false);
    if (unfolds) {
        rising = false;
        rise = -1;
        appear = 1;
    } else if (style == Style::Launcher) {
        // LauncherMotion.Run(opening): from .985, 7 DIP lower and 15 % opacity.
        opacity.value = .15f;
        scale.value = .985f;
        shift.value = 7;
    } else {
        appear = rising || !style::Animations() ? 1 : 0;
    }
}

void LauncherPanel::ReopenSurface(bool& reopening, const RECT& previousStatus, const bool& elastic, bool& unfolds) {
    if (!reopening) {
        StartPanelRise(unfolds);
    }
    if(statusActive){
        reference=false;rising=false;rise=-1;appear=1;
        if(!reopening || !EqualRect(&previousStatus,&statusButton)){
            if(reopening)Place();
            statusMotion.Rest(0);
            statusReveal.value = 0;
            if (statusSpringActive) rimStill.Reset();
        }
        if (statusSpringActive) {
            statusMotion.Target(true, style::Animations(), !reopening);
            surface.SetPlateOpacity(1);
            surface.SetBackdropOpacity(1);
        } else statusReveal.Start(1, .23, 1);
        surface.SetContentClip(nullptr);
    }else if(elastic){
        reference=false;rising=false;rise=-1;appear=1;seamActive=true;
        seamMotion.Target(true,style::Animations(),!reopening);
        surface.SetContentClip(nullptr);
    }else if(unfolds){
        if(reference){
            surface.SetContentClip(nullptr);
            reference=false;
        }
    }else BeginReference(reopening);
    if (statusActive || budded || (unfolds && !reopening)) {
        // The unfold moves the content itself.
    } else if (style == Style::Launcher) {
        opacity.Start(1, .2, 1);
        scale.Start(1, .28, 1);
        shift.Start(0, .28, 1);
    } else if (reopening) {
        appear = 1;
        rise = -1;
        Motion(1, 1, .5f, .5f, 0);
    }
}

// which panel, and where a slow opening spent its time.
void LauncherPanel::LogOpening(ULONGLONG began, ULONGLONG stillFrom, ULONGLONG drawFrom, ULONGLONG showFrom) const {
    ULONGLONG total = GetTickCount64() - began;
    wchar_t title[80] = L"";
    GetWindowTextW(surface.Handle(), title, 80);
    std::string name = Narrow(title);
    if (name.rfind("One TaskBar · ", 0) == 0) name = name.substr(strlen("One TaskBar · "));
    std::string line = "open " + name + " " + std::to_string(total) + " ms";
    if (total >= 150)
        line += " (content " + std::to_string(loadedAt - began) + ", backdrop " + std::to_string(drawFrom - stillFrom) + ", draw " +
                std::to_string(showFrom - drawFrom) + ", show " + std::to_string(GetTickCount64() - showFrom) + ")";
    Log("panel", line);
}

void LauncherPanel::PlacePanelSurface(bool& reopening, const bool& noActivate, ULONGLONG& began, const bool& elastic,
    bool& unfolds, ULONGLONG& stillFrom) {
    if (!reopening && !elastic && !statusActive) {
        // The band behind the edge is read while the panel is not on the screen yet.
        D2D1_COLOR_F solid{};
        rimStill.Reset();
        if (refraction::Enabled() && !PlainTint() && !SolidPlate(solid))
            rimStill = refraction::Still(panelScreen, radius * surface.Scale(), surface.Scale(), !style::Day(), true);
    }
    ULONGLONG drawFrom = GetTickCount64();
    Render();
    if (unfolds && !reopening) {
        BeginUnfold();
        if (BarCarried()) Render();
    }
    else StepMotion(0);
    ULONGLONG showFrom = GetTickCount64();
    if(dockStatus.Live())dockStatus.dock->ClaimStatusFace(this);
    surface.Show();
    if(TracksStatusFootprint()){
        RECT drawn{};
        if(VisibleFootprint(drawn))PresentStatusFace(drawn);
    }
    // The content stays over the unfolding outline.
    if (budded) SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if(!noActivate){
        SetForegroundWindow(surface.Handle());
        admin::Front(surface.Handle());
    }
    if(reopening && elastic)CompanionResumed();
    if (style::Fluid()) SetTimer(surface.Handle(), kReadTimer, 2000, nullptr);
    LogOpening(began, stillFrom, drawFrom, showFrom);
}

bool LauncherPanel::RevealPanelSurface() {
    KillTimer(surface.Handle(), kDrawingTimer);
    // Win+D, display changes and shell recovery can hide a tool window
    // outside Surface::Hide. Retire that stale pose before the next open.
    if (fade >= 0 || (surface.Visible() && (!IsWindowVisible(surface.Handle()) || IsIconic(surface.Handle()))))
        HideNow();
    if (!surface.Visible()) {
        surface.SetScenePresentation(1, true);
        surface.SetPresentation(1, true);
    }
    if (surface.Visible() && !closing) {
        fixedNext={};dockStatusNext={};
        topNext = 0;
        statusButtonNext = {};
        statusSpringNext = false;
        sourcePending = false;
        return true;
    }
    const bool pendingStatus = !IsRectEmpty(&statusButtonNext);
    if (surface.Visible() && closing && sourcePending &&
        (statusSpringActive != (pendingStatus && statusSpringNext) || fixed.Live()!=fixedNext.Live() || dockStatus.dock!=dockStatusNext.dock || (fixed.Live() && fixed.id!=fixedNext.id)))
        HideNow(); // switching between physical bars is a new origin, not a reversal of the old one
    return false;
}

void LauncherPanel::UpdateStatusButton(bool& reopening) {
    if (!reopening || sourcePending || topNext) {
        fixed=fixedNext;dockStatus=dockStatusNext;
        statusButton=statusButtonNext;
        statusActive=!activitySource&&!IsRectEmpty(&statusButton);
        statusSpringActive = statusActive && statusSpringNext;
    }
}

void LauncherPanel::Open() {
    if (RevealPanelSurface()) return;
    bool reopening=surface.Visible()&&closing;
    if (!reopening) sheetOpened = false;
    const bool noActivate=openWithoutFocus;openWithoutFocus=false;seamHoverReturn=false;
    closing = false;
    leave = -1;
    ULONGLONG began = GetTickCount64();
    loadedAt = began;
    style::Reload();
    keepOnce = false;
    if (!reopening || sourcePending || topNext) topSide = topNext;
    const RECT previousStatus=statusButton;
    UpdateStatusButton(reopening);
    topNext=0;fixedNext={};dockStatusNext={};
    statusSpringNext = false;
    sourcePending = false;
    statusButtonNext={};
    const bool elastic=CompanionAnchorWidth()>0 && !activitySource;
    const auto* icon = FolderOrigin();
    bool unfolds = !statusActive && !elastic && ((icon && !IsRectEmpty(icon)) || style::FluidMotion() || !IsRectEmpty(&morphFrom) || (activitySource && style::Glass95())) && style::Animations();
    if (reopening && budded) {
        // Turned around on the way back: it goes on from where it stands.
        if (bloom < 0) bloom = 0;
        unfolds = false;
    }
    ReopenSurface(reopening, previousStatus, elastic, unfolds);
    // The lights of liquid glass, from where the pointer is along the panel.
    float blur = 0, saturation = 1;
    lit = !statusActive && !elastic && !reopening && style::Animations() && style::LiquidBackdrop(false, blur, saturation) ? 0 : -1;
    POINT pointer{};
    GetCursorPos(&pointer);
    LONG across = std::max<LONG>(1, panelScreen.right - panelScreen.left);
    litFrom = std::clamp(float(pointer.x - panelScreen.left) / float(across), 0.f, 1.f);
    ULONGLONG stillFrom = GetTickCount64();
    PlacePanelSurface(reopening, noActivate, began, elastic, unfolds, stillFrom);
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &LauncherPanel::OutsideHook, GetModuleHandleW(nullptr), 0);
    Animate();
}

void LauncherPanel::FoldToSource() {
    // The same steps backwards from where they stand, faster.
    foldFrom = bloom < 0 ? FluidUnfold::kBack : std::min(bloom, FluidUnfold::kBack);
    foldSpan = std::max(.06, FluidUnfold::kCloseSeconds * foldFrom / FluidUnfold::kBack);
    folding = 0;
    FrameClock::Instance().Stop(unfold.get());
    // Closing goes back into the dock, whatever the panel opened out of.
    if (bud.sheet && !activitySource && !FolderOrigin()) {
        Bud part{};
        if (topSide) bud.source = TopPart();
        else if (budPlan && budPlan(this, part)) bud.source = part.source;
        bud.sheet = false;
        unfold->Begin(panelScreen, radius, IsRectEmpty(&bud.source) ? nullptr : &bud, legibility);
    } else if (bloom < 0) {
        unfold->Begin(panelScreen, radius, IsRectEmpty(&bud.source) ? nullptr : &bud, legibility);
    }
    bloom = foldFrom;
    surface.SetPlateOpacity(0);
    surface.SetBackdropOpacity(0);
    SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ShowUnfoldFrame();
}

void LauncherPanel::AnimatePanelClose() {
    if (appear < 1) {
        // Closing during the opening: the glass is finished at once, as PanelMorph.Finish.
        appear = 1;
        DrawGlass(D2D1::RectF(0, 0, width, height));
        surface.SetPlateOpacity(1);
        surface.SetBackdropOpacity(1);
    }
    leave = 0;
    rise = -1;
}

void LauncherPanel::CloseStatusFace() {
    if (statusSpringActive) {
        statusMotion.Target(false, true);
        surface.SetPresentation(1, IsOwnedStatusFace());
    } else statusReveal.Start(0, .145, 1);
    if(outside)UnhookWindowsHookEx(outside);
    outside=nullptr;
    Animate();
}

void LauncherPanel::Close() {
    if (!surface.Visible() || closing) return;
    if (!style::Animations()) {
        HideNow();
        return;
    }
    Leaving();
    closing=true;
    KillTimer(surface.Handle(),kReadTimer);
    if(statusActive)return CloseStatusFace();
    if(seamActive){seamMotion.Target(false,style::Animations());Animate();return;}
    if (budded) {
        FoldToSource();
    } else if (reference) {
        referencePhase.Start(0, std::max(.08, .24 * referencePhase.value), 1);
    } else if (sheetOpened && Reference95()) {
        // Opened by taking another panel's outline over: it leaves as one opened from the dock does, glass and content together.
        reference = true;
        referencePhase = Tween{};
        referencePhase.value = 1;
        referencePhase.Start(0, .24, 1);
    } else if (style == Style::Launcher) {
        // LauncherMotion.Run(closing): 160 ms to 0 opacity, .99 and 7 DIP lower.
        opacity.Start(0, .16, 1);
        scale.Start(.99f, .16, 1);
        shift.Start(7, .16, 1);
    } else {
        AnimatePanelClose();
    }
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Animate();
}

void LauncherPanel::SetUpperFullscreenScene(float opacity, bool interactive, bool parked) {
    if (!style::companionBar || (!statusActive && !topSide && !seamActive) || !surface.Visible()) return;
    if (parked) HideNow();
    else surface.SetScenePresentation(opacity, interactive);
}

void LauncherPanel::HidePanelSurface(const bool& wasStatus) {
    statusActive = false;
    statusSpringActive = false;
    statusPainted = false;
    statusButton = {};
    statusMotion.Rest(0);
    if(seamActive){seamHoverReturn=false;seamActive=false;seamMotion.Rest(0);surface.ResetElasticPose();}
    ringActive = orbTucked = false;
    if (!surface.Visible()) {
        ReleaseActivity();
        return;
    }
    if (!closing) Leaving();
    KillTimer(surface.Handle(), kReadTimer);
    KillTimer(surface.Handle(), kIconRetryTimer);
    iconRetryPending = false;
    FrameClock::Instance().Stop(this);
    EndUnfold(true);
    ReleaseActivity();
    keepOnce = false;
    const bool faded = fade >= 0;
    fade = -1;
    replacing = false;
    closing = false;
    leave = -1;
    appear = 1;
    rise = -1;
    if (reference || faded) surface.SetContentClip(nullptr);
    reference = false;
    referencePhase = Tween{};
    surface.Hide();
    surface.SetScenePresentation(1, true);
    if (wasStatus) surface.SetPresentation(1, true);
    DeferDrawingRetirement();
    rimStillBitmap.Reset();
    rimStillSource.Reset();
    rimStillContext = nullptr;
    Motion(1, 1, .5f, .5f, 0);
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
}

void LauncherPanel::HideNow() {
    const bool wasStatus = statusSpringActive;
    // Restore the real clock before retiring its replacement; make this atomic to the UI loop.
    if(TracksStatusFootprint())PresentStatusFace({});
    fixed={};dockStatus={};fixedReturnPressed=false;
    return HidePanelSurface(wasStatus);
}

bool LauncherPanel::StepStatusMotion(double seconds) {
    if (statusPainted && !statusMotion.moving && !closing) return false;
    statusMotion.Step(seconds);
    if (closing && !statusMotion.moving) {
        HideNow();
        return false;
    }
    const float scale = surface.Scale();
    const float compactWidth = std::clamp((statusButton.right - statusButton.left) / scale, 1.f, width);
    const float compactHeight = std::clamp((statusButton.bottom - statusButton.top) / scale, 1.f, height);
    const float compactLeft = std::clamp(statusAnchorX - compactWidth / 2, 0.f, width - compactWidth);
    const auto pose = companion_motion::Panel(float(statusMotion.value), compactLeft, compactWidth, compactHeight, width, height);
    // The card stays in the monitor's work area: reserve only the available vertical spring travel.
    // The physical viewport, rounded glass clip and input region always describe the same frame.
    const float w = std::clamp(pose.w, 1.f, width);
    const float x = std::clamp(pose.x, 0.f, width - w);
    const float progress = std::clamp(float(statusMotion.value), 0.f, 1.f);
    const float top = -originY * (1 - progress);
    const float h = std::clamp(pose.h, 1.f, frameHeight - originY - top);
    const float corner = std::min(radius, std::min(w, h) / 2);
    statusPose = {x, top, x + w, top + h};
    DrawGlass(statusPose, corner);
    statusPainted = true;
    surface.SetInputArea({x, top + originY, x + w, top + h + originY}, corner);
    // At the seam the real pill is underneath this host. Blend the two without exposing a second face.
    const float plate = float(Smooth(0, .22, progress));
    surface.SetPlateOpacity(IsOwnedStatusFace()?1.f:plate);
    surface.SetBackdropOpacity(IsOwnedStatusFace()?1.f:plate);
    const float ink = float(statusMotion.Ink());
    surface.SetPresentation(1, IsOwnedStatusFace() || (!closing && ink >= .90f));
    Motion(ink, 1, .5f, 0, 0);
    if((TracksStatusFootprint()) && surface.Visible()){
        RECT drawn{};
        if(VisibleFootprint(drawn))PresentStatusFace(drawn);
    }
    return statusMotion.moving;
}

bool LauncherPanel::StepPanelRise(double& seconds) {
    if (rising) {
        if (rise < 0) return false;
        rise += seconds;
        // Motion.Launcher(opening): scale and rise on SwiftEase (9.5) or a snappy spring over 340 ms, opacity over 135 ms.
        double t = std::min(1.0, rise / .34);
        float k = float(style::Glass95() ? SwiftPosition(t) : SpringPosition(t, .86));
        float shown = .12f + .88f * float(SpringPosition(std::min(1.0, rise / .135), 1));
        Motion(shown, .965f + .035f * k, .5f, 1, 12 * (1 - k));
        // The rows are drawn into the content: draw it again while they arrive (the last of nine ends 524 ms in).
        if (style::Glass95() && seconds > 0) Render();
        if (rise < (style::Glass95() ? .53 : .34)) return true;
        rise = -1;
        Motion(1, 1, .5f, .5f, 0);
        Render();
        return false;
    }
    if (appear < 1 || seconds == 0) {
        appear = std::min(1.0, appear + seconds / kAppearSeconds);
        double t = appear;
        float k = float(SpringPosition(t, .88));
        // PanelMorph.Appear: 3 % in at the sides, the top 8 % lower (PopFromTop false).
        float insetX = width * .03f, insetY = height * .04f * 2;
        D2D1_RECT_F shape = D2D1::RectF(insetX * (1 - k), insetY * (1 - k), width - insetX * (1 - k), height);
        DrawGlass(shape);
        float glass = float(Smooth(0, .7, t)), arrive = float(Smooth(.05, 1, t));
        surface.SetPlateOpacity(glass);
        surface.SetBackdropOpacity(glass);
        Motion(arrive, .975f + .025f * arrive, .5f, .5f, 0);
        return appear < 1;
    }
    return false;
}

std::optional<bool> LauncherPanel::StepSurfaceMotion(double& seconds) {
    if (statusSpringActive) return StepStatusMotion(seconds);
    if (statusActive) {
        statusReveal.Step(seconds);
        const float amount = std::clamp(statusReveal.value, 0.f, 1.f);
        surface.SetPlateOpacity(amount);
        surface.SetBackdropOpacity(amount);
        Motion(amount, 1, statusPivot, 0, -(1 - amount) * 6);
        return statusReveal.Moving();
    }
    if(seamActive){
        if(seconds>0)seamMotion.Step(seconds);
        float cw=std::clamp(CompanionAnchorWidth(),30.f,width),ch=std::clamp(TopBar::Height()*.76f,13.f,26.f);
        auto p=companion_motion::Panel(float(seamMotion.value),(width-cw)/2,cw,ch,width,height);
        surface.ElasticPose(seamPadding+p.x,p.y,p.w,p.h,width,height,16);
        surface.SetContentMotion(float(seamMotion.Ink()),1,0,0,0);
        if(closing&&!seamMotion.moving){HideNow();return false;}
        return seamMotion.moving;
    }
    if (budded && (bloom >= 0 || closing)) return bloom >= 0 && StepUnfold(seconds);
    if (fade >= 0) {
        fade = std::min(1.0, fade + seconds / kReplaceSeconds);
        float gone = float(Smooth(0, .5, fade));
        Motion(1 - gone, 1 - .035f * gone, .5f, .5f, 0);
        if (fade < 1) return true;
        fade = -1;
        surface.Hide();
        surface.SetContentClip(nullptr);
        DeferDrawingRetirement();
        Motion(1, 1, .5f, .5f, 0);
        surface.SetPlateOpacity(1);
        surface.SetBackdropOpacity(1);
        return false;
    }
    return std::nullopt;
}

// One frame of the panel's own motion; true while it moves.
bool LauncherPanel::StepMotion(double seconds) {
    if (auto outcome = StepSurfaceMotion(seconds)) return *outcome;
    if (replacing && appear < 1) {
        // PanelMorph.Replace (Legacy, glass not faded): the outline springs from the old one (.88), the content fades in
        // from 32 % and grows from .975.
        appear = std::min(1.0, appear + seconds / kReplaceSeconds);
        double t = appear;
        float k = float(SpringPosition(t, .88));
        D2D1_RECT_F shape = D2D1::RectF(replaceFrom.left + (0 - replaceFrom.left) * k, replaceFrom.top + (0 - replaceFrom.top) * k,
                                        replaceFrom.right + (width - replaceFrom.right) * k, replaceFrom.bottom + (height - replaceFrom.bottom) * k);
        DrawGlass(shape);
        surface.SetPlateOpacity(1);
        surface.SetBackdropOpacity(1);
        float arrive = float(Smooth(.32, 1, t));
        Motion(arrive, .975f + .025f * arrive, .5f, .5f, 0);
        if (appear >= 1) DrawGlass(D2D1::RectF(0, 0, width, height));
        return appear < 1;
    }
    if (reference) return StepReference(seconds);
    if (style == Style::Launcher) {
        opacity.Step(seconds);
        scale.Step(seconds);
        shift.Step(seconds);
        Motion(opacity.value, scale.value, .5f, 1, shift.value);
        return opacity.Moving() || scale.Moving() || shift.Moving();
    }
    if (leave >= 0) {
        // Motion.Launcher(closing): Smooth tween to .985, 12 DIP lower and transparent in 145 ms.
        leave = std::min(1.0, leave + seconds / kLeaveSeconds);
        float k = float(SpringPosition(leave, 1));
        Motion(1 - k, 1 - .015f * k, .5f, 1, 12 * k);
        return leave < 1;
    }
    return StepPanelRise(seconds);
}

void LauncherPanel::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        const double userPace = style::Pace();
        const bool upper = statusSpringActive || seamActive || (style::companionBar && topSide);
        const double paced = upper ? companion_motion::UpperDelta(seconds, userPace) : seconds * userPace;
        bool moving = StepMotion(paced);
        moving = StepArrival(paced) || moving;
        moving = StepLights(paced) || moving;
        bool pressing = false;
        for (auto& [id, press] : presses) {
            press.Step(seconds);
            pressing = pressing || press.Moving();
        }
        if (pressing) RenderSoon();
        moving = moving || pressing;
        if (!moving && closing) {
            closing = false;
            leave = -1;
            surface.Hide();
            DeferDrawingRetirement();
            Motion(1, 1, .5f, .5f, 0);
            surface.SetPlateOpacity(1);
            surface.SetBackdropOpacity(1);
            if (hooked == this) hooked = nullptr;
        }
        return moving;
    });
}

void LauncherPanel::Render() {
    spots.clear();
    names.clear();
    named = access::Asked();
    if (!elements.empty()) {
        lastElements = std::move(elements);
        lastStarts = std::move(starts);
    }
    elements.clear();
    starts.clear();
    pressOrder = 0;
    surface.Draw([&](ID2D1DeviceContext* context) {
        Content(context);
        if((fixed.Live()||dockStatus.Live()) && IsOwnedStatusFace()){
            Com<ID2D1SolidColorBrush> brush;auto ink=material::Muted();ink.a*=.65f;
            if(SUCCEEDED(context->CreateSolidColorBrush(ink,brush.Put())))
                context->FillRoundedRectangle({{width*.5f-13,6,width*.5f+13,9},1.5f,1.5f},brush.Get());
        }
        DrawOrb(context);
        DrawKeyed(context);
    });
    TrackFocus();
    if (Visible() && Icons::HasPendingRetry() && !iconRetryPending)
        iconRetryPending = SetTimer(surface.Handle(), kIconRetryTimer, 1200, nullptr) != 0;
}

// The frame follows its element as the list moves, and goes over to another one when the current one changes.
void LauncherPanel::TrackFocus() {
    if (!KeepsFocus() || !style::FluidMotion() || closing) return;
    if (ringActive && budded) return;
    D2D1_RECT_F box{};
    float corner = 0;
    if (!OrbTarget(box, corner) || box.right <= box.left || box.bottom <= box.top) return;
    int key = FocusKey();
    bool known = focusBox.right > focusBox.left;
    if (known && key != focusKey && style::Animations()) {
        focusFrom = focusBox;
        focusFromCorner = focusCorner;
        focusMove = 0;
        Animate();
    }
    bool first = !known;
    focusKey = key;
    focusBox = box;
    focusCorner = corner;
    if (first) Animate();
}

void LauncherPanel::AimArrivalRing(double& seconds) {
    // Where the element being made now is; after the last one, where the current one is.
    double turn = arriving < 0 ? 1e6 : (arriving - kSplitStart - .08) / kSplitStep;
    auto centre = [](const D2D1_RECT_F& r) { return D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2); };
    D2D1_POINT_2F aim = ringStart;
    double before = -5;
    bool past = true;
    for (const auto& [order, rect] : elements) {
        D2D1_POINT_2F next = centre(rect);
        if (order >= turn) {
            float k = float(std::clamp((turn - before) / std::max(.01, order - before), 0.0, 1.0));
            aim = D2D1::Point2F(aim.x + (next.x - aim.x) * k, aim.y + (next.y - aim.y) * k);
            past = false;
            break;
        }
        aim = next;
        before = order;
    }
    D2D1_RECT_F box{};
    float corner = 0;
    if (past && OrbTarget(box, corner) && box.right > box.left) aim = centre(box);
    float pull = 1 - std::exp(-float(seconds) * 18);
    ringAt = D2D1::Point2F(ringAt.x + (aim.x - ringAt.x) * pull, ringAt.y + (aim.y - ringAt.y) * pull);
    if (orbMorph >= 0) orbMorph += seconds;
    // It leaves for the frame when everything is made, and waits while something is still being looked for (8 s).
    else if (past && (std::hypot(aim.x - ringAt.x, aim.y - ringAt.y) < 8 || arriving == -2) && (!FluidLoading() || orbSpun > 8))
        orbMorph = 0;
    if (orbMorph >= kMorphSeconds) ringActive = false;
}

bool LauncherPanel::StepArrival(double seconds) {
    bool moved = false;
    if (focusMove >= 0) {
        focusMove += seconds;
        if (focusMove >= .6) focusMove = -1;
        moved = true;
    }
    if (!budded || closing || arriving == -1) {
        if (!budded || closing) arriving = -1;
        if (moved) Render();
        return focusMove >= 0;
    }
    bool rows = arriving >= 0, ring = ringActive;
    if (rows) {
        arriving += seconds;
        if (arriving >= kArrivalSeconds) arriving = -2;
    }
    if (ring) {
        orbSpun += seconds;
        if (FluidLoading()) {
            orbTucked = true;
            orbMorph = -1;
            ringAt = D2D1::Point2F(width / 2, -4);
        } else if (orbTucked) {
            orbMorph = orbMorph < 0 ? 0 : orbMorph + seconds;
            if (orbMorph >= kMorphSeconds) {
                ringActive = orbTucked = false;
            }
        } else {
            AimArrivalRing(seconds);
        }
    }
    if (rows || ring || moved) Render();
    return arriving >= 0 || ringActive || focusMove >= 0;
}

bool LauncherPanel::HasLoadingClock() const {
    return ringActive && orbTucked && surface.Visible() && FrameClock::Instance().Running(this);
}

void LauncherPanel::RestartOrb() {
    if (!budded || closing || !surface.Visible() || ringActive) return;
    orbSpun = 0;
    orbMorph = -1;
    orbTucked = FluidLoading();
    ringStart = ringAt = D2D1::Point2F(width / 2, 34);
    ringActive = true;
    focusBox = D2D1_RECT_F{};
    Animate();
}

D2D1_POINT_2F LauncherPanel::PressedPoint() const {
    if (!PtInRect(&panelScreen, pressedAt)) return D2D1::Point2F(width / 2, height - 11);
    float scale = surface.Scale();
    return D2D1::Point2F((pressedAt.x - panelScreen.left) / scale, (pressedAt.y - panelScreen.top) / scale);
}

void LauncherPanel::Recreate(D2D1_POINT_2F from) {
    if (!budded || closing || !surface.Visible() || !style::FluidMotion() || !style::Animations()) return;
    arriving = 0;
    orbSpun = 0;
    orbMorph = -1;
    orbTucked = FluidLoading();
    ringStart = ringAt = from;
    ringActive = true;
    focusBox = D2D1_RECT_F{};
    focusMove = -1;
    Animate();
}

void LauncherPanel::DrawTimedOrb(ID2D1DeviceContext*& context, const float& ring, float& turn, auto& frame) {
    if (arriving == -1) return;  // the unfold draws it
    if (orbTucked || FluidLoading()) {
        const float fade = FluidLoading() ? 1.f : 1 - float(std::clamp(orbMorph / kMorphSeconds, 0.0, 1.0));
        const auto tucked = D2D1::Point2F(width / 2, -4 - 10 * (1 - fade));
        context->PushAxisAlignedClip(D2D1::RectF(0, 0, width, height), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        fluid_look::Orb(context, tucked, ring, turn, fade);
        context->PopAxisAlignedClip();
        return;
    }
    if (orbMorph < 0) {
        fluid_look::Orb(context, ringAt, ring, turn);
        return;
    }
    float time = float(std::min(1.0, orbMorph / kMorphSeconds));
    D2D1_RECT_F box{};
    float corner = 0;
    if (OrbTarget(box, corner) && box.right > box.left && box.bottom > box.top)
        frame(ringAt, box, corner, float(SpringPosition(time, .86)));
    else
        fluid_look::Orb(context, ringAt, ring * (1 - .5f * time), turn, 1 - time);
    return;
}

void LauncherPanel::DrawOrb(ID2D1DeviceContext* context) {
    if (!style::FluidMotion() || closing) return;
    constexpr float ring = 11;
    float turn = .55f + float(orbSpun) * 2.2f;
    auto centre = [](const D2D1_RECT_F& r) { return D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2); };
    // The ring opening into an element's frame: `grown` 0 is the ring at `from`, 1 the frame with the element's own
    // curve and line.
    auto frame = [&](D2D1_POINT_2F from, const D2D1_RECT_F& box, float corner, float grown) {
        auto mix = [grown](float a, float b) { return a + (b - a) * grown; };
        D2D1_RECT_F shape = D2D1::RectF(mix(from.x - ring, box.left), mix(from.y - ring, box.top), mix(from.x + ring, box.right), mix(from.y + ring, box.bottom));
        float r = std::max(0.f, std::min(mix(ring, corner), std::min(shape.right - shape.left, shape.bottom - shape.top) / 2));
        fluid_look::Rim(context, shape, r, mix(ring * .42f, 2.2f), turn, 1);
    };
    if (budded && ringActive) {
        return DrawTimedOrb(context, ring, turn, frame);
    }
    if (!KeepsFocus() || focusBox.right <= focusBox.left) return;
    if (focusMove < 0) {
        frame(centre(focusBox), focusBox, focusCorner, 1);
        return;
    }
    // The old frame draws up into the ring, the ring crosses over, and opens round the new one.
    D2D1_POINT_2F from = centre(focusFrom), to = centre(focusBox);
    float t = float(focusMove);
    if (t < .18f)
        frame(from, focusFrom, focusFromCorner, 1 - float(Smooth(0, .18, t)));
    else if (t < .34f) {
        float k = float(Smooth(.18, .34, t));
        fluid_look::Orb(context, D2D1::Point2F(from.x + (to.x - from.x) * k, from.y + (to.y - from.y) * k), ring, turn + t * 3);
    } else {
        frame(to, focusBox, focusCorner, float(SpringPosition(std::clamp((t - .34) / .26, 0.0, 1.0), .86)));
    }
}

void LauncherPanel::RevealRow(ID2D1DeviceContext* context, int index, const std::function<void()>& body) {
    if (reference && referencePhase.Moving() && !closing) {
        float delay = .025f * std::clamp(index, 0, 8);
        float k = float(SwiftPosition((referencePhase.value - .08f - delay) / (.86f - delay)));
        D2D1_MATRIX_3X2_F outer;
        context->GetTransform(&outer);
        context->SetTransform(D2D1::Matrix3x2F::Translation(0, (topSide ? -1.f : 1.f) * 8 * (1 - k)) * outer);
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                               D2D1::IdentityMatrix(), k), nullptr);
        body();
        context->PopLayer();
        context->SetTransform(outer);
        return;
    }
    if (budded && style::FluidMotion() && !closing && arriving != -2) {
        // The Fluid UI: the words that are not made by the ring come up out of nothing, a row after a row.
        float t = arriving < 0 ? 0.f : float(std::clamp((arriving - .03 * std::min(index, 8)) / .32, 0.0, 1.0));
        if (index < 2 && arriving >= 0) t = std::max(t, .01f);
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                                  std::max(t, 0.f)),
                           nullptr);
        body();
        context->PopLayer();
        return;
    }
    if (rise < 0 || !style::Glass95()) {
        body();
        return;
    }
    float k = float(SwiftPosition((rise - .07 - .028 * std::min(index, 8)) / .23));
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0, 9 * (1 - k)) * outer);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), k), nullptr);
    body();
    context->PopLayer();
    context->SetTransform(outer);
}

void LauncherPanel::CreateElementShape(ID2D1DeviceContext*& context, D2D1_RECT_F& parent, bool& fromRing, double& progress,
    float& drop, D2D1_RECT_F& shape, float& r) {
    // The neck still holding it to the parent, thinning as they part.
    if (!fromRing) {
        float gapAcross = std::max(shape.left - parent.right, parent.left - shape.right);
        float gapDown = std::max(shape.top - parent.bottom, parent.top - shape.bottom);
        bool sideways = gapAcross > gapDown;
        float gap = sideways ? gapAcross : gapDown;
        float held = (1 - float(Smooth(.36, .66, progress))) * (1 - std::clamp(gap / 52.f, 0.f, 1.f));
        if (gap > -5) fluid_look::Thread(context, parent, shape, sideways, std::min(drop * 1.5f, 18.f) * held, float(Smooth(.04, .16, progress)));
    }
    // A solid white drop that clears into an empty glass capsule as it opens.
    float solid = float(Smooth(0, .1, progress)) * (1 - float(Smooth(.3, .64, progress)));
    if (solid > .01f) {
        Com<ID2D1SolidColorBrush> wet;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, (style::Day() ? .95f : .5f) * solid), wet.Put());
        if (wet) context->FillRoundedRectangle(D2D1::RoundedRect(shape, r, r), wet.Get());
    }
    fluid_look::Ghost(context, shape, r, float(Smooth(.2, .4, progress)) * (1 - float(Smooth(.78, 1, progress))));
}

void LauncherPanel::ResolveElementRect(float& order, const D2D1_RECT_F& rect, D2D1_POINT_2F& to, D2D1_RECT_F& parent,
    bool& fromRing, float& nearest, float& parentOrder) {
    for (const auto& [other, box] : lastElements) {
        if (other >= order) break;
        float dx = (box.left + box.right) / 2 - to.x, dy = (box.top + box.bottom) / 2 - to.y;
        // Not the card an element sits inside: it buds off a neighbour or an earlier piece.
        if (box.left <= rect.left && box.right >= rect.right && box.top <= rect.top && box.bottom >= rect.bottom) continue;
        if (dx * dx + dy * dy < nearest) {
            nearest = dx * dx + dy * dy;
            parent = box;
            parentOrder = other;
            fromRing = false;
        }
    }
}

void LauncherPanel::DrawElementHead(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, auto& run, float& turn,
    double& progress, D2D1_RECT_F& shape, float& r) {
    // The light then fills it from the left.
    float head = float(Smooth(.62, 1, progress));
    if (head > 0) {
        fluid_look::Reveal(context, rect, head, run);
        fluid_look::Sweep(context, shape, r, head);
    }
    fluid_look::Rim(context, shape, r, 1.2f, turn + float(1 - progress) * .6f, float(Smooth(.1, .3, progress)) * (1 - .38f * float(Smooth(.78, 1, progress))));
}

void LauncherPanel::StartHeldMotion(bool& fromRing, float& parentOrder, double& begins) {
    if (!fromRing) {
        auto held = lastStarts.find(parentOrder);
        if (held != lastStarts.end()) begins = std::max(begins, held->second + kChainStep);
    }
    begins = std::min(begins, kChainLast);
}

void LauncherPanel::ResolveParentBounds(const D2D1_RECT_F& rect, D2D1_POINT_2F& to, D2D1_RECT_F& parent, float& pw, float& ph,
    D2D1_POINT_2F& from, float& bead, D2D1_POINT_2F& start) {
    float inX = std::min(bead + 4, pw / 2), inY = std::min(bead + 4, ph / 2);
    float gapX = std::max(rect.left - parent.right, parent.left - rect.right), gapY = std::max(rect.top - parent.bottom, parent.top - rect.bottom);
    if (gapY >= gapX)
        start = D2D1::Point2F(std::clamp(to.x, parent.left + inX, parent.right - inX), to.y > from.y ? parent.bottom - 2 : parent.top + 2);
    else
        start = D2D1::Point2F(to.x > from.x ? parent.right - 2 : parent.left + 2, std::clamp(to.y, parent.top + inY, parent.bottom - inY));
}

bool LauncherPanel::SelectElementMotion(ID2D1DeviceContext*& context, float& order, auto& body, auto& run) {
    if (!style::FluidMotion()) {
        if (reference && !inElement) RevealRow(context, int(order), run);
        else body();
        return true;
    }
    return false;
}

bool LauncherPanel::PaintElementRim(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, float& corner, bool& keepRim,
    auto& run, float& turn, double& progress) {
    if (progress >= 1) {
        run();
        if (keepRim) fluid_look::Rim(context, rect, corner, 1.1f, turn, .62f);
        return true;
    }
    return false;
}

void LauncherPanel::ApplyParentShape(ID2D1DeviceContext*& context, float& order, const D2D1_RECT_F& rect, float& corner,
    bool& keepRim, auto& run, float& width, float& height) {
    corner = std::min(corner, std::min(width, height) / 2);
    float turn = order * .11f;
    double seconds = Arrived();
    D2D1_POINT_2F to = D2D1::Point2F((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    // Where it drips from: the nearest element before it, or the ring.
    D2D1_RECT_F parent = D2D1::RectF(ringStart.x - 11, ringStart.y - 11, ringStart.x + 11, ringStart.y + 11);
    bool fromRing = true;
    float nearest = 1e12f, parentOrder = 0;
    ResolveElementRect(order, rect, to, parent, fromRing, nearest, parentOrder);
    double begins = kSplitStart + order * kSplitStep;
    StartHeldMotion(fromRing, parentOrder, begins);
    starts[order] = begins;
    double p = seconds >= 100 ? 1 : std::clamp((seconds - begins) / kSplitSeconds, 0.0, 1.0);
    if (PaintElementRim(context, rect, corner, keepRim, run, turn, p)) return;
    if (seconds < 0 || p <= 0) return;

    float pw = parent.right - parent.left, ph = parent.bottom - parent.top;
    D2D1_POINT_2F from = D2D1::Point2F((parent.left + parent.right) / 2, (parent.top + parent.bottom) / 2);
    // The drop leaves the parent's edge that faces the piece, as near to it as that edge reaches.
    float bead = fromRing ? 11.f : std::clamp(std::min({width, height, pw, ph}) * .3f, 5.f, 12.f);
    D2D1_POINT_2F start = from;
    if (!fromRing) {
        ResolveParentBounds(rect, to, parent, pw, ph, from, bead, start);
    }
    // It swells on the edge, falls away as a drop and only then opens into the piece's own shape.
    float drop = fromRing ? bead : bead * float(Smooth(0, .22, p));
    float travel = float(SpringPosition(std::clamp((p - .16) / .46, 0.0, 1.0), .76));
    float spread = float(SpringPosition(std::clamp((p - .34) / .42, 0.0, 1.0), .72));
    D2D1_POINT_2F at = D2D1::Point2F(start.x + (to.x - start.x) * travel, start.y + (to.y - start.y) * travel);
    float across = drop + (width / 2 - drop) * spread, down = drop + (height / 2 - drop) * spread;
    D2D1_RECT_F shape = D2D1::RectF(at.x - across, at.y - down, at.x + across, at.y + down);
    if (shape.right - shape.left < 2 || shape.bottom - shape.top < 2) return;
    float r = std::min(drop + (corner - drop) * std::clamp(spread, 0.f, 1.f), std::min(shape.right - shape.left, shape.bottom - shape.top) / 2);

    CreateElementShape(context, parent, fromRing, p, drop, shape, r);
    DrawElementHead(context, rect, run, turn, p, shape, r);
}

// The element code of before the film's rise: a bead swells off a neighbour, draws away as an empty pill and a light
// fills it.
void LauncherPanel::Element(ID2D1DeviceContext* context, float order, const D2D1_RECT_F& rect, float corner, const std::function<void()>& body,
                            bool keepRim) {
    bool outer = inElement;
    auto run = [&] {
        inElement = true;
        body();
        inElement = outer;
    };
    if (SelectElementMotion(context, order, body, run)) return;
    elements[order] = rect;
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    return ApplyParentShape(context, order, rect, corner, keepRim, run, w, h);
}

void LauncherPanel::Bare(ID2D1DeviceContext* context, float order, const D2D1_RECT_F& rect, const std::function<void()>& body) {
    if (!style::FluidMotion()) {
        body();
        return;
    }
    bool outer = inElement;
    auto run = [&] {
        inElement = true;
        body();
        inElement = outer;
    };
    double seconds = Arrived();
    double p = seconds >= 100 ? 1 : std::clamp((seconds - std::min(kSplitStart + order * kSplitStep, kChainLast)) / kSplitSeconds, 0.0, 1.0);
    if (p >= 1) run();
    else if (float head = float(Smooth(.62, 1, p)); seconds >= 0 && head > 0) fluid_look::Reveal(context, rect, head, run);
}

float LauncherPanel::Turn(const D2D1_RECT_F& rect) {
    float dx = (rect.left + rect.right) / 2 - ringStart.x, dy = (rect.top + rect.bottom) / 2 - ringStart.y;
    return 24 * std::min(1.f, std::hypot(dx, dy) / std::max(1.f, std::hypot(width, height))) + .001f * float(pressOrder++ % 900);
}

void LauncherPanel::Press(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body, float face) {
    if (access::Asked() && !inert) {
        access::Naming naming;
        DrawPress(context, id, rect, body, face);
        names[id] = naming.Name();
        return;
    }
    DrawPress(context, id, rect, body, face);
}

void LauncherPanel::DrawPress(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body, float face) {
    if (inert) {
        body();
        return;
    }
    spots.push_back(SpotRect{rect, id});
    auto draw = [&] {
        if (!style::FluidMotion() || !AutoElements() || inElement || Arrived() >= 100) {
            body();
            return;
        }
        if (face >= 0) Element(context, Turn(rect), rect, face, body, false);
        else Bare(context, Turn(rect), rect, body);
    };
    auto found = presses.find(id);
    if (found == presses.end() || found->second.AtRest()) {
        draw();
        return;
    }
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    float s = found->second.scale.value;
    D2D1_POINT_2F centre = D2D1::Point2F((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    context->SetTransform(D2D1::Matrix3x2F::Scale(s, s, centre) * outer);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                              found->second.opacity.value),
                       nullptr);
    draw();
    context->PopLayer();
    context->SetTransform(outer);
}

void LauncherPanel::ClipSpots(size_t from, const D2D1_RECT_F& view) {
    for (size_t i = from; i < spots.size(); ++i) {
        D2D1_RECT_F& r = spots[i].rect;
        r = D2D1::RectF(std::max(r.left, view.left), std::max(r.top, view.top), std::min(r.right, view.right), std::min(r.bottom, view.bottom));
    }
}

int LauncherPanel::HitTest(float x, float y) const {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return kNone;
}

bool LauncherPanel::HandlePanelRelease(UINT& message, LPARAM& lParam, float& scale) {
    if((fixed.Live()||dockStatus.Live())&&IsOwnedStatusFace() && (message==WM_LBUTTONDOWN||message==WM_LBUTTONUP)){
        POINT at{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};const float x=at.x/scale,y=at.y/scale-originY;
        ClientToScreen(surface.Handle(),&at);
        const bool onSource=PtInRect(&statusButton,at)!=FALSE;
        const bool onReturn=(!statusMotion.moving && ((std::abs(x-width*.5f)<=26 && y>=0 && y<=17) ||
            (onSource && (fixed.speakerHover || HitTest(x,y)==kNone)))) || (onSource && statusMotion.moving);
        if(message==WM_LBUTTONDOWN && onReturn){fixedReturnPressed=true;return true;}
        if(message==WM_LBUTTONUP && fixedReturnPressed){
            fixedReturnPressed=false;
            if(onReturn){
                if(closing)Open();
                else if(fixed.speakerHover&&onSource)fixed.bar->ActivateFixedSpeaker();
                else Close();
            }
            return true;
        }
    }
    if(IsOwnedStatusFace() && statusMotion.moving && (closing || statusMotion.Ink()<.90) &&
       (message==WM_LBUTTONDOWN || message==WM_LBUTTONUP)){
        if(message==WM_LBUTTONUP){
            POINT p{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
            ClientToScreen(surface.Handle(),&p);
            if(PtInRect(&statusButton,p)){
                if(closing)Open();else Close();
            }
        }
        return true; // Never activate a date which is still dissolving into view.
    }
    // The sheet's delayed rows are not at their final hit locations until the arrival has nearly settled.
    if (reference && referencePhase.Moving() && referencePhase.value < .985f &&
        (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_RBUTTONUP || message == WM_MOUSEMOVE)) {
        return true;
    }
    return false;
}

bool LauncherPanel::ResetPanelHover(LPARAM& lParam, float& scale) {
    if(closing && seamHoverReturn){openWithoutFocus=true;Open();}
    if (closing) return true;
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    int next = HitTest(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale - originY);
    if (next != kNone && (Plain(next) || !Enabled(next))) next = kNone;
    if (next != hover) {
        if (hover != kNone) presses[hover].Leave();
        hover = next;
        if (hover != kNone) presses[hover].Enter();
        Animate();
    }
    return true;
}

void LauncherPanel::AdvanceStatusMotion() {
    if (statusSpringActive) {
        statusPainted = false;
        StepStatusMotion(0);
    }
    else DrawGlass(D2D1::RectF(0, 0, width, height));
}

void LauncherPanel::CheckPanelCursor() {
    POINT cursor;
    GetCursorPos(&cursor);
    RECT box;
    GetWindowRect(surface.Handle(), &box);
    const bool inside = statusSpringActive ? VisibleAt(cursor) : PtInRect(&box, cursor);
    if (!inside && !(ownedArea && ownedArea(cursor)) && !(topSide && barArea && barArea(cursor))) Close();
}

void LauncherPanel::CapturePanelPress() {
    SetCapture(surface.Handle());
    if (!Plain(down)) {
        presses[down].Down();
        Animate();
    }
}

bool LauncherPanel::StopPanelTimers() {
    KillTimer(surface.Handle(), kArtworkTimer);
    artworkPending = false;
    if (Visible())
        Render();
    return true;
}

bool LauncherPanel::ReleasePanelPress(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale) {
    int was = down, at = HitTest(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale - originY);
    down = kNone;
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    if (was != kNone && !Plain(was)) {
        presses[was].Up(was == at);
        Animate();
    }
    if (was != kNone && was == at) Pressed(at);
    Extra(message, wParam, lParam, result);
    return true;
}

bool LauncherPanel::RoutePanelMessage(UINT& message, LPARAM& lParam, float& scale) {
    bool used = Pointer(message, GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale - originY);
    if (message == WM_LBUTTONDOWN)
        directPointer = used;
    if (used)
        return true;
    return false;
}

std::optional<bool> LauncherPanel::HandlePanelState(UINT& message, LPARAM& lParam, LRESULT& result, float& scale) {
    switch (message) {
    case WM_CANCELMODE:
        Pointer(WM_CANCELMODE, GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale - originY);
        if (down != kNone && !Plain(down)) {
            presses[down].Up(false);
            Animate();
        }
        down = kNone;
        directPointer = false;
        Extra(WM_CAPTURECHANGED, 0, 0, result);
        if (GetCapture() == surface.Handle())
            ReleaseCapture();
        return true;
    case Icons::kReady:
        // Multiple icons can arrive together. Render at most once per batch.
        if (Visible() && !artworkPending)
            artworkPending = SetTimer(surface.Handle(), kArtworkTimer, 16, nullptr) != 0;
        return true;
    }
    return std::nullopt;
}

std::optional<bool> LauncherPanel::HandlePanelHover(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale) {
    switch (message) {
    case WM_TIMER:
        if (wParam == kArtworkTimer) {
            return StopPanelTimers();
        }
        if (wParam == kIconRetryTimer) {
            KillTimer(surface.Handle(), kIconRetryTimer);
            iconRetryPending = false;
            if (Visible() && (Icons::RefreshStale() || Icons::HasPendingRetry())) Render();
            return true;
        }
        if (wParam == kDrawingTimer) {
            RetireDrawing();
            return true;
        }
        if (wParam != kReadTimer) return Extra(message, wParam, lParam, result);  // the panel's own timers
        // The backdrop may have changed under an open Fluid panel. Looking takes longer than a frame: off this thread.
        if (!closing && fade < 0 && appear >= 1 && style::Fluid() && !PlainTint())
            dock_look::RunSample([target = surface.Handle(), box = panelScreen, scale = surface.Scale()] {
                PostMessageW(target, kReadMessage, WPARAM(std::bit_cast<uint64_t>(readability::Around(box, scale))), MAKELPARAM(box.left, box.top));
            });
        return true;
    case kReadMessage: {
        // Of the place the panel still has.
        const double around = std::bit_cast<double>(uint64_t(wParam));
        if (lParam == LPARAM(MAKELPARAM(panelScreen.left, panelScreen.top)) && !closing && fade < 0 && appear >= 1 && Read(false, &around))
            AdvanceStatusMotion();
        return true;
    }
    case WM_MOUSEMOVE: {
        return ResetPanelHover(lParam, scale);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover != kNone) {
            presses[hover].Leave();
            hover = kNone;
            Animate();
        }
        return true;
    }
    return std::nullopt;
}

std::optional<bool> LauncherPanel::HandlePanelButtons(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result, float& scale) {
    switch (message) {
    case WM_LBUTTONDOWN:
        if (closing) return true;
        ForgetKeyed();
        input::PointerPosition(&pressedAt);
        down = HitTest(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale - originY);
        if (down != kNone && !Enabled(down)) down = kNone;
        if (down != kNone) {
            CapturePanelPress();
        }
        return Extra(message, wParam, lParam, result) || true;
    case WM_LBUTTONUP: {
        return ReleasePanelPress(message, wParam, lParam, result, scale);
    }
    case WM_RBUTTONUP: {
        int at = HitTest(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale - originY);
        if (at != kNone && !closing) Context(at);
        if (Extra(message, wParam, lParam, result)) return true;
        return true;
    }
    case WM_MOUSEWHEEL:
        Wheel(GET_WHEEL_DELTA_WPARAM(wParam));
        return true;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            if (!Back()) Close();
            return true;
        }
        if (KeyedMessage(message, wParam)) return true;
        return Extra(message, wParam, lParam, result);
    case WM_CHAR:
        if (KeyedMessage(message, wParam)) return true;
        return Extra(message, wParam, lParam, result);
    }
    return std::nullopt;
}

bool LauncherPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale();
    if (HandlePanelRelease(message, l, scale)) return true;
    if ((message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP) && !closing) {
        if (RoutePanelMessage(message, l, scale)) return true;
    }
    if (auto handled = HandlePanelState(message, l, result, scale)) return *handled;
    if (auto handled = HandlePanelHover(message, w, l, result, scale)) return *handled;
    if (auto handled = HandlePanelButtons(message, w, l, result, scale)) return *handled;
    switch (message) {
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && Visible() && !keepOnDeactivate && !keepOnce) {
            CheckPanelCursor();
        }
        return false;
    case kCloseMessage:
        Close();
        return true;
    default:
        return Extra(message, w, l, result);
    }
}

LRESULT CALLBACK LauncherPanel::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && !keepOnDeactivate && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hooked->surface.Handle(), &window);
        const bool inside = hooked->statusSpringActive ? hooked->VisibleAt(data->pt) : PtInRect(&window, data->pt);
        bool owned = (hooked->ownedArea && hooked->ownedArea(data->pt)) || glass_menu::Contains(data->pt) ||
                     (hooked->topSide && barArea && barArea(data->pt));  // only one opened from the top bar keeps it
        if (!inside && !owned) PostMessageW(hooked->surface.Handle(), kCloseMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
