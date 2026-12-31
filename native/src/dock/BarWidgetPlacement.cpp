#include "dock/BarWidgets.h"
#include "gfx/Colours.h"
#include "dock/WidgetPlacement.h"

#include "shell/DataStore.h"
#include "ui/Draw.h"

#include "ui/Material.h"
#include "ui/Style.h"
#include "ui/TouchInput.h"
#include <algorithm>
#include <cmath>
#include <windowsx.h>

namespace otb {
namespace {
constexpr UINT_PTR kDragPoll = 0x5763;
constexpr int kEscapeDrag = 0x5698;
std::wstring Wide(const std::string& s) { return {s.begin(), s.end()}; }
POINT ScreenPoint(HWND hwnd, LPARAM l) {
    POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    ClientToScreen(hwnd, &p);
    return p;
}
}

void BarWidgets::CloseForPeer() {
    KillTimer(strip.Handle(), kHover);
    Fold();
}

void BarWidgets::ReflowFromTopPanel(const RECT& visible) {
    if (EqualRect(&panelFootprint, &visible)) return;
    panelFootprint = visible;
    ApplyStudioReflow();
}

void BarWidgets::PublishStudioFootprint() {
    RECT footprint{};
    if (!card.VisibleFootprint(footprint) || EqualRect(&studioFootprint, &footprint)) return;
    studioFootprint = footprint;
    ApplyStudioReflow();
    if (peer) {
        peer->peerFootprint = footprint;
        peer->peerSource = studioRestAnchor;
        peer->ApplyStudioReflow();
    }
    if (studioFootprintChanged) studioFootprintChanged(studioAnchor, footprint);
}

bool BarWidgets::StripPaints(const Pill& pill) const {
    return pill.visible && (!Studio() || pill.kind!=studioSourceOwner);
}

void BarWidgets::OwnStudioSource(const std::string& kind) {
    if (studioSourceOwner==kind) return;
    studioSourceOwner=kind;
    if (Studio() && strip.Visible()) {
        DrawStudioPlate();
        Render();
    }
}

void BarWidgets::ClearStudioFootprint() {
    studioRetargetFrom.clear();
    studioRetargetProgress=1;
    OwnStudioSource({});
    if (IsRectEmpty(&studioFootprint)) return;
    studioFootprint = {};
    ApplyStudioReflow();
    if (peer) {
        peer->peerFootprint = {};
        peer->peerSource = {};
        peer->ApplyStudioReflow();
    }
    if (studioFootprintChanged) studioFootprintChanged({}, {});
}

void BarWidgets::PushNeighborPills(const float& scale, const bool& own, const RECT& obstacle, auto& isSource,
    auto& onLeft, auto& positions) {
    const float gap = 8.f * scale;
    // An overflow page may deliberately pack without the normal eight-DIP gaps.
    // Carry its actual spacing through the handoff so the first frame does not jump.
    const auto spacing = [&](size_t left, size_t right) {
        return std::clamp((pills[right].restLeft-pills[left].restLeft-pills[left].width)*scale, 0.f, gap);
    };
    const auto rightSide=[&](size_t i) {return !isSource(i) && !onLeft(i);};
    // Walk out from the panel, retaining the original positions until contacted.
    // At the monitor or fixed-control edge, clip the displaced overflow, never
    // move a pill onto the panel or change the user's saved order.
    // Keep the fixed neighbors behind their own spring-loaded clearance
    // instead of recomputing a different arrangement half way through.
    const float expanded=std::clamp(float(studioSpring.value),0.f,1.f);
    const float clearance=Curated() && own?5.f*scale*expanded*expanded*(3.f-2.f*expanded):0;
    float edge = float(obstacle.left)-clearance;
    size_t next = own ? size_t(opened) : pills.size();
    for (size_t i = pills.size(); i-- > 0;) {
        if (!onLeft(i)) continue;
        const float width = pills[i].width * scale;
        const float pad = next == pills.size() ? gap : spacing(i, next);
        positions[i] = std::min(positions[i], edge - pad - width);
        edge = positions[i];
        next = i;
    }
    edge = float(obstacle.right)+clearance;
    next = own ? size_t(opened) : pills.size();
    for (size_t i = 0; i < pills.size(); ++i) {
        if (!rightSide(i)) continue;
        const float pad = next == pills.size() ? gap : spacing(next, i);
        positions[i] = std::max(positions[i], edge + pad);
        edge = positions[i] + pills[i].width * scale;
        next = i;
    }
}

auto BarWidgets::PackAvailableSpans(const float& scale, const RECT& obstacle, auto& isSource, auto& onLeft,
    auto& positions, auto& allowed, const float& margin, bool& backward) {
    struct Candidate {
        size_t count = 0;
        float travel = 0;
        std::vector<float> x;
        std::vector<bool> shown;
    };
    Candidate out{0, 0, positions, std::vector<bool>(positions.size(), false)};
    float edge=backward?float(studioLane.right):float(studioLane.left);
    for(size_t step=0;step<pills.size();++step){
        const size_t i=backward?pills.size()-1-step:step;
        if(isSource(i)){out.shown[i]=true;continue;}
        const float width=pills[i].width*scale;
        const float rest=compactPlaced.left+pills[i].restLeft*scale;
        float best=0,distance=1e9f;
        for (const auto& s:allowed) {
            if(!IsRectEmpty(&obstacle) && (onLeft(i)?s.second>obstacle.left:s.first<obstacle.right))continue;
            const float a=backward?s.first:std::max(s.first,edge);
            const float b=backward?std::min(s.second,edge):s.second;
            if(b-a+.01f<width)continue;
            const float xx=std::clamp(positions[i],a,std::max(a,b-width));
            const float d=std::abs(xx-rest);
            if(d<distance){best=xx;distance=d;}
        }
        if(distance>=1e9f)continue;
        out.x[i]=best;
        out.shown[i]=true;
        out.travel+=distance;
        ++out.count;
        edge=backward?best-margin:best+width+margin;
    }
    return out;
}

void BarWidgets::ApplyPillPositions(const float& scale, const RECT& obstacle, auto& isSource, auto& onLeft,
    auto& positions, auto& fits, auto& shown) {
    // A disappearing panel must not pull the other chips instantly back.
    // Keep their last on-screen coordinates and release them toward the
    // new layout. Collision and original order have priority over easing.
    const float t=float(studioRetargetProgress);
    const float ease=t*t*(3.f-2.f*t);
    for(size_t i=0;i<pills.size();++i){
        if(!shown[i]||isSource(i))continue;
        const auto from=studioRetargetFrom.find(pills[i].kind);
        if(from==studioRetargetFrom.end())continue;
        const float width=pills[i].width*scale;
        float lo=-1e9f,hi=1e9f;
        for(size_t j=i;j-->0;)if(shown[j]){
            lo=positions[j]+pills[j].width*scale;
            break;
        }
        for(size_t j=i+1;j<pills.size();++j)if(shown[j]){
            hi=positions[j]-width;
            break;
        }
        if(lo>hi)continue;
        const float x=std::clamp(from->second+(positions[i]-from->second)*ease,lo,hi);
        if(!IsRectEmpty(&obstacle) && (onLeft(i)?x+width>obstacle.left+.51f:x<obstacle.right-.51f))continue;
        if(fits(x,width))positions[i]=x;
    }
}

bool BarWidgets::ClipOverflowPills(const float& scale, auto& positions, bool& repack, auto& shown) {
    bool displaced = repack;
    for (size_t i = 0; i < positions.size(); ++i) {
        positions[i] = std::round(positions[i]);
        displaced |= std::abs(positions[i] - (compactPlaced.left + pills[i].restLeft*scale)) > .51f;
    }
    const RECT viewport = displaced ? studioLane : compactPlaced;
    bool changed = !EqualRect(&viewport, &placed) || !studioRegion;
    for (size_t i = 0; i < pills.size(); ++i) {
        const float x = displaced ? (positions[i]-viewport.left)/scale : pills[i].restLeft;
        changed |= pills[i].left != x || pills[i].visible != shown[i];
        pills[i].left = x;
        pills[i].visible = shown[i];
    }
    if (!EqualRect(&viewport, &placed) || !strip.Visible()) {
        strip.Place(viewport.left, viewport.top, viewport.right-viewport.left, viewport.bottom-viewport.top);
        placed = viewport;
        if (card.Visible()) SetWindowPos(card.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    }
    return changed;
}

void BarWidgets::SplitAllowedSpan(auto& allowed, const RECT& rect, float& padding) {
    using Span = std::pair<float, float>;
    if(IsRectEmpty(&rect)||rect.top>=studioLane.bottom||rect.bottom<=studioLane.top)return;
    std::vector<Span> next;
    for(auto [a,b]:allowed){
        if(rect.right+padding<=a || rect.left-padding>=b) next.emplace_back(a,b);
        else {
            if(a<rect.left-padding)next.emplace_back(a,rect.left-padding);
            if(rect.right+padding<b)next.emplace_back(rect.right+padding,b);
        }
    }
    allowed=std::move(next);
}

void BarWidgets::ChoosePackingDirection(const float& scale, const RECT& obstacle, auto& isSource, auto& onLeft,
    auto& positions, auto& allowed, const float& margin, auto& shown) {
    const auto pack=[&](bool backward) {
        return PackAvailableSpans(scale, obstacle, isSource, onLeft, positions, allowed, margin, backward);
    };
    auto forward=pack(false),back=pack(true);
    auto& best=back.count>forward.count || (back.count==forward.count && back.travel<forward.travel)?back:forward;
    positions=std::move(best.x);
    shown=std::move(best.shown);
}

void BarWidgets::SubtractFixedControls(const RECT& obstacle, auto& allowed, const float& margin) {
    const auto subtract=[&](const RECT& rect,float padding) {
        SplitAllowedSpan(allowed, rect, padding);
    };
    subtract(obstacle,0); // the first pass already preserves each source gap
    // Keep avoiding a retiring card while a different panel is starting.
    if (!EqualRect(&obstacle,&peerFootprint)) subtract(peerFootprint,0);
    if (!EqualRect(&obstacle,&panelFootprint)) subtract(panelFootprint,0);
    subtract(fixedFootprint,margin);
    subtract(fixedDetailFootprint,margin);
}

void BarWidgets::PlaceRestingPills(const float& scale, const bool& own, const RECT& obstacle, auto& isSource,
    auto& onLeft, auto& positions) {
    positions.reserve(pills.size());
    for (const auto& p : pills) positions.push_back(compactPlaced.left + p.restLeft * scale);
    if (!IsRectEmpty(&obstacle)) {
        PushNeighborPills(scale, own, obstacle, isSource, onLeft, positions);
    }
}

bool BarWidgets::LayoutStudioStrip() {
    if (pills.empty() || IsRectEmpty(&compactPlaced)) return false;
    const float scale = strip.Scale();
    RECT ownLaneHit{}, peerLaneHit{}, panelLaneHit{};
    IntersectRect(&ownLaneHit, &studioLane, &studioFootprint);
    IntersectRect(&peerLaneHit, &studioLane, &peerFootprint);
    IntersectRect(&panelLaneHit, &studioLane, &panelFootprint);
    const bool own = !IsRectEmpty(&ownLaneHit) && opened >= 0 && size_t(opened) < pills.size();
    const RECT obstacle = own ? studioFootprint : !IsRectEmpty(&panelLaneHit) ? panelFootprint : !IsRectEmpty(&peerLaneHit) ? peerFootprint : RECT{};
    const auto isSource=[&](size_t i) {return own && i==size_t(opened);};
    const bool fromPeer=!own && !IsRectEmpty(&peerLaneHit) && EqualRect(&obstacle,&peerFootprint);
    const RECT origin=fromPeer && !IsRectEmpty(&peerSource)?peerSource:obstacle;
    const float originX=(origin.left+origin.right)*.5f;
    const auto onLeft=[&](size_t i) {
        const float center=compactPlaced.left+(pills[i].restLeft+pills[i].width*.5f)*scale;
        return own ? i<size_t(opened) : center<originX;
    };
    std::vector<float> positions;
    PlaceRestingPills(scale, own, obstacle, isSource, onLeft, positions);
    // Try all usable intervals on each wing before clipping overflow.
    using Span = std::pair<float, float>;
    std::vector<Span> allowed{{float(studioLane.left),float(studioLane.right)}};
    const float margin=8.f*scale;
    SubtractFixedControls(obstacle, allowed, margin);
    const auto fits=[&](float x,float w) {
        return std::any_of(allowed.begin(),allowed.end(),[&](Span span){return x>=span.first-.51f && x+w<=span.second+.51f;});
    };
    bool repack=false;
    for(size_t i=0;i<pills.size();++i)
        if(!isSource(i) && !fits(positions[i],pills[i].width*scale))repack=true;
    std::vector<bool> shown(pills.size(),true);
    if(repack){
        ChoosePackingDirection(scale, obstacle, isSource, onLeft, positions, allowed, margin, shown);
    }
    if(!studioRetargetFrom.empty()) {
        ApplyPillPositions(scale, obstacle, isSource, onLeft, positions, fits, shown);
    }
    return ClipOverflowPills(scale, positions, repack, shown);
}

void BarWidgets::ApplyStudioReflow() {
    if (!Studio() || !strip.Visible() || !LayoutStudioStrip()) return;
    DrawStudioPlate();
    Render();
}

void BarWidgets::DrawStudioPlate() {
    ShapeCompactGlass();
    strip.DrawPlate([&](ID2D1DeviceContext* c) {
        for (const auto& p : pills)
            if (StripPaints(p)) material::DockPlate(c, D2D1::RectF(p.left, 0, p.left+p.width, height), height/2);
    });
}

void BarWidgets::ShapeGlassFringe(auto& region) {
    const float scale = strip.Scale();
    const int h = int(std::ceil(height * scale));
    const int fringe = strip.ViewportFringe();
    for (const auto& p : pills) {
        if (!StripPaints(p)) continue;
        const int l = int(std::lround(p.left * scale));
        const int r = int(std::lround((p.left + p.width) * scale));
        const int corner = std::min(h, r-l);
        if (corner <= 0) continue;
        if (HRGN capsule = CreateRoundRectRgn(l - fringe, -fringe, r + 1 + fringe, h + 1 + fringe,
                                             corner + 2 * fringe, corner + 2 * fringe)) {
            CombineRgn(region, region, capsule, RGN_OR);
            DeleteObject(capsule);
        }
    }
    if (HRGN viewport = CreateRectRgn(0, 0, placed.right-placed.left, h)) {
        CombineRgn(region, region, viewport, RGN_AND);
        DeleteObject(viewport);
    }
    if (SetWindowRgn(strip.Handle(), region, FALSE)) studioRegion = true;
    else DeleteObject(region);
}

void BarWidgets::ShapeCompactGlass() {
    std::vector<float> geometry{height,strip.Scale(),float(placed.right-placed.left)};
    for (const auto& p : pills) { geometry.push_back(p.left); geometry.push_back(StripPaints(p)?p.width:0); }
    if (geometry == clipLayout && studioRegion) return;
    if (HRGN region = CreateRectRgn(0, 0, 0, 0)) {
        ShapeGlassFringe(region);
    }
    std::vector<Com<ID2D1RoundedRectangleGeometry>> paths;
    std::vector<ID2D1Geometry*> raw;
    auto* factory = Graphics::Instance().D2DFactory();
    for (const auto& p : pills) {
        if (!StripPaints(p)) continue;
        const float r = std::min(height,p.width)/2;
        const auto rect = D2D1::RoundedRect({p.left,0,p.left+p.width,height},r,r);
        Com<ID2D1RoundedRectangleGeometry> path;
        if (FAILED(factory->CreateRoundedRectangleGeometry(rect,path.Put()))) return;
        raw.push_back(path.Get()); paths.push_back(std::move(path));
    }
    if (raw.empty()) {
        // The physical region is empty as well, so no stale blur can show.
        clipLayout=std::move(geometry);
        return;
    }
    Com<ID2D1GeometryGroup> group;
    if (!raw.empty() && SUCCEEDED(factory->CreateGeometryGroup(D2D1_FILL_MODE_WINDING,raw.data(),UINT(raw.size()),group.Put()))) {
        strip.SetGlassOutline(group.Get());  // the desktop remains untouched in the gaps
        clipLayout = std::move(geometry);
    }
}

void BarWidgets::PairWith(BarWidgets& other) {
    if (slot != Slot::Left || other.slot != Slot::Right || !top || !other.top) return;
    peer = &other;
    other.peer = this;
}

int BarWidgets::HitWidget(POINT p) const {
    if (!strip.Visible() || !PtInRect(&placed, p)) return -1;
    const float x = (p.x - placed.left) / strip.Scale();
    for (size_t i = 0; i < pills.size(); ++i)
        if (pills[i].visible && x >= pills[i].left && x < pills[i].left + pills[i].width) return int(i);
    return -1;
}

bool BarWidgets::DropPosition(POINT p, std::wstring& before, int& marker) const {
    RECT area{};
    if (Curated() || (top && !Studio()) || !lane || !lane(area) || !PtInRect(&area, p)) return false;
    before.clear();
    const float scale = strip.Scale();
    marker = slot == Slot::Right ? area.left + int(8*scale) : area.right - int(8*scale);
    if (!strip.Visible() || pills.empty()) return true;  // a vacant lane remains a drop target
    const auto& moving = pressedId.empty() && peer ? peer->pressedId : pressedId;
    std::string last;
    for (const auto& item : pills) {
        if (!item.visible || item.kind == "more" || Wide(item.kind) == moving) continue;
        const int left = placed.left + int(std::lround(item.left*scale));
        const int w = int(std::lround(item.width*scale));
        if (p.x < left + w/2) {
            before = Wide(item.kind);
            marker = left - int(std::lround(3*scale));
            return true;
        }
        marker = left + w + int(std::lround(3*scale));
        last = item.kind;
    }
    if (overflow && !last.empty()) {
        auto next = std::find(kinds.begin(), kinds.end(), last);
        if (next != kinds.end() && ++next != kinds.end()) before = Wide(*next);
    }
    return true;
}

void BarWidgets::ClearGuide() {
    if (guide && guide->Visible()) { guide->Hide(); guide->ReleaseHiddenDrawing(); }
    guideMark = -3;
}

void BarWidgets::ShowGuide(const RECT& area, int mark) {
    if (!guide) guide = std::make_unique<Surface>(L"One TaskBar widget insertion guide", true);
    if (guide->Visible() && EqualRect(&guideArea, &area) && guideMark == mark) return;
    guideMark = mark;
    guideArea = area;
    guide->UseMonitorDpi(MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST));
    guide->Place(area.left, area.top, area.right-area.left, area.bottom-area.top);
    const float scale = guide->Scale(), w = (area.right-area.left)/scale, h = (area.bottom-area.top)/scale;
    guide->Draw([&](ID2D1DeviceContext* c) {
        Com<ID2D1SolidColorBrush> b;
        if (FAILED(c->CreateSolidColorBrush(D2D1::ColorF(colour::kPlaceFill, mark < 0 ? .11f : .17f), b.Put()))) return;
        const auto box = D2D1::RoundedRect(D2D1::RectF(1,1,w-1,h-1),h/2,h/2);
        c->FillRoundedRectangle(box, b.Get());
        b->SetColor(D2D1::ColorF(colour::kPlaceEdge, mark < 0 ? .48f : .82f));
        c->DrawRoundedRectangle(box,b.Get(),1.f);
        if (mark >= 0) {
            const float x = std::clamp(mark/scale, 2.f, std::max(2.f,w-2.f));
            b->SetColor(D2D1::ColorF(colour::kPlaceMark));
            c->FillRoundedRectangle(D2D1::RoundedRect({x-1.5f,3,x+1.5f,h-3},1.5f,1.5f),b.Get());
        }
    });
    guide->Show();
}

void BarWidgets::TrackWidgetLane(POINT& cursor) {
    if (haveDragPoint && lastDrag.x == cursor.x && lastDrag.y == cursor.y) return;
    haveDragPoint = true;
    lastDrag = cursor;
    for (auto* bar : {this,peer}) {
        if (!bar) continue;
        RECT area{};
        if (!bar->lane || !bar->lane(area) || IsRectEmpty(&area)) { bar->ClearGuide(); continue; }
        std::wstring before;
        int marker{};
        const bool inside = bar->DropPosition(cursor,before,marker);
        bar->ShowGuide(area,inside ? std::max(0,int(marker-area.left)) : -1);
    }
    const auto s = dragGhost->Scale();
    SetWindowPos(dragGhost->Handle(),HWND_TOPMOST,cursor.x+int(12*s),cursor.y+int(15*s),0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    dragGhost->Show();
}

void BarWidgets::TrackDrag(POINT p) {
    if (pressedId.empty() || (top && !peer)) return;
    if (!dragging) {
        const UINT dpi = GetDpiForWindow(strip.Handle());
        const int dx = std::max(4,GetSystemMetricsForDpi(SM_CXDRAG,dpi));
        const int dy = std::max(4,GetSystemMetricsForDpi(SM_CYDRAG,dpi));
        if (std::abs(p.x-pressScreen.x)<dx && std::abs(p.y-pressScreen.y)<dy) return;
        if(Curated()){
            CancelDrag(); // a sweep back over the original pill isn't a click
            return;
        }
        dragging = true;
        Fold();
        if (peer) peer->Fold();
        RegisterHotKey(strip.Handle(),kEscapeDrag,MOD_NOREPEAT,VK_ESCAPE);
        if (!dragGhost) dragGhost = std::make_unique<Surface>(L"One TaskBar moving widget",true);
        dragGhost->UseMonitorDpi(MonitorFromPoint(pressScreen, MONITOR_DEFAULTTONEAREST));
        const float scale = dragGhost->Scale();
        const std::string id(pressedId.begin(), pressedId.end());
        const auto label = PillText(id);
        const float w = std::clamp(draw::TextWidth(label,13,DWRITE_FONT_WEIGHT_SEMI_BOLD)+32.f,75.f,176.f);
        dragGhost->Place(p.x+int(12*scale),p.y+int(15*scale),int(std::ceil(w*scale)),int(std::ceil(30*scale)));
        dragGhost->Draw([&](ID2D1DeviceContext* c) {
            Com<ID2D1SolidColorBrush> b;
            if (FAILED(c->CreateSolidColorBrush(D2D1::ColorF(colour::kPlaceTag,.96f),b.Put()))) return;
            const auto shape = D2D1::RoundedRect({1,1,w-1,29},14,14);
            c->FillRoundedRectangle(shape,b.Get());
            b->SetColor(D2D1::ColorF(colour::kPlaceTagEdge,.85f)); c->DrawRoundedRectangle(shape,b.Get());
            draw::Label(c,label,13,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Center,{8,0,w-8,30},D2D1::ColorF(colour::kWhite),false);
        });
    }
    return TrackWidgetLane(p);
}

void BarWidgets::CancelDrag() {
    if (pressedId.empty()) return;
    pressedId.clear();  // ReleaseCapture synchronously sends WM_CAPTURECHANGED.
    if (dragging) UnregisterHotKey(strip.Handle(),kEscapeDrag);
    dragging = physicalPress = haveDragPoint = false;
    KillTimer(strip.Handle(),kDragPoll);
    if (GetCapture() == strip.Handle()) ReleaseCapture();
    if (dragGhost && dragGhost->Visible()) { dragGhost->Hide(); dragGhost->ReleaseHiddenDrawing(); }
    ClearGuide();
    if (peer) peer->ClearGuide();
}

void BarWidgets::SaveDragOrder(auto& move) {
    Json snapshot;
    if (!data::Load(L"settings.json",snapshot) || !move(snapshot)) return;
    bool changed = false;
    const bool wrote = data::EditPreferences([&](Json& settings) { changed = move(settings); });
    if (wrote && changed) {
        Reload();
        if (peer) peer->Reload();
        if (layoutEdited) layoutEdited();
    }
}

void BarWidgets::EndDrag(POINT p, bool commit) {
    if (pressedId.empty()) return;
    const auto id = pressedId;
    const bool moved = dragging;
    std::wstring before;
    BarWidgets* dest = nullptr;
    int marker = 0;
    if (commit && moved)
        for (auto* bar : {this,peer})
            if (bar && bar->DropPosition(p,before,marker)) { dest = bar; break; }
    const int selected = HitWidget(p);
    const RECT source = pressedCapsule;
    CancelDrag();
    if (!commit) return;
    if (!moved) {
        if (selected >= 0 && Wide(pills[selected].kind) == id) {
            WidgetClick(size_t(selected),Studio()?&source:nullptr);
        } else if (Studio() && PtInRect(&source,p)) {
            // A neighbouring animation may have moved the target between down
            // and up. Deliver a stationary click to the original identity.
            const auto target=std::find_if(pills.begin(),pills.end(),[&](const auto& pill){return Wide(pill.kind)==id;});
            if(target!=pills.end())WidgetClick(size_t(target-pills.begin()),&source);
        }
        return;
    }
    if (!dest || Curated()) return;
    const auto move = [&](Json& settings) {
        if (!top) return WidgetPlacement::ReorderLower(settings, id, before);
        auto model = WidgetPlacement::Read(settings);
        if (!model.Move(id, dest->slot == Slot::Right, before)) return false;
        model.Save(settings);
        return true;
    };
    return SaveDragOrder(move);
}

bool BarWidgets::HandleStripDrag(UINT& msg, WPARAM& wParam, LPARAM& lParam) {
    if (msg == WM_DISPLAYCHANGE || msg == WM_DPICHANGED) { CancelDrag(); return false; }
    if (msg == WM_TIMER && wParam == kHover) return true;
    if (msg == WM_MOUSELEAVE) return true;
    if (msg == WM_MOUSEMOVE || (msg == WM_TIMER && wParam == kDragPoll)) {
        POINT p{};
        if (msg == WM_MOUSEMOVE) p = ScreenPoint(strip.Handle(),lParam);
        else {
            if (!GetCursorPos(&p) || GetAsyncKeyState(VK_ESCAPE)<0) { CancelDrag(); return true; }
            if (physicalPress && !input::LeftPressed()) {
                if (pressedId != L"more") TrackDrag(p);
                EndDrag(p,true);
                return true;
            }
        }
        if (pressedId != L"more") TrackDrag(p);
        return true;
    }
    if (msg == WM_MOUSEWHEEL && dragging) {
        const POINT p{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        for (auto* bar : {this,peer}) {
            RECT band{};
            if (bar && bar->lane && bar->lane(band) && PtInRect(&band,p)) bar->ChangePage(GET_WHEEL_DELTA_WPARAM(wParam) < 0 ? 1 : -1);
        }
        haveDragPoint = false;
        TrackDrag(p);
        return true;
    }
    if (msg == WM_LBUTTONUP) {
        const POINT p = ScreenPoint(strip.Handle(),lParam);
        if (pressedId != L"more") TrackDrag(p);  // fast drag: catch a final move with no intermediate message
        EndDrag(p,true);
        return true;
    }
    return false;
}

bool BarWidgets::DragMessage(UINT msg,WPARAM w,LPARAM l) {
    if (top && (!Studio() || !peer)) return false;
    if (msg == WM_LBUTTONDOWN) {
        const POINT p = ScreenPoint(strip.Handle(),l);
        const int hit = HitWidget(p);
        if (hit < 0) return true;
        CancelDrag();
        pressedId = Wide(pills[hit].kind);
        pressedCapsule = CompactInkArea(pills[hit]);
        pressScreen = p;
        KillTimer(strip.Handle(),kHover);  // hover preview must not open underneath the gesture
        physicalPress = input::LeftPressed();
        SetCapture(strip.Handle());
        // A nonactivating taskbar HWND may not receive mouse traffic over a foreground app.
        // Poll only for the duration of a real physical press, never while the bar is idle.
        if (physicalPress) SetTimer(strip.Handle(),kDragPoll,16,nullptr);
        return true;
    }
    if (pressedId.empty()) return msg == WM_LBUTTONUP;  // no click after capture loss or after reloading
    if (msg == WM_CANCELMODE || msg == WM_CAPTURECHANGED ||
        (msg == WM_HOTKEY && int(w) == kEscapeDrag) || (msg == WM_KEYDOWN && w == VK_ESCAPE)) {
        CancelDrag();
        return true;
    }
    return HandleStripDrag(msg, w, l);
}
} // namespace otb
