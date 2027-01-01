#include "ui/Headline.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "ui/CompactActivityFace.h"
#include "launcher/ActivityChips.h"
#include "core/RustFeatures.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "custom/LiveSources.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "gfx/Surface.h"
#include "ui/Draw.h"
#include "ui/PillLook.h"
#include "ui/FileDrop.h"
#include "activity/OrielActivities.h"
#include "ui/FluidLook.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/LiveActivityView.h"
#include "ui/GlassMenu.h"
#include "ui/Style.h"
#include "ui/Text.h"
#include "shell/Icons.h"
#include "gfx/Graphics.h"

#include <shlobj.h>
#include <wincodec.h>

namespace otb {

std::wstring LegacyDataFolder();

namespace {

double Smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// wider chips for two lines (the name on top, the time or detail below, thinner), as the Galaxy Now Bar.
constexpr float kHigh = 44, kWide = 150, kRound = 44, kSpace = 8, kMargin = 12;
constexpr float kRounding = .5f;  // a row's room comes back from the dock's own sums
constexpr float kMediaFull = 132;  // the player beside a side dock, where its length takes no room
constexpr float kCardWidth = 304, kCardHeight = 68;
constexpr float kRoom = 34;  // the window's spare room on both sides, for a pulled chip
constexpr UINT_PTR kClock = 1, kPeekTimer = 2, kKeyState = 3, kCardFrames = 7, kHold = 8, kCopyFold = 62;
constexpr UINT kOutside = WM_APP + 99, kPeekDone = WM_APP + 98, kHideNow = WM_APP + 97, kMediaMoved = WM_APP + 96;
// Spots: chips are 100 + index; the card's keys are below.
ActivityChips* hooked = nullptr;

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

// A progress ring around a chip's symbol disc.
void Ring(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, double progress, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> track, brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, .18f), track.Put());
    context->CreateSolidColorBrush(color, brush.Put());
    if (!track || !brush) return;
    context->DrawEllipse(D2D1::Ellipse(centre, radius, radius), track.Get(), 2.2f);
    float k = float(std::clamp(progress, 0.0, 1.0));
    if (k <= 0) return;
    if (k >= .999f) {
        context->DrawEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get(), 2.2f);
        return;
    }
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return;
    float end = -1.5707963f + k * 6.2831853f;
    sink->BeginFigure(D2D1::Point2F(centre.x, centre.y - radius), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(centre.x + radius * std::cos(end), centre.y + radius * std::sin(end)), D2D1::SizeF(radius, radius), 0,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, k > .5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    context->DrawGeometry(path.Get(), brush.Get(), 2.2f);
}

// The dock's charging colours (BatteryPill.ChargeBrush at rest: purple, cyan and blue) across a disc.
Com<ID2D1Brush> ChargeBrush(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    D2D1_GRADIENT_STOP stops[] = {{0.f, Rgb(colour::kChargeBlue)}, {.48f, Rgb(colour::kChargeDeep)}, {1.f, Rgb(colour::kChargeViolet)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> run;
    collection = gradient::Stops(context, stops, 3);
    if (collection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom)),
                                           collection.Get(), run.Put());
    Com<ID2D1Brush> result;
    if (run) run->QueryInterface(IID_ID2D1Brush, result.PutVoid());
    return result;
}

// The symbol's colour spreading through the black capsule from the symbol, as a soft blur of it.
void Glow(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_POINT_2F from, D2D1_COLOR_F colour, float strength) {
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour.r, colour.g, colour.b, .62f * strength)},
                                  {.55f, D2D1::ColorF(colour.r, colour.g, colour.b, .22f * strength)},
                                  {1.f, D2D1::ColorF(colour.r, colour.g, colour.b, 0)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    collection = gradient::Stops(context, stops, 3);
    if (!collection) return;
    float reach = std::max(60.f, (box.right - box.left) * .78f);
    context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(from, D2D1::Point2F(0, 0), reach, (box.bottom - box.top) * 1.1f),
                                       collection.Get(), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Symbol(ID2D1DeviceContext* context, const wchar_t* sign, float size, const D2D1_RECT_F& box, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) Text::Draw(context, sign, Text::Symbols(size), box, brush.Get());
}

// one chip per kind, so the kind names it (its movement and place hold while its contents change).
std::wstring Identity(const activity::Item& item) { return activity::Key(item); }

void Dots(ID2D1DeviceContext* context, const D2D1_RECT_F& box, int count, int index) {
    if (count < 2) return;
    Com<ID2D1SolidColorBrush> dot;
    context->CreateSolidColorBrush(Rgb(colour::kWhite), dot.Put());
    float middle = (box.left + box.right) / 2;
    for (int d = 0; dot && d < count && d < 8; ++d) {
        dot->SetOpacity(d == index ? .95f : .35f);
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(middle + (d - (count - 1) / 2.f) * 6, box.bottom - 3.5f), 1.6f, 1.6f), dot.Get());
    }
}

// One spring step (semi-implicit, in small steps): Fluid swings past and back, the plain one settles without.
void Spring(float& value, float& speed, float target, double seconds, bool fluid) {
    // a little bounce — plain about 5 % past (damping ratio .69), Fluid about 12 % (.55).
    float stiffness = fluid ? 260.f : 320.f, damping = fluid ? 17.7f : 24.7f;
    for (double left = seconds; left > 0; left -= 1.0 / 240) {
        float dt = float(std::min(left, 1.0 / 240));
        speed += ((target - value) * stiffness - speed * damping) * dt;
        value += speed * dt;
    }
}

// Prism Override (another device playing): a round record with no words, the app's picture on its label turning like a
// spinning CD, with faint grooves and no hole in the cover. One turn every 3.2 s.
float DiscTurn() { return float(std::fmod(FrameClock::Milliseconds(), 3200) / 3200 * 360); }
void DrawDisc(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const activity::Item& item, float scale, float turn = DiscTurn()) {
    const float size = std::min(box.right - box.left, box.bottom - box.top);
    const D2D1_POINT_2F centre = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    const float r = size / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kChipCard), brush.Put());
    if (!brush) return;
    context->FillEllipse(D2D1::Ellipse(centre, r, r), brush.Get());
    Com<ID2D1EllipseGeometry> label;
    Graphics::Instance().D2DFactory()->CreateEllipseGeometry(D2D1::Ellipse(centre, r - 3, r - 3), label.Put());
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    if (label) context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), label.Get()), nullptr);
    context->SetTransform(D2D1::Matrix3x2F::Rotation(turn, centre) * before);
    const float art = (r - 3) * 2;
    if (auto* bitmap = item.icon.empty() ? nullptr : Icons::Get(context, item.icon, int(art * scale + .5f), item.icon, false)) {
        context->DrawBitmap(bitmap, D2D1::RectF(centre.x - art / 2, centre.y - art / 2, centre.x + art / 2, centre.y + art / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    } else {
        brush->SetColor(D2D1::ColorF(colour::kRingViolet));
        context->FillEllipse(D2D1::Ellipse(centre, r - 3, r - 3), brush.Get());
        // a light streak shows the turning even without a picture
        brush->SetColor(D2D1::ColorF(colour::kWhite, .35f));
        context->FillRectangle(D2D1::RectF(centre.x - 1.2f, centre.y - r, centre.x + 1.2f, centre.y - 4), brush.Get());
    }
    context->SetTransform(before);
    if (label) context->PopLayer();
    // the record's grooves and a fixed sheen (no spindle hole: the cover stays whole)
    brush->SetColor(D2D1::ColorF(colour::kBlack, .28f));
    for (float g : {.86f, .7f}) context->DrawEllipse(D2D1::Ellipse(centre, r * g, r * g), brush.Get(), .8f);
    brush->SetColor(D2D1::ColorF(colour::kWhite, .18f));
    context->DrawEllipse(D2D1::Ellipse(centre, r - .6f, r - .6f), brush.Get(), 1.2f);
}
}  // namespace

ActivityChips::Plan ActivityChips::Arrange(float gap, float media, int waiting) {
    // As many as the room takes, full, else round. The player keeps the length it wants: the items beside it turn round,
    // then fewer, before it gets shorter. Only where not even one round item fits beside it does it give way.
    auto row = [&](int chips, bool round, float player) {
        float own = chips * (round ? kRound : kWide) + std::max(0, chips - 1) * kSpace;
        return player > 0 ? own + (chips ? kSpace : 0) + player : own;
    };
    auto planned = [&](int chips, bool round) {
        Plan plan;
        plan.chips = chips;
        plan.round = round;
        plan.mediaRoom = gap - chips * ((round ? kRound : kWide) + kSpace);
        return plan;
    };
    for (int chips = waiting; chips > 0; --chips)
        for (bool round : {false, true})
            if (row(chips, round, media) <= gap + kRounding) return planned(chips, round);
    const int least = media > 0 ? 1 : 2;  // shown even when the room is short of that
    return planned(std::min(waiting, least), waiting > 0);
}

bool ActivityChips::SelfTest(std::string& report) {
    bool all = true;
    auto check = [&](bool ok, const char* name) {
        all = all && ok;
        report += std::string(name) + (ok ? " ok; " : " FAIL; ");
    };
    Plan plan = Arrange(900, kMediaFull, 3);
    check(plan.chips == 3 && !plan.round, "threeWithMedia");
    plan = Arrange(900, 0, 3);
    check(plan.chips == 3 && !plan.round, "threeWithout");
    plan = Arrange(900, kMediaFull, 0);
    check(plan.chips == 0 && plan.mediaRoom == 900, "mediaAlone");
    // A row with room for a long player and one item: two items turn round, and more than fit round are fewer.
    const float player = 2 * kMediaFull, one = player + kSpace + kWide;
    plan = Arrange(one, player, 1);
    check(plan.chips == 1 && !plan.round && plan.mediaRoom >= player, "playerAndOne");
    plan = Arrange(one, player, 2);
    check(plan.chips == 2 && plan.round && plan.mediaRoom >= player, "playerAndTwo");
    plan = Arrange(one, player, 9);
    check(plan.chips >= 2 && plan.chips < 9 && plan.round && plan.mediaRoom >= player, "playerAndMany");
    plan = Arrange(player, player, 2);
    check(plan.chips == 1 && plan.round, "noRoomBesidePlayer");
    return all;
}

ActivityChips::ActivityChips(std::function<Place()> where, std::function<HMONITOR()> screen) : place(std::move(where)), monitor(std::move(screen)) {
    surface.reset(new Surface(L"One TaskBar · live activities", false, false));
    surface->OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    activity::Watch(surface->Handle());
    file_drop::Accept(surface->Handle(), [](const std::vector<std::wstring>& paths) { activity::oriel::StashAdd(paths); });
    Refresh();
}

ActivityChips::~ActivityChips() {
    file_drop::Forget(surface->Handle());
    CancelHold();
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&growTime);
    FrameClock::Instance().Stop(&copyAt);
    FrameClock::Instance().Stop(&revealFrames);
    FrameClock::Instance().Stop(&discTimer);
    activity::Unwatch(surface->Handle());
    if (outside) UnhookWindowsHookEx(outside);
    if (hooked == this) hooked = nullptr;
}

HWND ActivityChips::Handle() const { return surface->Handle(); }

float ActivityChips::Reserved(float gap, float media) const {
    if (stack) return 0;
    int waiting = int(activity::List().size());
    Plan plan = Arrange(gap, media, waiting);
    const float length = plan.chips * ((plan.round ? kRound : kWide) + kSpace);
    return length - (media <= 0 && plan.chips ? kSpace : 0.f);
}

float ActivityChips::SideLength(bool media) const {
    const int waiting = int(activity::List().size());
    if (style::DockVertical()) return float(Arrange(1000, media ? kMediaFull : 0, waiting).chips) * (kHigh + kSpace);
    if (style::DockBottomLeft() || waiting <= 0) return 0.f;
    if (stack) return media ? 0.f : kWide;
    // Reserve bounded horizontal room beside the centered dock so live chips don't crush media on laptops.
    if (media) return kWide + kSpace;
    const int shownCount = std::min(waiting, 2);
    return float(shownCount) * kWide + float(std::max(0, shownCount - 1)) * kSpace;
}

bool ActivityChips::MediaYields() {
    if (!stack || !mediaPresent || !mediaPresent()) return false;
    int total = 1 + int(activity::List().size());
    if (selected >= total) selected = 0;
    return selected != 0;
}

void ActivityChips::Switch(int direction, bool horizontal) {
    pullX = pullXSpeed = pullY = pullYSpeed = 0;
    pullIndex = -1;
    if (!stack) {
        // Side by side: the last place's turns.
        if (overflowCount > 1) {
            overflowIndex = ((overflowIndex + direction) % overflowCount + overflowCount) % overflowCount;
            turned = direction >= 0 ? 1 : -1;
            turnedHorizontal = horizontal;
            turnedAt = FrameClock::PacedTicks();
            Refresh();
        }
        return;
    }
    bool media = mediaPresent && mediaPresent();
    int total = (media ? 1 : 0) + int(activity::List().size());
    if (total < 2) return;
    selected = ((selected + direction) % total + total) % total;
    turned = direction >= 0 ? 1 : -1;
    turnedHorizontal = horizontal;
    turnedAt = FrameClock::PacedTicks();
    peek.clear();
    KillTimer(surface->Handle(), kPeekTimer);
    if (changed) changed();
    else Refresh();
}

void ActivityChips::Follow() {
    // across the bottom the chips lay out the media's place themselves; only a side dock follows it.
    if (!shown || held >= 0 || !style::DockVertical()) return;
    Layout();
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
        Motion& motion = motions[Identity(items[i])];
        if (motion.appear >= 1 && (peek.empty() || Identity(items[i]) != peek)) {
            motion.x = chips[i].x;
            motion.speed = 0;
        }
    }
    PlaceWindow();
    Paint();
    if (!leaving.empty()) Animate();
}

float ActivityChips::DotsAlpha() const {
    if (!turnedAt) return 0;
    double since = (FrameClock::PacedTicks() - turnedAt) / 1000.0;
    return float(std::clamp(1 - (since - 1.1) / .4, 0.0, 1.0));
}

void ActivityChips::MediaDrag(float offset) {
    if (!CanDragMedia() || mediaSlotX < 0) return;
    if (!mediaDragging) {
        mediaDragging = true;
        mediaDragFrom = mediaSlotX;
        mediaDragOpen = !mediaRound;
        mediaDragWidth = mediaRound ? kRound : place().mediaWidth;
    }
    // the capsule keeps its shape while dragged (the row lays out around that shape), and a place is
    // swapped only once the capsule's middle is well past the neighbour's — no swapping back and forth.
    float middle = mediaDragFrom + mediaDragWidth / 2 + offset;
    auto here = std::find(rowTokens.begin(), rowTokens.end(), L"M");
    if (here == rowTokens.end()) return;
    size_t at = size_t(here - rowTokens.begin());
    auto centreOf = [&](const std::wstring& token) {
        for (size_t i = 0; i < items.size(); ++i)
            if (Identity(items[i]) == token) return chips[i].x + chips[i].w / 2;
        return -1.f;
    };
    bool lastIsTurns = overflowAt >= 0;
    std::wstring other;
    if (at > 0 && middle < centreOf(rowTokens[at - 1]) - 6) other = rowTokens[at - 1];
    if (at + 1 < rowTokens.size() - (lastIsTurns ? 1 : 0) && middle > centreOf(rowTokens[at + 1]) + 6) other = rowTokens[at + 1];
    if (other.empty()) return;
    auto a = std::find(order.begin(), order.end(), L"M"), b = std::find(order.begin(), order.end(), other);
    if (a != order.end() && b != order.end()) std::iter_swap(a, b);
    Layout();
    PlaceWindow();
    Paint();
    Animate();
}

void ActivityChips::MediaDragEnd() {
    if (!mediaDragging) return;
    mediaDragging = false;
    SaveOrder();
    Layout();
    PlaceWindow();
    Paint();
    Animate();
}

std::pair<int, int> ActivityChips::Dots() {
    if (!stack) return {0, 0};
    bool media = mediaPresent && mediaPresent();
    int total = (media ? 1 : 0) + int(activity::List().size());
    return {total, std::clamp(selected, 0, std::max(0, total - 1))};
}

std::vector<activity::Item> ActivityChips::Ordered() {
    std::vector<activity::Item> all = activity::List();
    if (!preferredKey.empty()) {
        auto found = std::find_if(all.begin(), all.end(), [this](const auto& item) { return activity::Key(item) == preferredKey; });
        if (found == all.end()) preferredKey.clear();
        else std::rotate(all.begin(), found, found + 1);
    }
    if (stack) return all;
    auto rank = [this](const activity::Item& item) {
        if (!preferredKey.empty() && activity::Key(item) == preferredKey) return -1;
        auto at = std::find(order.begin(), order.end(), Identity(item));
        return at == order.end() ? 100000 + int(item.kind) : int(at - order.begin());
    };
    std::stable_sort(all.begin(), all.end(), [&](const activity::Item& a, const activity::Item& b) { return rank(a) < rank(b); });
    return all;
}

void ActivityChips::LoadOrder() {
    orderLoaded = true;
    std::wstring file = DataFolder() + L"\\nowbar-order.txt";
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    char text[512] = "";
    DWORD read = 0;
    ReadFile(handle, text, sizeof(text) - 1, &read, nullptr);
    CloseHandle(handle);
    std::string line(text, read);
    size_t at = 0;
    while (at < line.size()) {
        size_t comma = line.find(',', at);
        std::string token = line.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        if (!token.empty()) {
            std::wstring wide = Widen(token);
            order.push_back(wide);
            arranged.insert(wide);
        }
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
}

void ActivityChips::SaveOrder() {
    // Everything that stands in the row now is placed by hand from here on.
    for (const auto& token : order) arranged.insert(token);
    std::wstring file = DataFolder() + L"\\nowbar-order.txt";
    std::string line;
    for (const auto& token : order) line += Narrow(token) + ",";
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(handle, line.data(), DWORD(line.size()), &written, nullptr);
    CloseHandle(handle);
}

void ActivityChips::MarkNewItems(std::wstring& autoExpandBudsKey) {
    std::vector<activity::Item> all = Ordered();
    std::set<std::wstring> now, allKeys;
    bool media = mediaPresent && mediaPresent();
    for (size_t i = 0; i < all.size(); ++i) {
        const std::wstring id = Identity(all[i]);
        const std::wstring key = activity::Key(all[i]);
        now.insert(id);
        allKeys.insert(key);
        if (all[i].kind == activity::Kind::Buds && autoExpandBudsKey.empty() && !autoExpandedBuds.count(key)) {
            autoExpandBudsKey = key;
            if (stack) {
                selected = int(i) + (media ? 1 : 0);
                peek.clear();
                KillTimer(surface->Handle(), kPeekTimer);
            }
        }
        if (!stack || !seenOnce || seen.count(id)) continue;
        if (all[i].kind == activity::Kind::Buds) {
            selected = int(i) + (media ? 1 : 0);
            peek.clear();
            KillTimer(surface->Handle(), kPeekTimer);
        } else if (media && selected == 0) {
            peek = id;
            peekOut = true;
            motions.erase(id);
            SetTimer(surface->Handle(), kPeekTimer, 3500, nullptr);
        } else {
            selected = int(i) + (media ? 1 : 0);
        }
    }
    for (auto it = autoExpandedBuds.begin(); it != autoExpandedBuds.end();) {
        if (!allKeys.count(*it)) it = autoExpandedBuds.erase(it);
        else ++it;
    }
    seen = now;
    seenOnce = true;
}

void ActivityChips::ReadChipOrder() {
    surface->SetZoom(style::DockZoom());
    surface->UseMonitorDpi(monitor ? monitor() : style::DockMonitor());
    {
        Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
        stack = settings["NowBarStack"].Number(0) == 1;
        outlined = settings["NowBarOutline"].Bool(true);
        headlineStyle = settings["NowBarStyle"].Number(1) == 2 && !style::DockVertical();
        alwaysRound = settings["NowBarRound"].Number(0) == 1;
        openPrefer = std::clamp(int(settings["NowBarOpen"].Number(0)), 0, 2);
        openChosen = settings.Has("NowBarOpen");
    }
    // the row's order by kind — a kind not in it yet goes to the right end; one that went and was never
    // placed by hand leaves it (so it comes back at the right end too).
    if (!orderLoaded) LoadOrder();
    {
        std::set<std::wstring> present;
        for (const auto& item : activity::List()) present.insert(Identity(item));
        if (mediaPresent && mediaPresent()) present.insert(L"M");
        order.erase(std::remove_if(order.begin(), order.end(), [&](const std::wstring& token) { return !present.count(token) && !arranged.count(token); }),
                    order.end());
        for (const auto& item : activity::List())
            if (std::find(order.begin(), order.end(), Identity(item)) == order.end()) order.push_back(Identity(item));
        if (present.count(L"M") && std::find(order.begin(), order.end(), L"M") == order.end()) order.push_back(L"M");
    }
}

// Something moves for as long as a spinning Prism disc or an AI response loading bar is visible. A chip folded to a round
// has no bar: with several activities an answering assistant is such a round, and nothing moves at rest.
bool ActivityChips::NeedsFrames() const {
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].kind == activity::Kind::PrismOverride) return true;
        if (live_view::LoadingBar(items[i]) && (i >= chips.size() || !Still() || Drawn(i).w > kLoadingLeast)) return true;
    }
    return false;
}

// Resetting a Win32 timer on every source refresh can postpone its next frame indefinitely.
void ActivityChips::SetDiscTimer(bool active) {
    if (active == discTimer) return;
    discTimer = active;
    if (!active) {
        FrameClock::Instance().Stop(&discTimer);
        return;
    }
    FrameClock::Instance().RunPassive(&discTimer, [this](double) {
        // Behind a full-screen app nothing moves; the next showing starts it again.
        if (!shown) return discTimer = false;
        if (!cardScrolling && !FrameClock::Instance().Running(this) && !FrameClock::Instance().Running(&growTime)) PaintLoadingBars();
        return true;
    });
}

// The next look is when a shown second changes, however often the row is refreshed meanwhile.
void ActivityChips::ArmClock() {
    constexpr UINT kTenths = 100;  // an open stopwatch shows them
    UINT wait = activity::NextLook(items.data(), std::min(chips.size(), items.size()));
    if (wait && open >= 0 && openKind == activity::Kind::Stopwatch) wait = std::min(wait, kTenths);
    if (wait) SetTimer(surface->Handle(), kClock, wait, nullptr);
    else KillTimer(surface->Handle(), kClock);
}

// What the row says now: the chips' own words as well as the card's.
std::wstring ActivityChips::RowWords() const {
    std::wstring words;
    for (const auto& item : items)
        words += activity::Key(item) + L"\t" + live_view::CompactText(item) + L"\t" + item.title + L"\t" + item.detail + L"\t" + (item.running ? L"1" : L"0") + L"\n";
    return words;
}

void ActivityChips::ReconcileRunningItems(std::wstring& autoExpandBudsKey) {
    ArmClock();
    SetDiscTimer(NeedsFrames());
    PlaceWindow();
    Paint();
    if (!shown) {
        shown = true;
        surface->Show();
    }
    if (!autoExpandBudsKey.empty() && open < 0) {
        for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
            if (activity::Key(items[i]) == autoExpandBudsKey) {
                autoExpandedBuds.insert(autoExpandBudsKey);
                Open(int(i));
                break;
            }
        }
    }
    if (!peek.empty() && raiseMedia) raiseMedia();
    Animate();
}

void ActivityChips::RestoreOpenActivity() {
    // The card follows its activity; it folds when that one is gone.
    int was = open;
    open = -1;
    for (size_t i = 0; i < chips.size(); ++i)
        if (activity::Key(items[i]) == openKey) open = int(i);
    if (open < 0) {
        open = std::min(was, int(chips.size()) - 1);
        if (open < 0) {
            grow = growAcross = growDown = 0;
            folding = false;
        } else {
            Fold();
        }
    }
}

// Nothing is left to show: the last chip shrinks away, then the window goes.
void ActivityChips::RetireRow() {
    CancelHold();
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
    open = -1;
    grow = growAcross = growDown = 0;
    folding = false;
    KillTimer(surface->Handle(), kClock);
    SetDiscTimer(false);
    frame_timer::Stop(surface->Handle(), kCardFrames);
    cardScrolling = false;
    FrameClock::Instance().Stop(&growTime);
    FrameClock::Instance().Stop(&revealFrames);
    pendingOpen.clear();
    if (shown && !leaving.empty() && style::Animations()) {
        PlaceWindow();
        Paint();
        Animate();
    } else if (shown) {
        leaving.clear();
        FrameClock::Instance().Stop(this);
        animating = false;
        surface->Hide();
        shown = false;
    }
}

void ActivityChips::Refresh() {
    ReadChipOrder();
    // A newly come item: in one bar it is turned to — or, while the media plays there, it peeks out from under it.
    std::wstring autoExpandBudsKey;
    {
        MarkNewItems(autoExpandBudsKey);
    }
    Layout();
    bool wanted = !chips.empty();
    if (open >= 0) {
        RestoreOpenActivity();
    }
    if (!wanted) {
        RetireRow();
        return;
    }
    ReconcileRunningItems(autoExpandBudsKey);
}

void ActivityChips::Layout() {
    // what was shown before, to let the ones that go leave with a movement.
    std::vector<activity::Item> before = items;
    std::vector<Box> beforeBoxes;
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) beforeBoxes.push_back(Drawn(i));
    LayoutChips();
    std::set<std::wstring> present;
    for (const auto& item : items) present.insert(Identity(item));
    double now = FrameClock::Paced();
    leaving.erase(std::remove_if(leaving.begin(), leaving.end(), [&](const Leaving& gone) { return present.count(gone.id) > 0; }), leaving.end());
    if (shown && style::Animations())
        for (size_t i = 0; i < before.size() && i < beforeBoxes.size(); ++i) {
            std::wstring id = Identity(before[i]);
            if (present.count(id)) continue;
            bool already = std::any_of(leaving.begin(), leaving.end(), [&](const Leaving& gone) { return gone.id == id; });
            if (!already) {
                leaving.push_back(Leaving{before[i], beforeBoxes[i], now, id});
                // its place is held while it goes, a moment more, and then the rest close in.
                holdUntil = std::max(holdUntil, now + .3);
            }
        }
    // the media capsule gone (its own leaving is over by now): a moment before the row closes in.
    {
        Place at = place();
        bool mediaNow = at.media && at.mediaWidth > 0;
        if (mediaWas && !mediaNow) holdUntil = std::max(holdUntil, now + .15);
        mediaWas = mediaNow;
    }
    for (auto it = motions.begin(); it != motions.end();) it = present.count(it->first) ? std::next(it) : motions.erase(it);
}

void ActivityChips::UpdateWideMotion(auto& placement, bool& side, bool& peeking) {
    if (items.empty()) return;
    float wide = round ? kRound : kWide;
    bool rowDone = !stack && !side;
    float x = placement.media ? placement.mediaRight + kSpace : placement.origin >= 0 ? placement.origin : kMargin;
    float y = placement.top;
    if (side) {
        x = placement.mediaRight;  // the side capsule's own column
        y = placement.media ? placement.mediaBottom + kSpace : kMargin;
    } else if (!placement.media && placement.roomLeft >= 0) {
        x = placement.roomLeft;
    }
    if (peeking) x = peekOut ? placement.mediaRight + kSpace : placement.mediaRight - wide;  // out beside the media, or back under it
    for (size_t i = 0; i < items.size() && !rowDone; ++i) {
        chips.push_back(Box{x, y, wide, kHigh});
        if (side) y += kHigh + kSpace;
        else x += wide + kSpace;
    }
    // Every chip keeps its own movement; a new one starts from where it comes from.
    std::set<std::wstring> present;
    double now = FrameClock::Paced();
    for (size_t i = 0; i < items.size(); ++i) {
        std::wstring id = Identity(items[i]);
        present.insert(id);
        Motion& motion = motions[id];
        if (!motion.placed) {
            motion.placed = true;
            motion.x = peeking ? placement.mediaRight - wide : chips[i].x;
            motion.target = chips[i].x;
            motion.w = chips[i].w;
            motion.speed = 0;
            motion.appear = peeking ? 1.f : 0.f;
            motion.appearSpeed = 0;
            motion.appearTime = now;
        }
        if (side) motion.x = chips[i].x;
    }
}

void ActivityChips::ArrangeExpandedRow(auto& placement, bool& mediaIn, float& mediaWidth, int& mode, auto& seq, auto& widthAt,
    auto& startOf, int& opened) {
    // a dragged media capsule keeps the shape it had (open, or round with another open).
    if (mediaDragging && mode == 1 && mediaIn) {
        int m = int(std::find(seq.begin(), seq.end(), L"M") - seq.begin());
        if (mediaDragOpen) opened = m;
        else if (opened == m) opened = m > 0 ? m - 1 : (int(seq.size()) > 1 ? m + 1 : -1);
    }
    mediaRound = mode != 0 && mediaIn && (opened < 0 || seq[size_t(opened)] != L"M");
    float mediaWide = mediaRound ? kRound : mediaWidth;
    auto widthOf = [&](size_t t) { return widthAt(t, opened); };
    float x = startOf(opened);
    std::vector<activity::Item> laid;
    float slotBefore = mediaSlotX;
    mediaSlotX = -1;
    rowTokens = seq;
    for (size_t t = 0; t < seq.size(); ++t) {
        if (seq[t] == L"M") {
            mediaSlotX = x;
            x += mediaWide + kSpace;
            continue;
        }
        bool last = overflowAt >= 0 && t + 1 == seq.size();
        const activity::Item* pick = last ? &items[size_t(overflowAt)] : nullptr;
        for (const auto& item : items)
            if (!pick && Identity(item) == seq[t]) pick = &item;
        if (!pick) continue;
        laid.push_back(*pick);
        float own = widthOf(t);
        chips.push_back(Box{x, placement.top, own, kHigh});
        roundAt.push_back(own < kWide);
        x += own + kSpace;
    }
    if (overflowAt >= 0) overflowAt = int(laid.size()) - 1;
    items = laid;
    if (std::fabs(slotBefore - mediaSlotX) > .5f && !mediaDragging) PostMessageW(surface->Handle(), kMediaMoved, 0, 0);
}

void ActivityChips::CenterChipRow(auto& seq, auto& widthAt, auto& startOf, int& opened) {
    opened = openPrefer == 2 ? int(seq.size()) - 1 : 0;
    if (openPrefer == 1) {
        // The one on the screen's middle when it is open; none reaching it (a long taskbar on the left): the leftmost.
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
        float centre = (info.rcMonitor.right - info.rcMonitor.left) / surface->Scale() / 2;
        for (int o = 0; o < int(seq.size()); ++o) {
            float x = startOf(o);
            for (int t = 0; t < o; ++t) x += widthAt(size_t(t), o) + kSpace;
            if (centre >= x - kSpace / 2 && centre <= x + widthAt(size_t(o), o) + kSpace / 2) {
                opened = o;
                break;
            }
        }
    }
}

void ActivityChips::LayoutChips() {
    chips.clear();
    items.clear();
    roundAt.clear();
    bool mediaRoundBefore = mediaRound;
    mediaRound = false;
    // a change of the capsule's shape moves it like a change of its place.
    struct RoundNotice {
        ActivityChips* self;
        bool before;
        ~RoundNotice() {
            if (self->mediaRound != before && !self->mediaDragging) PostMessageW(self->surface->Handle(), kMediaMoved, 0, 0);
        }
    } roundNotice{this, mediaRoundBefore};
    overflowAt = -1;
    overflowCount = 0;
    ArrangeVisibleChips();
}

bool ActivityChips::BuildChipPlan(auto& placement, auto& all, bool& side) {
    Plan plan = Arrange(placement.gap, placement.media ? kMediaFull : 0, int(all.size()));
    round = plan.round || side;
    int n = plan.chips;
    if (n <= 0) return true;
    if (int(all.size()) > n) {
        // No room for all: the last place takes turns among the rest.
        overflowAt = n - 1;
        overflowCount = int(all.size()) - n + 1;
        overflowIndex %= overflowCount;
        items.assign(all.begin(), all.begin() + (n - 1));
        items.push_back(all[size_t(n - 1 + overflowIndex)]);
    } else {
        items = all;
    }
    return false;
}

void ActivityChips::MapChipIndices(auto& placement, auto& all, bool& media, bool& side, bool& peeking) {
    int total = (media ? 1 : 0) + int(all.size());
    if (selected >= total) selected = 0;
    int index = selected - (media ? 1 : 0);
    if (index >= 0 && index < int(all.size())) {
        items = {all[size_t(index)]};
    } else if (!peek.empty()) {
        for (const auto& item : all)
            if (Identity(item) == peek) items = {item};
        if (items.empty()) peek.clear();
        peeking = !items.empty() && placement.media;
    }
    round = side;
}

void ActivityChips::PlaceMediaSlot(auto& placement, bool& laidOut) {
    float slotBefore = mediaSlotX;
    float mediaWidth = placement.media && placement.mediaWidth > 0 ? placement.mediaWidth : 0;
    if (!laidOut || mediaWidth <= 0 || style::DockVertical()) {
        mediaSlotX = -1;
    } else {
        float left = placement.roomLeft >= 0 ? placement.roomLeft : kMargin;
        mediaSlotX = left;
        placement.mediaRight = mediaSlotX + mediaWidth;
    }
    if (std::fabs(slotBefore - mediaSlotX) > .5f && !mediaDragging) PostMessageW(surface->Handle(), kMediaMoved, 0, 0);
}

void ActivityChips::UpdateVisibleChips(auto& all, int& total, int& chipCount) {
    if (total > chipCount) {
        overflowAt = chipCount - 1;
        overflowCount = total - chipCount + 1;
        overflowIndex %= overflowCount;
        items.assign(all.begin(), all.begin() + (chipCount - 1));
        items.push_back(all[size_t(chipCount - 1 + overflowIndex)]);
    } else {
        items = all;
    }
}

void ActivityChips::CollectRowMedia(auto& centreMedia, bool& side) {
    // One bar: the media capsule's place is the middle; a peek comes out beside it. Worked out before anything
    // returns, so switching to the media (no chip shown) still centres it.
    if (stack && !side) {
        rowTokens.clear();
        centreMedia(true);
    }
}

float ActivityChips::ResolveMediaItem(float& mediaWidth, int& mode, auto& sequence, size_t& index, int& opened, bool& media) {
    // Prism Override is always the round record
    if (!media)
        for (const auto& item : items)
            if (item.kind == activity::Kind::PrismOverride && Identity(item) == sequence[index]) return kRound;
    if (mode == 0 || int(index) == opened) return media ? mediaWidth : kWide;
    return kRound;
}

void ActivityChips::MakeRowToken(bool& mediaIn, auto& wanted, auto& sequence) {
    for (size_t i = 0; i < items.size(); ++i)
        if (int(i) != overflowAt) wanted.push_back(Identity(items[i]));
    for (const auto& token : order)
        if ((token == L"M" && mediaIn) || std::find(wanted.begin(), wanted.end(), token) != wanted.end()) sequence.push_back(token);
    for (const auto& token : wanted)
        if (std::find(sequence.begin(), sequence.end(), token) == sequence.end()) sequence.push_back(token);
    if (mediaIn && std::find(sequence.begin(), sequence.end(), L"M") == sequence.end()) sequence.push_back(L"M");
    if (overflowAt >= 0) sequence.push_back(Identity(items[size_t(overflowAt)]));
}

bool ActivityChips::UpdateChipVisibility(auto& placement, auto& all, auto& centreMedia) {
    if (!placement.shown || all.empty()) {
        peek.clear();
        rowTokens.clear();
        centreMedia(placement.shown);
        return true;
    }
    return false;
}

void ActivityChips::ArrangeChipSequence(auto& placement, auto& all, bool& mediaIn) {
    float mediaWidth = mediaIn ? placement.mediaWidth : 0;
    float left = placement.roomLeft >= 0 ? placement.roomLeft : (placement.origin >= 0 ? placement.origin : kMargin);
    float right = placement.roomRight > left ? placement.roomRight : left + placement.gap;
    float room = right - left;
    // three shapes — all open; one open (the one NowBarOpen prefers, the media capsule alike) and the
    // rest round; all round. Rounds come when not all fit open (or always by NowBarRound); all round only when
    // even one open does not fit; the last place takes turns only when not even that fits.
    auto need = [&](int visibleCount, int mode) {
        int pieces = visibleCount + (mediaIn ? 1 : 0);
        float gaps = std::max(0, pieces - 1) * kSpace;
        if (mode == 0) return mediaWidth + visibleCount * kWide + gaps;
        if (mode == 2) return pieces * kRound + gaps;
        return (pieces - 1) * kRound + std::max(kWide, mediaWidth) + gaps;
    };
    int total = int(all.size()), chipCount = total;
    int mode = alwaysRound ? 1 : 0;
    while (mode < 2 && need(chipCount, mode) > room + kRounding) {
        // The player stays open; the last place takes turns instead.
        if (mode == 1 && mediaIn && chipCount > 1 && !alwaysRound) --chipCount;
        else ++mode;
    }
    while (chipCount > 1 && need(chipCount, mode) > room) --chipCount;
    if (chipCount <= 0 && total > 0) chipCount = 1;
    round = mode != 0;
    UpdateVisibleChips(all, total, chipCount);
    std::vector<std::wstring> wanted, sequence;
    MakeRowToken(mediaIn, wanted, sequence);
    auto widthAt = [&](size_t index, int opened) -> float {
        bool media = sequence[index] == L"M";
        return ResolveMediaItem(mediaWidth, mode, sequence, index, opened, media);
    };
    auto startOf = [&](int opened) {
        (void)opened;
        return left;
    };
    int opened = -1;
    if (mode == 1 && !sequence.empty()) {
        // Short of room the player is the one that stays open, unless another was chosen in the settings.
        if (mediaIn && !alwaysRound && !openChosen) opened = int(std::find(sequence.begin(), sequence.end(), L"M") - sequence.begin());
        else CenterChipRow(sequence, widthAt, startOf, opened);
    }
    ArrangeExpandedRow(placement, mediaIn, mediaWidth, mode, sequence, widthAt, startOf, opened);
}

void ActivityChips::ArrangeVisibleChips() {
    Place at = place();
    std::vector<activity::Item> all = Ordered();
    // the media capsule's place when it stands alone (no chips left, or the stack showing the media): the
    // middle of the room, always worked out again, so the capsule slides back to the centre when chips go away.
    auto centreMedia = [&](bool laidOut) {
        PlaceMediaSlot(at, laidOut);
    };
    if (UpdateChipVisibility(at, all, centreMedia)) return;
    bool media = mediaPresent && mediaPresent();
    bool side = style::DockVertical();
    bool peeking = false;
    if (stack) {
        MapChipIndices(at, all, media, side, peeking);
    } else if (!side) {
        // the whole row — the media capsule's place among the chips by the order, as many chips as the
        // room takes (round ones when not all fit, or always by NowBarRound), the last place taking turns, all
        // centred on the middle.
        bool mediaIn = at.media && at.mediaWidth > 0;
        ArrangeChipSequence(at, all, mediaIn);
    } else {
        if (BuildChipPlan(at, all, side)) return;
    }
    CollectRowMedia(centreMedia, side);
    return UpdateWideMotion(at, side, peeking);
}

ActivityChips::Box ActivityChips::Drawn(size_t index) const {
    Box box = chips[index];
    if (!style::DockVertical()) {
        auto found = motions.find(Identity(items[index]));
        if (found != motions.end()) {
            box.x = found->second.x;
            // its width on its own spring, kept about its middle's movement.
            if (found->second.w > 1) box.w = found->second.w;
        }
    }
    if (int(index) == pullIndex) {
        box.x += pullX;
        box.y += pullY;
    }
    return box;
}

namespace {
// the privacy item's title in any language names the microphone or the camera.
bool Names(const std::wstring& title, std::initializer_list<const wchar_t*> words) {
    for (const wchar_t* word : words)
        if (title.find(word) != std::wstring::npos) return true;
    return false;
}
bool UsesMic(const activity::Item& item) { return Names(item.title, {L"마이크", L"Microphone", L"マイク", L"麦克风"}); }
bool UsesCam(const activity::Item& item) { return Names(item.title, {L"카메라", L"amera", L"カメラ", L"摄像头"}); }

// how many keys a card has, and so how wide it is.
int CardKeys(const activity::Item& item) {
    using activity::Kind;
    switch (item.kind) {
    case Kind::Call: return 4;
    case Kind::Privacy:
        return (UsesMic(item) ? 1 : 0) + (UsesCam(item) ? 1 : 0) + 1;
    case Kind::Quiet:
    case Kind::Claude:
    case Kind::Transfer:
    case Kind::Phone:
    case Kind::Steam:
    case Kind::Charging:  // keep, close
    case Kind::Buds: return 2;
    default: return activity::Live(item.kind) ? 1 : 2;
    }
}
float CardWidth(const activity::Item& item) { return std::max(kCardWidth, 12 + 50.f * CardKeys(item) + 170); }
}  // namespace

ActivityChips::Box ActivityChips::CardBox(int index) const {
    if (index < 0 || size_t(index) >= chips.size() || size_t(index) >= items.size()) return {};
    const Box& chip = chips[size_t(index)];
    const float kCardWidth = CardWidth(items[size_t(index)]);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
    float scale = surface->Scale();
    float width = (info.rcMonitor.right - info.rcMonitor.left) / scale;
    const bool clock = items[size_t(index)].kind == activity::Kind::Timer || items[size_t(index)].kind == activity::Kind::Stopwatch;
    const bool live = activity::Live(items[size_t(index)].kind);
    const bool hasImage = live_view::HasCardImage(items[size_t(index)]);
    const float wide = clock || live || hasImage ? 357.f : kCardWidth;
    const float height = live_view::BudsHasImage(items[size_t(index)]) ? 212.f : clock ? 108.f : hasImage ? 152.f : live ? 144.f : items[size_t(index)].kind == activity::Kind::Recording ? kCardHeight : 124.f;
    if (style::DockVertical()) {
        float x = style::dockEdge == 0 ? chip.x + chip.w + kSpace : chip.x - kSpace - wide;
        return Box{x, chip.y, wide, height};
    }
    float x = std::clamp(chip.x, kMargin, std::max(kMargin, width - kMargin - wide));
    float y = style::DockAtTop() ? chip.y + chip.h + kSpace : chip.y - kSpace - height;
    // A hidden or slid-away bar leaves the chips past the screen edge: the card stays on the screen.
    const float tall = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    y = std::clamp(y, kMargin, std::max(kMargin, tall - kMargin - height));
    return Box{x, y, wide, height};
}

void ActivityChips::MeasureChipHost() {
    const Box& first = chips.empty() ? leaving.front().box : chips[0];
    float left = first.x, top = first.y, right = left, bottom = top;
    auto add = [&](const Box& box) {
        left = std::min(left, box.x);
        top = std::min(top, box.y);
        right = std::max(right, box.x + box.w);
        bottom = std::max(bottom, box.y + box.h);
    };
    for (size_t i = 0; i < chips.size(); ++i) {
        add(chips[i]);
        add(Drawn(i));
    }
    for (const auto& gone : leaving) {
        Box low = gone.box;
        low.h += 10;
        add(low);
    }
    if (open >= 0) card = CardBox();
    if (open >= 0 || grow > 0) add(card);
    // room for any chip's card all the time, so the window is not moved or resized when a card opens or
    // folds (a window resized at the end of a fold showed its old picture for a frame: the jump).
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) add(CardBox(int(i)));
    if (!style::DockVertical()) {
        left -= kRoom;
        right += kRoom;
    }
    float scale = surface->Scale();
    Box next{std::floor(left * scale) / scale, std::floor(top * scale) / scale, 0, 0};
    next.w = std::ceil(right * scale) / scale - next.x;
    next.h = std::ceil(bottom * scale) / scale - next.y;
    if (next.x != host.x || next.y != host.y || next.w != host.w || next.h != host.h) {
        host = next;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
        surface->Place(info.rcMonitor.left + int(host.x * scale + .5f), info.rcMonitor.top + int(host.y * scale + .5f), int(host.w * scale + .5f), int(host.h * scale + .5f));
    }
}

void ActivityChips::PlaceWindow() {
    if (chips.empty() && leaving.empty()) return;
    MeasureChipHost();
    // a peeking item stays under the media capsule; c19: so does every chip while the player is open.
    if ((!peek.empty() || (mediaOpen && mediaOpen())) && raiseMedia) raiseMedia();
}

void ActivityChips::DrawChipArrival(auto& local, const double& now, auto& join, auto& drawChip, size_t& index) {
    const auto& item = items[index];
    auto found = motions.find(Identity(item));
    float appear = found != motions.end() ? found->second.appear : 1.f;
    double since = found != motions.end() ? now - found->second.appearTime : 9;
    D2D1_RECT_F full = local(Drawn(index));
    D2D1_RECT_F box = full;
    float alpha = std::clamp(appear, 0.f, 1.f);
    bool peeking = !peek.empty() && Identity(item) == peek;
    if (peeking && chips.size() == 1) {
        Place at = place();
        float home = at.mediaRight - kWide, out = at.mediaRight + kSpace;
        alpha *= std::clamp((Drawn(0).x - home) / std::max(1.f, out - home) * 1.4f, 0.f, 1.f);
    }
    bool overflowTurn = int(index) == overflowAt && turnedAt && FrameClock::PacedTicks() - turnedAt < 1200;
    if ((stack && !peeking) || overflowTurn) {
        // one bar: the next slides in from the opposite side along the drag/turn axis with a subtle spring scale.
        float clamped = std::clamp(appear, 0.f, 1.f);
        float shift = (1 - appear) * (turnedHorizontal ? 26.f : 18.f) * float(turned);
        float scale = (turnedHorizontal ? .92f : .94f) + (turnedHorizontal ? .08f : .06f) * clamped;
        float cx = (full.left + full.right) / 2 + (turnedHorizontal ? shift : 0.f);
        float cy = (full.top + full.bottom) / 2 + (turnedHorizontal ? 0.f : shift);
        float hw = (full.right - full.left) / 2 * scale, hh = (full.bottom - full.top) / 2 * scale;
        box = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
        alpha = std::clamp(appear * 1.5f, 0.f, 1.f);
    } else if (appear < 1) {
        // as the media capsule arrives (NowBar: from a round at its place into its capsule, on
        // the same spring, not past its width), plain and Fluid alike.
        float w = kHigh + (full.right - full.left - kHigh) * std::clamp(appear, 0.f, 1.f);
        box.right = box.left + std::max(kHigh, w);
        alpha = std::min(1.f, appear * 3);
    }
    join(box);
    spots.push_back(Spot{box, kChip + int(index)});
    drawChip(item, box, full.right, alpha, since, int(index));
}

void ActivityChips::DrawFoldingOrb(auto& local, bool fluid, double now, ID2D1DeviceContext* context) {
    double folded = now - foldAt;
    if (!fluid || foldAt < 0 || folded >= .42) return;
    for (size_t i = 0; i < chips.size(); ++i) {
        if (Identity(items[i]) != foldId) continue;
        D2D1_RECT_F box = local(Drawn(i));
        // it leaves from the rightmost key (where the opening orb ended).
        D2D1_RECT_F from = local(foldFrom);
        float startX = cardKeys > 0 ? std::min(from.left + cardLastKey, from.right - 22) : (from.left + from.right) / 2;
        D2D1_POINT_2F middle = D2D1::Point2F(startX, (from.top + from.bottom) / 2);
        D2D1_POINT_2F home = D2D1::Point2F(box.left + 22, (box.top + box.bottom) / 2);
        if (folded < .26) {
            float k = float(Smooth((folded - .03) / .2));
            fluid_look::Orb(context, D2D1::Point2F(middle.x + (home.x - middle.x) * k, middle.y + (home.y - middle.y) * k), 9, float(folded) * 3);
        } else {
            float settle = float(Smooth((folded - .26) / .16));
            float r = 9 + 7 * settle;
            fluid_look::Rim(context, D2D1::RectF(home.x - r, home.y - r, home.x + r, home.y + r), r, 2.4f, float(folded) * 3, 1 - settle);
        }
        break;
    }

}

void ActivityChips::DrawRestingChips(auto& local, double now, auto& join, auto& drawChip) {
    for (size_t i = 0; i < chips.size(); ++i) {
        if (int(i) == open && grow > 0) {
            const auto home = local(Drawn(i));
            join(home);
            if (!folding) spots.push_back(Spot{home, kChip + int(i)});
            continue;
        }
        DrawChipArrival(local, now, join, drawChip, i);
    }
}

void ActivityChips::DrawChipClose(auto& local, const bool& fluid, const double& now, ID2D1DeviceContext*& context,
    auto& drawChip, auto& gone, float& progress) {
    D2D1_RECT_F full = local(gone.box), box = full;
    float alpha;
    bool turnedAway = overflowAt >= 0 && overflowAt < int(chips.size()) && std::fabs(gone.box.x - chips[size_t(overflowAt)].x) < 1 &&
                      turnedAt && FrameClock::PacedTicks() - turnedAt < 1200;
    if (stack || turnedAway) {
        // One bar: slides out along the switch axis (horizontal drag or vertical drag/wheel) with subtle depth.
        float k = progress * progress * (3 - 2 * progress);
        float shift = -k * (turnedHorizontal ? 26.f : 18.f) * float(turned);
        float scale = 1.f - (turnedHorizontal ? .08f : .06f) * k;
        float cx = (full.left + full.right) / 2 + (turnedHorizontal ? shift : 0.f);
        float cy = (full.top + full.bottom) / 2 + (turnedHorizontal ? 0.f : shift);
        float hw = (full.right - full.left) / 2 * scale, hh = (full.bottom - full.top) / 2 * scale;
        box = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
        alpha = 1 - k;
    } else if (fluid) {
        // Fluid (as the media capsule leaves): it draws in to a round at its symbol, the round swells
        // a little and closes, a coloured rim going round it.
        float draw = float(std::clamp(progress / .55, 0.0, 1.0)), close = float(std::clamp((progress - .5) / .5, 0.0, 1.0));
        float e = draw * draw * (3 - 2 * draw);
        float w = (full.right - full.left) + (kHigh - (full.right - full.left)) * e;
        float swell = close < .35f ? 1 + .08f * std::sin(close / .35f * 1.5708f) : 1.08f * (1 - (close - .35f) / .65f);
        float size = (full.bottom - full.top) * (close > 0 ? swell : 1);
        float cx = full.left + std::min(w, kHigh) / 2, cy = (full.top + full.bottom) / 2;
        box = close > 0 ? D2D1::RectF(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2) : D2D1::RectF(full.left, full.top, full.left + w, full.bottom);
        alpha = close > .35f ? 1 - (close - .35f) / .65f : 1.f;
        if (close > 0 && size > 2)
            fluid_look::Rim(context, draw::Inset(box, -2, -2), size / 2 + 2, 2.2f, float(now) * 3, std::clamp(1 - close, 0.f, 1.f) * .9f);
    } else {
        // it goes gently — a little smaller about its middle as it fades, in one piece.
        float k = 1 - (1 - progress) * (1 - progress) * (1 - progress);
        float scale = 1 - .15f * k, cx = (full.left + full.right) / 2, cy = (full.top + full.bottom) / 2;
        float hw = (full.right - full.left) / 2 * scale, hh = (full.bottom - full.top) / 2 * scale;
        box = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
        alpha = 1 - k;
    }
    if (alpha > 0) drawChip(gone.item, box, full.right, alpha, 9, -1);
}

void ActivityChips::DrawCopyKey(const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box,
    const bool& copied) {
    const D2D1_COLOR_F blue = Rgb(colour::kCodeBlue), green = Rgb(colour::kDoneGreen);
    const D2D1_RECT_F mark = D2D1::RectF(box.left + 16, box.top + 14, box.left + 44, box.top + 42);
    Fill(context, mark, 14, copied ? green : blue);
    Symbol(context, copied ? L"\xE73E" : L"\xE72E", 13, mark, light);
    draw::Label(context, loc::T(L"로그인 코드"), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(mark.right + 10, box.top + 12, box.right - 110, box.top + 30),
                Rgb(colour::kWhite), false);
    draw::Label(context, item.detail, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(mark.right + 10, box.top + 28, box.right - 110, box.top + 44),
                Rgb(colour::kWhite, .6f), false);
    const std::wstring button = copied ? loc::T(L"복사됨") : loc::T(L"복사");
    const float buttonWidth = draw::TextWidth(button, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + (copied ? 40 : 28);
    const D2D1_RECT_F copyKey = D2D1::RectF(box.right - 16 - buttonWidth, box.top + 14, box.right - 16, box.top + 42);
    Fill(context, copyKey, 14, copied ? green : D2D1::ColorF(blue.r, blue.g, blue.b, pressed == kCopy ? .7f : 1.f));
    if (copied) Symbol(context, L"\xE73E", 11, D2D1::RectF(copyKey.left + 8, copyKey.top, copyKey.left + 26, copyKey.bottom), light);
    draw::Label(context, button, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, copied ? Align::Leading : Align::Center,
                copied ? D2D1::RectF(copyKey.left + 26, copyKey.top, copyKey.right - 6, copyKey.bottom) : copyKey, light, false);
    spots.push_back(Spot{copyKey, kCopy});
    const std::wstring digits = item.label;
    const size_t count = std::max<size_t>(1, digits.size());
    const float gap = 6, row = box.right - box.left - 32;
    const float cell = std::min(38.f, (row - gap * float(count - 1)) / float(count));
    float left = box.left + 16 + (row - (cell * float(count) + gap * float(count - 1))) / 2;
    const D2D1_RECT_F digitsArea = D2D1::RectF(box.left + 16, box.top + 56, box.right - 16, box.top + 104);
    const double since = copyAt ? double(FrameClock::PacedTicks() - copyAt) : 1e9;
    for (size_t i = 0; i < digits.size(); ++i) {
        const D2D1_RECT_F cellBox = D2D1::RectF(left, box.top + 58, left + cell, box.top + 102);
        // after the copy each box goes green, one after another (about 55 ms apart).
        float turn = copied ? std::clamp(float((since - double(i) * 55) / 120), 0.f, 1.f) : 0.f;
        D2D1_COLOR_F face = Rgb(colour::kWhite, .1f);
        face = D2D1::ColorF(face.r + (green.r - face.r) * turn, face.g + (green.g - face.g) * turn, face.b + (green.b - face.b) * turn, .1f + .75f * turn);
        Fill(context, cellBox, 9, face);
        draw::Label(context, std::wstring(1, digits[i]), 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, cellBox, light, false);
        left += cell + gap;
    }
    spots.push_back(Spot{digitsArea, kCopy});
    context->PopLayer();
    return;
}

float ActivityChips::ComputeKeyGrowth(const double& atNow, const bool& reveal, const float& kOrb, const int& lastIndex,
    auto& reachedAt, int& index, float& bloom) {
    bloom = 0;
    if (!reveal) return 1.f;
    if (folding) {
        double t = atNow - foldAt - index * .03;
        return float(1 - Smooth(t / .13));
    }
    double t = (atNow - reachedAt(index)) / .28;
    bool last = index == lastIndex;
    if (t <= 0) return 0.f;
    if (t >= 1) return 1.f;
    if (!last) bloom = float(1 - t);
    // Out past its size and back (the media player's Fluid swing, about 12 %); the last starts at the orb's size.
    double c = 2.2;
    double back = 1 + (c + 1) * std::pow(t - 1, 3) + c * std::pow(t - 1, 2);
    float from0 = last ? kOrb / 22 : 0.f;
    return float(from0 + (1 - from0) * back);
}

void ActivityChips::DrawRecordingCard(const D2D1_COLOR_F& light, ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha) {
    const D2D1_RECT_F stopBtn = D2D1::RectF(box.left + 14, box.bottom - 42, box.left + 128, box.bottom - 12);
    Fill(context, stopBtn, 15, Rgb(colour::kDangerRed, pressed == kStop ? .72f : .95f));
    draw::Label(context, loc::T(L"녹화 중지"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, stopBtn, light, false);
    spots.push_back(Spot{stopBtn, kStop});
    draw::Label(context, loc::T(L"화면 녹화 중"), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(box.left + 16, box.top + 14, box.right - 110, box.top + 38), Rgb(colour::kWhite, alpha), false);
    draw::Label(context, activity::Text(item, false), 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing,
                D2D1::RectF(box.right - 120, box.top + 12, box.right - 16, box.top + 42), Rgb(colour::kDeepRed, alpha), false);
}

void ActivityChips::PaintCardActions(const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box,
    float& alpha) {
    if (item.kind == activity::Kind::LoginCode) {
        // Oriel's code card: the name and where it came from, a copy key, and the code in one box per digit.
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
        const bool copied = !item.running;
        return DrawCopyKey(light, context, item, box, copied);
    }
    if (activity::Live(item.kind)) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
        live_view::SourceCard(context, item, box, [&](const auto& target, live_view::Action action) {
            const int ids[] = {kOpen, kClose, kMute, kDeafen, kLeave, kMic, kCam, kKeep};
            spots.push_back({target, ids[int(action)]});
        });
        context->PopLayer();
        return;
    }
    if (item.kind == activity::Kind::Recording) {
        DrawRecordingCard(light, context, item, box, alpha);
        return;
    } else {
        const float mid = (box.left + box.right) * .5f;
        const D2D1_RECT_F openBtn = D2D1::RectF(box.left + 14, box.bottom - 42, mid - 4, box.bottom - 12);
        const D2D1_RECT_F closeBtn = D2D1::RectF(mid + 4, box.bottom - 42, box.right - 14, box.bottom - 12);
        Fill(context, openBtn, 15, Rgb(colour::kOrange, pressed == kOpen ? .22f : .34f));
        Fill(context, closeBtn, 15, Rgb(colour::kWhite, pressed == kClose ? .12f : .18f));
        draw::Label(context, loc::T(L"열기"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, openBtn, light, false);
        draw::Label(context, loc::T(L"숨기기"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, closeBtn, light, false);
        spots.push_back(Spot{openBtn, kOpen});
        spots.push_back(Spot{closeBtn, kClose});
        draw::Label(context, activity::Text(item, item.kind == activity::Kind::Stopwatch), 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(box.left + 16, box.top + 14, box.right - 16, box.top + 46), Rgb(colour::kOrange, alpha), false);
        return;
    }
}

void ActivityChips::PaintChipContents(ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box, float& fullRight, int& slot,
    auto& face, const bool& pill, D2D1_RECT_F& disc, float& words) {
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), words), nullptr);
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    // Two lines: the name or main fact on top, the time or detail below in a thinner face.
    std::wstring top = item.notice ? item.notice->app : activity::Live(item.kind) ? item.title : activity::Title(item.kind);
    const auto ink=face.ink;
    float textRight = fullRight - 14;
    draw::Label(context, loc::T(top), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(disc.right + 8, box.top + 5, textRight, box.top + 23),
                ink, false);
    draw::Label(context, activity::Text(item), 10.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(disc.right + 8, box.top + 22, textRight, box.bottom - 4),
                pill ? Rgb(colour::kWhite, item.running ? .66f : .45f) : live_view::Ink(item, item.running ? .66f : .45f), false);
    context->PopAxisAlignedClip();
    context->PopLayer();
    // The turns: in one bar, or the last place when not all fit.
    if (slot >= 0 && stack && DotsAlpha() > 0) {
        auto [count, index] = Dots();
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), DotsAlpha()),
                           nullptr);
        otb::Dots(context, box, count, index);
        context->PopLayer();
    } else if (slot >= 0 && slot == overflowAt) {
        otb::Dots(context, box, overflowCount, overflowIndex);
    }
}

void ActivityChips::DrawKeyBloom(ID2D1DeviceContext*& context, const double& atNow, D2D1_POINT_2F& centre, float& growth,
    float& bloom, auto& body) {
    if (growth <= .01f) return;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(growth, growth, centre) * before);
    body();
    context->SetTransform(before);
    if (bloom > 0) {
        float r = 22 * std::max(growth, .2f) + 3;
        fluid_look::Rim(context, D2D1::RectF(centre.x - r, centre.y - r, centre.x + r, centre.y + r), r, 2.f, float(atNow) * 3, bloom * .9f);
    }
}

void ActivityChips::DrawCardBackground(const D2D1_COLOR_F& ground, ID2D1DeviceContext*& context, auto& item, float& expansion,
    D2D1_RECT_F& box) {
    float radius = std::max(1.f, std::min(box.bottom - box.top, box.right - box.left) / 2);
    radius = std::min(radius, 34.f);
    Fill(context, box, radius, item.notice || activity::Live(item.kind) ? live_view::Background(item) : ground);
    D2D1_COLOR_F accent = item.kind == activity::Kind::Charging ? Rgb(colour::kChargeBlue) : Rgb(live_view::Accent(item));
    if (pill_look::On()) {
        if (accent.r + accent.g + accent.b < .35f) accent = Rgb(colour::kQuietAccent);
        pill_look::Halo(context, box, radius, accent, std::clamp(expansion, 0.f, 1.f));
    } else if (item.kind != activity::Kind::Timer && item.kind != activity::Kind::Stopwatch) {
        Glow(context, box, radius, D2D1::Point2F(box.left + 34, (box.top + box.bottom) / 2), accent, std::clamp(expansion, 0.f, 1.f));
    }
    // the Fluid rim, its colours going round as the card opens or folds (the media player's).
    if (style::Fluid()) fluid_look::Rim(context, box, radius, 1.2f, (box.bottom - box.top) * .004f, .75f);
    if (outlined) {
        Com<ID2D1SolidColorBrush> rim;
        context->CreateSolidColorBrush(Rgb(colour::kWhite, 0x66 / 255.f), rim.Put());
        if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(box, .5f, .5f), radius - .5f, radius - .5f), rim.Get(), 1);
    }
}

void ActivityChips::DrawChipSymbol(const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box,
    float& radius, const bool& pill, const bool& copied, const bool& clock, const D2D1_COLOR_F& accent, D2D1_RECT_F& disc,
    D2D1_POINT_2F& centre) {
    // the Fluid rim, as on the media capsule.
    if (style::Fluid() && !pill) fluid_look::Rim(context, box, radius, 1.2f, (box.bottom - box.top) * .004f, .75f);
    if (outlined) {
        Com<ID2D1SolidColorBrush> rim;
        context->CreateSolidColorBrush(Rgb(colour::kWhite, 0x66 / 255.f), rim.Put());
        if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(box, .5f, .5f), radius - .5f, radius - .5f), rim.Get(), 1);
    }
    double progress = item.progress;
    if (copied) progress = -1;
    if (item.kind == activity::Kind::Timer && item.total > 0) progress = 1 - item.seconds / item.total;
    // with a ring round it the icon is a little smaller (12, not 14), so the two do not crowd.
    // the pill runs the countdown along its edge, so the icon keeps its size.
    const float iconRadius = progress >= 0 && !pill ? 12.f : 14.f, glyphSize = progress >= 0 && !pill ? 14.f : 16.f;
    if (clock) {
        live_view::ClockIcon(context, item, D2D1::RectF(centre.x - iconRadius, centre.y - iconRadius, centre.x + iconRadius, centre.y + iconRadius));
    } else if (item.notice || activity::Live(item.kind)) {
        live_view::Icon(context, item, disc);
    } else if (item.kind == activity::Kind::Charging) {
        Com<ID2D1Brush> charge = ChargeBrush(context, disc);
        if (charge) context->FillEllipse(D2D1::Ellipse(centre, iconRadius, iconRadius), charge.Get());
        glyphs::Draw(context, item.symbol.empty() ? activity::Glyph(item.kind) : item.symbol.c_str(), light, centre, glyphSize);
    } else {
        Fill(context, D2D1::RectF(centre.x - iconRadius, centre.y - iconRadius, centre.x + iconRadius, centre.y + iconRadius), iconRadius, accent);
        glyphs::Draw(context, copied ? "check" : item.symbol.empty() ? activity::Glyph(item.kind) : item.symbol.c_str(), light, centre, glyphSize);
    }
    if (progress >= 0 && pill && item.kind == activity::Kind::LoginCode) pill_look::Countdown(context, centre, 15.5f, 1 - progress, accent);
    else if (progress >= 0 && pill) pill_look::EdgeProgress(context, box, radius, progress, accent, 2.2f);
    else if (progress >= 0) Ring(context, centre, 16.5f, progress, accent);
}

// The light's left edge along a track that long, at a moment of the clock.
float LightAt(float track, double milliseconds) {
    const double phase = std::fmod(milliseconds / 1250.0, 1.0);
    const float eased = float(phase < .5 ? 2.0 * phase * phase : 1.0 - std::pow(-2.0 * phase + 2.0, 2.0) / 2.0);
    return -track * .34f + track * 1.34f * eased;
}
static float LoadingLight(float track) { return LightAt(track, FrameClock::Milliseconds()); }

static void DrawChipLoading(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, const D2D1_COLOR_F& accent, bool light, float least) {
    // Animated bar loading sweep along the bottom edge while an AI assistant is generating a response.
    const bool aiLoading = live_view::LoadingBar(item);
    if (aiLoading && (box.right - box.left) > least) {
        const float trackL = box.left + 16.f, trackR = box.right - 16.f;
        const float trackW = std::max(1.f, trackR - trackL);
        const float trackY = box.bottom - 4.f;
        Fill(context, D2D1::RectF(trackL, trackY, trackR, trackY + 2.5f), 1.25f, Rgb(colour::kWhite, .16f));
        if (!light) return;
        const float from = trackL + LoadingLight(trackW);
        const float sL = std::max(trackL, from);
        const float sR = std::min(trackR, from + trackW * .34f);
        if (sR > sL + 1.f) Fill(context, D2D1::RectF(sL, trackY, sR, trackY + 2.5f), 1.25f, accent);
    }
}

void ActivityChips::DrawChipFace(const D2D1_COLOR_F& ground, const D2D1_COLOR_F& light, const bool& fluid,
    ID2D1DeviceContext*& context, auto& item, D2D1_RECT_F& box, float& fullRight, float& alpha, double& since, int& slot) {
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
    float radius = std::min(kHigh, box.bottom - box.top) / 2;
    if (item.kind == activity::Kind::PrismOverride) {
        if (!(lifted && slot >= 0)) DrawDisc(context, box, item, surface->Scale());
        context->PopLayer();
        return;
    }
    const auto face=live_view::CompactPalette(item,pill_look::On(),ground);
    const bool clock=face.clock,pill=face.pill,copied=face.copied;
    if (headlineStyle) {
        auto shape = Squircle(box, radius, headline::kCurve);
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(0u), brush.Put());
        if (shape && brush) context->FillGeometry(shape.Get(), brush.Get());
        if (!cardRim) headline::Rim(context, box, radius, face.accent, 1);
        const auto tile = D2D1::RectF(box.left + 4, box.top + 4, box.left + 40, box.top + 40);
        headline::Icon(context, item, tile, 4, radius, clock ? Rgb(colour::kClockViolet) : face.accent);
        if (box.right - box.left > 62)
            draw::Label(context, live_view::CompactText(item), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                        D2D1::RectF(box.left + 44, box.top, box.right - 8, box.bottom), D2D1::ColorF(colour::kWhite,1), false);
        context->PopLayer();
        return;
    }
    Fill(context,box,radius,face.background);
    if(clock&&!pill)live_view::ClockSurface(context,box,radius);
    const auto accent=face.accent;
    // the app's own icon and its main colour.
    D2D1_RECT_F disc = D2D1::RectF(box.left + 8, box.top + 8, box.left + 36, box.top + 36);
    D2D1_POINT_2F centre = D2D1::Point2F(disc.left + 14, disc.top + 14);
    // each chip its own shape (always round keeps the leftmost open).
    bool small = slot >= 0 && size_t(slot) < roundAt.size() ? bool(roundAt[size_t(slot)]) : round;
    // the words go with the drawn width (a chip shrinking to a round keeps them until it is narrow,
    // then they fade), and a round has its icon's glow too.
    float drawnWide = box.right - box.left;
    float words = std::clamp((drawnWide - kRound - 16) / 50, 0.f, 1.f);
    if (words <= 0) small = true;
    else if (small && words > 0) small = false;
    if (pill) pill_look::Halo(context, box, radius, accent, item.running ? 1.f : .55f);
    else if (!clock) Glow(context, box, radius, centre, accent, (item.running ? 1.f : .6f) * (drawnWide < kRound + 8 ? .85f : 1.f));
    DrawChipSymbol(light, context, item, box, radius, pill, copied, clock, accent, disc, centre);
    if (!small) {
        PaintChipContents(context, item, box, fullRight, slot, face, pill, disc, words);
        DrawChipLoading(context, item, box, accent, !(lifted && slot >= 0), kLoadingLeast);
    }
    // Fluid: a light runs along the edge as it arrives.
    if (slot >= 0 && fluid && since < .8) fluid_look::Sweep(context, box, radius, float(since / .8));
    context->PopLayer();
}

void ActivityChips::UpdateCardScrolling(bool& scrolling) {
    if (scrolling != cardScrolling) {
        cardScrolling = scrolling;
        if (scrolling) frame_timer::Start(surface->Handle(), kCardFrames);
        else frame_timer::Stop(surface->Handle(), kCardFrames);
    }
}

void ActivityChips::DrawDepartingChips(auto& local, const bool& fluid, const double& now, ID2D1DeviceContext*& context,
    auto& drawChip) {
    // the ones leaving, under the rest — plain: they fade and sink; Fluid: they draw in to a round
    // at the symbol and fade there.
    for (const auto& gone : leaving) {
        double length = fluid ? .4 : .25;
        float p = float(std::clamp((now - gone.start) / length, 0.0, 1.0));
        DrawChipClose(local, fluid, now, context, drawChip, gone, p);
    }
}

void ActivityChips::DrawChipTransition(auto& local, auto& drawChip, auto& item, auto& from, float& expansion) {
    // the chip's own face fades out as the card opens (and back in as it folds) while the card's
    // keys come in over it — no moment with nothing inside (the blink), and folding no longer drops the keys at once.
    float chipAlpha = std::clamp(1 - expansion / .45f, 0.f, 1.f);
    if (chipAlpha > 0) {
        D2D1_RECT_F face = local(from);
        drawChip(item, face, face.right, chipAlpha, 9, open);
    }
}

bool ActivityChips::PrepareKeyOrbit(D2D1_RECT_F& box, const bool& reveal, int& keyIndex, float& lastKey) {
    if (!folding && keyIndex > 0) {
        cardKeys = keyIndex;
        cardLastKey = lastKey - box.left;
    }
    if (!reveal || folding || lastKey < 0) return true;
    return false;
}

void ActivityChips::PaintKeyOrbit(ID2D1DeviceContext*& context, const double& atNow, const float& kOrbSpeed,
    const float& kOrb, const double& kToFirst, const D2D1_POINT_2F& icon, const D2D1_POINT_2F& firstKey, float& middle,
    float& lastKey, double& t, double& end) {
    if (t < 0 || atNow >= end) return;
    D2D1_POINT_2F at;
    if (t < kToFirst) {
        float k = float(Smooth(t / kToFirst));
        at = D2D1::Point2F(icon.x + (firstKey.x - icon.x) * k, icon.y + (firstKey.y - icon.y) * k);
    } else {
        at = D2D1::Point2F(std::min(firstKey.x + float(t - kToFirst) * kOrbSpeed, lastKey), middle);
    }
    float radius = kOrb * float(Smooth(t / .08));
    if (radius > .5f) fluid_look::Orb(context, at, radius, float(atNow) * 3);
}

void ActivityChips::DrawKeyDisc(ID2D1DeviceContext*& context, float& keyAlpha, float& x, float& middle, int& keyIndex,
    auto& grown, auto& bloomed, int& id, const wchar_t*& sign, D2D1_COLOR_F& face, D2D1_COLOR_F& ink) {
    D2D1_RECT_F disc = D2D1::RectF(x, middle - 22, x + 44, middle + 22);
    float bloom = 0, g = grown(keyIndex++, bloom);
    face.a *= keyAlpha * (pressed == id ? .65f : 1);
    ink.a *= keyAlpha;
    bloomed(D2D1::Point2F(x + 22, middle), g, bloom, [&] {
        Fill(context, disc, 22, face);
        Symbol(context, sign, 16, disc, ink);
    });
    spots.push_back(Spot{disc, id});
}

bool ActivityChips::PaintSpecialCard(ID2D1DeviceContext* context, const activity::Item& item, D2D1_RECT_F box, float alpha) {
    if (item.notice) {
        live_view::ExternalCard(context, item, box, alpha, [&](const auto& target, bool openApp) {
            spots.push_back({target, openApp ? kOpen : kClose});
        });
        return true;
    }
    if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) {
        live_view::ClockCard(context, item, box, alpha, [&](const auto& target, activity::Control action) {
            spots.push_back({target, action == activity::Control::Toggle ? kToggle : action == activity::Control::Reset ? kReset : kLap});
        });
        return true;
    }
    return false;
}

void ActivityChips::PaintRevealedActions(const D2D1_COLOR_F& light, ID2D1DeviceContext* context, const activity::Item& item,
    float expansion, D2D1_RECT_F box, float alpha, double atNow, bool reveal, const D2D1_POINT_2F& icon,
    int lastIndex, const D2D1_POINT_2F& firstKey) {
    // the orb comes out of the folded chip's symbol, goes (while the card opens) to the leftmost key's
    // place, then runs right making the keys; at the rightmost it grows into that key.
    constexpr float kOrb = 7, kOrbSpeed = 500;  // DIPs a second along the keys
    constexpr double kToFirst = .22;            // from the symbol to the leftmost key
    const double orbStart = cardAt;
    auto reachedAt = [&](int index) { return orbStart + kToFirst + 50.0 * index / kOrbSpeed; };
    float keyAlpha = reveal && !folding ? std::clamp(expansion * 3, 0.f, 1.f) : alpha;
    if (alpha <= 0 && !(reveal && !folding && expansion > .05f)) return;
    if (PaintSpecialCard(context, item, box, alpha)) return;
    float middle = (box.top + box.bottom) / 2, x = box.left + 12;
    int keyIndex = 0;
    float lastKey = -1;
    // How far key `index` has come out (0 none .. 1, a little past on the way); its round's light, 0 when done.
    auto grown = [&](int index, float& bloom) {
        return ComputeKeyGrowth(atNow, reveal, kOrb, lastIndex, reachedAt, index, bloom);
    };
    auto bloomed = [&](D2D1_POINT_2F centre, float g, float bloom, const std::function<void()>& body) {
        DrawKeyBloom(context, atNow, centre, g, bloom, body);
    };
    auto key = [&](int id, const wchar_t* sign, D2D1_COLOR_F face, D2D1_COLOR_F ink) {
        DrawKeyDisc(context, keyAlpha, x, middle, keyIndex, grown, bloomed, id, sign, face, ink);
        lastKey = x + 22;
        x += 50;
    };
    // The orb itself, from the symbol to the last key, over the keys; then the counts for the next drawing.
    auto orb = [&] {
        if (PrepareKeyOrbit(box, reveal, keyIndex, lastKey)) return;
        double t = atNow - orbStart, end = reachedAt(keyIndex - 1);
        return PaintKeyOrbit(context, atNow, kOrbSpeed, kOrb, kToFirst, icon, firstKey, middle, lastKey, t, end);
    };
    return PaintCardActions(light, context, item, box, alpha);
}

void ActivityChips::PaintExpandedChip(auto& local, auto& ground, auto& light, auto& fluid, auto& join, auto& context,
    auto& drawChip) {
    if (chips.empty()) return;
    if (open < 0 || grow <= 0) return;
    const auto& item = items[size_t(open)];
    Box from = Drawn(size_t(open));
    float expansion = float(std::min(growAcross, growDown)), across = float(growAcross), down = float(growDown);
    Box now{from.x + (card.x - from.x) * across, from.y + (card.y - from.y) * down, from.w + (card.w - from.w) * across, from.h + (card.h - from.h) * down};
    D2D1_RECT_F box = local(now);
    join(box);
    DrawCardBackground(ground, context, item, expansion, box);
    cardRim = headlineStyle;  // the rim is the card's until it is a chip again
    DrawChipTransition(local, drawChip, item, from, expansion);
    cardRim = false;
    if (headlineStyle && item.kind != activity::Kind::PrismOverride) {
        const float high = std::min(box.bottom - box.top, box.right - box.left) / 2;
        const float lit = folding ? std::clamp((1 - expansion) * 10, 0.f, 1.f) : 1 - std::clamp(expansion * 2.5f, 0.f, 1.f);
        headline::Rim(context, box, std::min(high, 34.f), live_view::CompactPalette(item, pill_look::On(), ground).accent, lit);
    }
    float alpha = std::clamp((expansion - (folding ? .4f : .35f)) / .5f, 0.f, 1.f);
    if (!folding) spots.push_back(Spot{box, kCard});
    // Fluid (not the media player, after its movement): a small orb comes out of the chip's symbol
    // and runs right over the keys' places; where it has passed a round grows and shows the key (swinging a little
    // past, a light going round it), and at the last place the orb itself grows into the last key. Folding, the keys
    // draw back into rounds one after another (the orb then goes from the last key back to the symbol).
    const double atNow = FrameClock::Paced();  // (`now` is the card's box here)
    const bool reveal = fluid && cardAt >= 0;
    const D2D1_RECT_F chipFace = local(from), finalCard = local(card);
    const D2D1_POINT_2F icon = D2D1::Point2F(chipFace.left + 22, (chipFace.top + chipFace.bottom) / 2);
    const int lastIndex = cardKeys > 0 ? cardKeys - 1 : 99;
    // When the orb gets to key `index` (by the card's final places).
    const D2D1_POINT_2F firstKey = D2D1::Point2F(finalCard.left + 34, (finalCard.top + finalCard.bottom) / 2);
    PaintRevealedActions(light, context, item, expansion, box, alpha, atNow, reveal, icon, lastIndex, firstKey);
}

// Nothing on the row moves, opens, comes or goes.
bool ActivityChips::Still() const {
    const double now = FrameClock::Paced();
    auto& clock = FrameClock::Instance();
    if (chips.empty() || !leaving.empty() || open >= 0 || grow > 0 || pullIndex >= 0 || clock.Running(&copyAt) || clock.Running(this) || clock.Running(&growTime) ||
        (foldAt >= 0 && now - foldAt <= .8)) return false;
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
        const auto motion = motions.find(Identity(items[i]));
        if (motion != motions.end() && (motion->second.appear < 1 || now - motion->second.appearTime < 1)) return false;
    }
    return true;
}

// After a drawing of the row at rest: a picture for each chip that has something moving.
void ActivityChips::MakeLifts() {
    std::set<std::wstring> used;
    const float scale = surface->Scale();
    for (size_t i = 0; lifted && i < chips.size() && i < items.size(); ++i) {
        const bool disc = items[i].kind == activity::Kind::PrismOverride;
        const Box box = Drawn(i);
        if (!disc && (!live_view::LoadingBar(items[i]) || box.w <= kLoadingLeast)) continue;
        const auto id = Identity(items[i]);
        auto& lift = lifts[id];
        if (!lift || lift->disc != disc) lift = std::make_unique<Lift>();
        lift->disc = disc;
        used.insert(id);
        const float left = (box.x - host.x) * scale, top = (box.y - host.y) * scale;
        if (disc) {
            const LONG x = LONG(std::floor(left)), y = LONG(std::floor(top));
            const int size = int(std::ceil(std::min(box.w, box.h) * scale)) + 2, wide = int(std::ceil(box.w * scale)) + 2, high = int(std::ceil(box.h * scale)) + 2;
            if (!lift->picture.Make(*surface, std::max(size, wide), std::max(size, high))) continue;
            const auto at = D2D1::RectF(left / scale - float(x) / scale, top / scale - float(y) / scale, left / scale - float(x) / scale + box.w, top / scale - float(y) / scale + box.h);
            lift->picture.Draw([&](ID2D1DeviceContext* context) { DrawDisc(context, at, items[i], scale, 0); });
            lift->picture.Window({x, y, x + std::max(size, wide), y + std::max(size, high)});
        } else {
            const float lead = LoadingLead();
            const float track = std::max(1.f, box.w - lead - 16), light = track * .34f;
            const auto accent = live_view::CompactPalette(items[i], pill_look::On(), Rgb(colour::kBlack, .94f)).accent;
            const D2D1_RECT_F bar = D2D1::RectF(left + lead * scale, top + (box.h - 4) * scale, left + (lead + track) * scale, top + (box.h - 1.5f) * scale);
            if (!lift->light.Make(*surface, bar, light * scale, accent)) continue;
        }
    }
    std::erase_if(lifts, [&](const auto& each) { return !used.count(each.first); });
    if (lifted) MoveLifts();
}

bool ActivityChips::MoveLifts() {
    const float scale = surface->Scale();
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
        const auto lift = lifts.find(Identity(items[i]));
        if (lift == lifts.end()) continue;
        const Box box = Drawn(i);
        const float left = (box.x - host.x) * scale;
        if (lift->second->disc) {
            if (!lift->second->picture.Made()) return false;
            const float top = (box.y - host.y) * scale;
            lift->second->picture.Turn(DiscTurn(), left - std::floor(left) + box.w * scale / 2, top - std::floor(top) + box.h * scale / 2);
            lift->second->picture.Show();
        } else {
            if (!lift->second->light.Made()) return false;
            lift->second->light.Move(LoadingLight(std::max(1.f, box.w - LoadingLead() - 16)) * scale);
            lift->second->light.Show();
        }
    }
    return true;
}

// While an assistant answers or a record turns only their pictures move.
void ActivityChips::PaintLoadingBars() {
    if (!lifted || !Still() || !MoveLifts()) Paint();
}

void ActivityChips::Paint() {
    if (chips.empty() && leaving.empty()) return;
    spots.clear();
    lifted = style::Animations() && discTimer && Still();
    auto local = [this](const Box& box) { return D2D1::RectF(box.x - host.x, box.y - host.y, box.x - host.x + box.w, box.y - host.y + box.h); };
    const D2D1_COLOR_F ground = Rgb(colour::kBlack, .94f), light = Rgb(colour::kWhite);
    const bool fluid = style::FluidMotion() && style::Animations();
    const double now = FrameClock::Paced();
    // The window takes the pointer only on its pieces.
    D2D1_RECT_F input = chips.empty() ? D2D1::RectF(0, 0, 0, 0) : local(Drawn(0));
    auto join = [&input](const D2D1_RECT_F& box) {
        input.left = std::min(input.left, box.left);
        input.top = std::min(input.top, box.top);
        input.right = std::max(input.right, box.right);
        input.bottom = std::max(input.bottom, box.bottom);
    };
    const auto picture = [&](ID2D1DeviceContext* context) {
        // One chip: `full` its whole place, `box` what is drawn of it now; `slot` its index, or -1 for one leaving.
        auto drawChip = [&](const activity::Item& item, D2D1_RECT_F box, float fullRight, float alpha, double since, int slot) {
            DrawChipFace(ground, light, fluid, context, item, box, fullRight, alpha, since, slot);
        };
        DrawDepartingChips(local, fluid, now, context, drawChip);
        // The orb settles on top of the card, including on early return.
        struct AtEnd {
            std::function<void()> step;
            ~AtEnd() { step(); }
        } foldOrb{[&] { DrawFoldingOrb(local, fluid, now, context); }};
        DrawRestingChips(local, now, join, drawChip);
        PaintExpandedChip(local, ground, light, fluid, join, context, drawChip);
    };
    surface->Draw(picture);
    MakeLifts();
    surface->SetInputArea(input);
    bool scrolling = open >= 0 && !folding && (cardTitle.Moving() || cardDetail.Moving());
    UpdateCardScrolling(scrolling);
    SetDiscTimer(NeedsFrames());  // a chip may have grown to show its bar, or folded
}

void ActivityChips::Open(int index) {
    if (index < 0 || index >= int(chips.size())) return;
    if (open >= 0 && index != open) {
        const auto next = activity::Key(items[size_t(index)]);
        if (!style::Animations()) {
            Fold();
            Open(index);
        } else {
            if (!folding) Fold();
            pendingOpen = next;
        }
        return;
    }
    pendingOpen.clear();
    if (expanding) expanding();
    open = index;
    folding = false;
    openKind = items[index].kind;
    openKey = activity::Key(items[index]);
    card = CardBox();
    growFrom = grow;
    growTo = 1;
    growTime = 0;
    cardAt = FrameClock::Paced();
    foldAt = -1;
    cardTitle.Rest();
    cardDetail.Rest();
    if (openKind != lastCardKind) cardKeys = 0;
    lastCardKind = openKind;
    RunReveal(1.3);
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &ActivityChips::OutsideHook, GetModuleHandleW(nullptr), 0);
    // an opened card is over the media capsule (and anything else beside it).
    SetWindowPos(surface->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    Refresh();
    AnimateCard();
}

void ActivityChips::Fold() {
    pendingOpen.clear();
    CancelHold();
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
    if (open < 0 || folding) return;
    // the card folds back into its chip (it used to vanish).
    folding = true;
    growFrom = grow;
    growTo = 0;
    growTime = 0;
    foldAt = FrameClock::Paced();
    foldId = Identity(items[size_t(open)]);
    foldFrom = card;
    if (grow > 0) {
        Box from = Drawn(size_t(open));
        foldFrom = Box{from.x + (card.x - from.x) * float(growAcross), from.y + (card.y - from.y) * float(growDown),
                       from.w + (card.w - from.w) * float(growAcross), from.h + (card.h - from.h) * float(growDown)};
    }
    RunReveal(.5);
    AnimateCard();
}

void ActivityChips::FrameDraw(bool place) {
    framePlace = framePlace || place;
    FrameClock::Instance().Later(this, [this] {
        bool placing = framePlace;
        framePlace = false;
        if (!shown || (chips.empty() && leaving.empty())) return;
        if (placing && !chips.empty()) PlaceWindow();
        Paint();
    });
}

// frames for the Fluid keys and the folding orb, which outlast the card's own spring.
void ActivityChips::RunReveal(double length) {
    if (!style::FluidMotion() || !style::Animations()) return;
    revealUntil = std::max(revealUntil, FrameClock::Paced() + length);
    if (FrameClock::Instance().Running(&revealFrames)) return;
    FrameClock::Instance().Run(&revealFrames, [this](double) {
        if (shown && !chips.empty()) FrameDraw(false);
        return FrameClock::Paced() < revealUntil;
    });
}

void ActivityChips::StepCardSpring(auto& settle) {
    // the media player's own movement (NowBar::Retarget) — plain: one critically damped spring (omega 36)
    // both ways; Fluid: opening widens first and then rises, folding drops first and then narrows. Neither swings
    // past its end, so a folding card never comes back out of its chip. The app's animation speed is in `seconds`.
    FrameClock::Instance().Run(&growTime, [this, settle](double seconds) {
        growTime += std::min(seconds, 1.0 / 30) * style::Pace();
        auto spring = [](double time, double omega) { return time <= 0 ? 0.0 : 1 - (1 + omega * time) * std::exp(-omega * time); };
        double t = growTime, across = spring(t, 36), down = across;
        bool opening = growTo > 0;
        if (style::FluidMotion()) {
            across = opening ? spring(t, 30) : spring(t - .05, 30);
            down = opening ? spring(t - .04, 28) : spring(t, 34);
        }
        bool settled = std::min(across, down) > .998;
        if (settled) across = down = 1;
        growAcross = fromAcross + (growTo - fromAcross) * across;
        growDown = fromDown + (growTo - fromDown) * down;
        grow = std::max(growAcross, growDown);
        if (settled) {
            grow = growAcross = growDown = growTo;
            growSpeed = 0;
            settle();
            return false;
        }
        if (shown && !chips.empty()) FrameDraw(true);
        return true;
    });
}

void ActivityChips::AnimateCard() {
    auto settle = [this] {
        if (growTo <= 0) {
            open = -1;
            folding = false;
            grow = growAcross = growDown = 0;
            const auto pending = std::move(pendingOpen);
            pendingOpen.clear();
            if (!pending.empty()) {
                for (size_t i = 0; i < items.size(); ++i) {
                    if (activity::Key(items[i]) != pending) continue;
                    Open(int(i));
                    return;
                }
            }
        }
        if (shown && !chips.empty()) {
            PlaceWindow();
            Paint();
        }
    };
    fromAcross = growAcross;
    fromDown = growDown;
    if (!style::Animations()) {
        grow = growAcross = growDown = growTo;
        settle();
        return;
    }
    StepCardSpring(settle);
}

void ActivityChips::RemoveDepartedChips(double& seconds, bool& moving, bool& fluid, double&) {
    // Fluid's edge light runs for its first .8 s.
    double now = FrameClock::Paced();
    for (const auto& [id, motion] : motions)
        if (fluid && now - motion.appearTime < .85) moving = true;
    // the one-bar dots fade on this clock.
    if (stack && DotsAlpha() > 0) moving = true;
    // the one-bar pull springs back on both axes.
    if (held < 0 && (pullX != 0 || pullXSpeed != 0 || pullY != 0 || pullYSpeed != 0)) {
        Spring(pullX, pullXSpeed, 0, seconds, fluid);
        Spring(pullY, pullYSpeed, 0, seconds, fluid);
        const bool xDone = std::fabs(pullX) < .3f && std::fabs(pullXSpeed) < 1;
        const bool yDone = std::fabs(pullY) < .3f && std::fabs(pullYSpeed) < 1;
        if (xDone) pullX = pullXSpeed = 0;
        if (yDone) pullY = pullYSpeed = 0;
        if (xDone && yDone) pullIndex = -1;
        else moving = true;
    }
    // the leaving ones finish; with nothing left the window goes.
    {
        double length = fluid ? .4 : .25;
        leaving.erase(std::remove_if(leaving.begin(), leaving.end(), [&](const Leaving& gone) { return now - gone.start >= length; }), leaving.end());
        if (!leaving.empty()) moving = true;
        else if (chips.empty() && shown) PostMessageW(surface->Handle(), kHideNow, 0, 0);
    }
    // A peek going back under the media is done once it is there.
    if (!peek.empty() && !peekOut && !chips.empty()) {
        auto found = motions.find(peek);
        if (found == motions.end() || std::fabs(found->second.x - chips[0].x) < .5f) PostMessageW(surface->Handle(), kPeekDone, 0, 0);
    }
}

void ActivityChips::StepChipAppearance(double& seconds, bool& moving, bool& fluid, double& pace, auto& motion) {
    if ((motion.appear < 1 || motion.appearSpeed != 0) && !stack) {
        // the media capsule's spring (omega 36 plain, the across 30 in Fluid), timed from its arrival.
        // Cold icons and first composition can outlast the spring. Start at the first
        // delivered frame even if the previous frame preceded a display transition.
        const double now = FrameClock::Paced();
        double t = now - motion.appearTime;
        if (motion.appear == 0 && t > .016) {
            t = .016;
            motion.appearTime = now - t;
        }
        const double omega = fluid ? 30 : 36;
        float k = float(t <= 0 ? 0 : 1 - (1 + omega * t) * std::exp(-omega * t));
        motion.appearSpeed = 0;
        if (k > .998f) motion.appear = 1;
        else {
            motion.appear = std::max(motion.appear, k);
            moving = true;
        }
    } else if (motion.appear < 1 || motion.appearSpeed != 0) {
        if (fluid) {
            Spring(motion.appear, motion.appearSpeed, 1, seconds * pace * .8, true);
            if (std::fabs(motion.appear - 1) < .002f && std::fabs(motion.appearSpeed) < .02f) {
                motion.appear = 1;
                motion.appearSpeed = 0;
            } else {
                moving = true;
            }
        } else {
            motion.appear = std::min(1.f, motion.appear + float(seconds / .22));
            motion.appearSpeed = 0;
            if (motion.appear < 1) moving = true;
        }
    }
}

void ActivityChips::AdvanceChipMotion(double& seconds, bool& moving, bool& fluid, double& pace, size_t& index, auto& motion) {
    Spring(motion.x, motion.speed, chips[index].x, seconds * pace, fluid);
    if (std::fabs(motion.x - chips[index].x) < .3f && std::fabs(motion.speed) < 1) {
        motion.x = chips[index].x;
        motion.speed = 0;
    } else {
        moving = true;
    }
    Spring(motion.w, motion.wSpeed, chips[index].w, seconds * pace, fluid);
    if (std::fabs(motion.w - chips[index].w) < .3f && std::fabs(motion.wSpeed) < 1) {
        motion.w = chips[index].w;
        motion.wSpeed = 0;
    } else {
        moving = true;
    }
}

void ActivityChips::StepMotions(double seconds, bool& moving) {
    bool fluid = style::FluidMotion();
    double pace = style::Pace();
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
        Motion& motion = motions[Identity(items[i])];
        // a new place is taken after a short wait (the gap of one that left is held a moment, and the row
        // moves from the left one after another).
        if (std::fabs(chips[i].x - motion.target) > .3f) {
            bool started = std::fabs(motion.x - motion.target) > .3f || std::fabs(motion.speed) > 1;
            motion.target = chips[i].x;
            double now = FrameClock::Paced();
            if (!started && motion.wait < now) motion.wait = std::max(now, holdUntil) + .02 * double(i);
        }
        if (motion.w <= 1) motion.w = chips[i].w;
        bool dragging = int(i) == held && heldDragged && reordering;
        if (FrameClock::Paced() < motion.wait && !dragging) {
            moving = true;
        } else if (dragging) {
            // a dragged chip turning round (or back) shrinks about where it is held — icon and background
            // together, not the words alone.
            Spring(motion.w, motion.wSpeed, chips[i].w, seconds * pace, fluid);
            if (std::fabs(motion.w - chips[i].w) < .3f && std::fabs(motion.wSpeed) < 1) {
                motion.w = chips[i].w;
                motion.wSpeed = 0;
            } else {
                moving = true;
            }
            motion.x = heldPointer - heldGrab * motion.w / heldWidth;
        } else if (!(int(i) == held && heldDragged)) {
            AdvanceChipMotion(seconds, moving, fluid, pace, i, motion);
        }
        StepChipAppearance(seconds, moving, fluid, pace, motion);
    }
    RemoveDepartedChips(seconds, moving, fluid, pace);
}

void ActivityChips::Animate() {
    if (!style::Animations()) {
        for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
            Motion& motion = motions[Identity(items[i])];
            motion.x = chips[i].x;
            motion.speed = 0;
            motion.appear = 1;
            motion.appearSpeed = 0;
        }
        if (!peek.empty() && !peekOut) PostMessageW(surface->Handle(), kPeekDone, 0, 0);
        PlaceWindow();
        Paint();
        return;
    }
    if (animating) return;
    animating = true;
    FrameClock::Instance().Run(this, [this](double seconds) {
        bool moving = false;
        StepMotions(seconds, moving);
        if (shown && (!chips.empty() || !leaving.empty()))
            FrameDraw(!chips.empty());
        if (!moving) animating = false;
        return moving;
    });
}

void ActivityChips::Tick() {
    // The times move with the clock; the list changes by message.
    size_t before = chips.size();
    Layout();
    if (chips.size() != before || (open >= 0 && (size_t(open) >= items.size() || activity::Key(items[size_t(open)]) != openKey))) {
        Refresh();
        return;
    }
    ArmClock();
    if (!leaving.empty()) Animate();
    if (!shown || FrameClock::Instance().Running(this) || FrameClock::Instance().Running(&growTime)) return;
    // The same words as on the last tick: nothing to draw. What has a dial of its own is always drawn.
    const bool dial = std::any_of(items.begin(), items.end(), [](const auto& item) { return !activity::Live(item.kind) || item.progress >= 0 || item.total > 0; });
    std::wstring words = RowWords();
    if (lifted && Still() && !dial && words == tickWords) return;
    tickWords = std::move(words);
    Paint();
}

void ActivityChips::CopyCode() {
    if (open < 0 || size_t(open) >= items.size()) return;
    const auto item = items[size_t(open)];
    if (!item.running) return;
    if (probeOpen) probeOpen(item);
    else activity::OpenItem(item);
    copyAt = FrameClock::PacedTicks();
    FrameClock::Instance().Run(&copyAt, [this](double) {
        if (shown) FrameDraw(false);
        return FrameClock::PacedTicks() - copyAt < 700;
    });
    // as in the video: the card stays a moment in green, then folds.
    SetTimer(surface->Handle(), kCopyFold, 1100, nullptr);
}

void ActivityChips::CancelHold() {
    KillTimer(surface->Handle(), kHold);
    heldIndex = -1;
    if (held < 0 && GetCapture() == surface->Handle()) ReleaseCapture();
}

void ActivityChips::FlightBump(double progress) {
    flightLight = progress < 0 ? 0.f : float(std::sin(std::clamp(progress, 0.0, 1.0) * 3.141592653589793));
    if (shown) Paint();
}

bool ActivityChips::FlightTarget(HMONITOR on, RECT& rect, const std::wstring& key) const {
    if (!shown || on != (monitor ? monitor() : style::DockMonitor())) return false;
    for (size_t i = 0; i < chips.size() && i < items.size(); ++i) {
        if (!key.empty() ? activity::Key(items[i]) != key :
            (items[i].kind != activity::Kind::Timer && items[i].kind != activity::Kind::Stopwatch)) continue;
        const Box box = int(i) == open && !folding ? card : Drawn(i);
        POINT at{};
        ClientToScreen(surface->Handle(), &at);
        const float scale = surface->Scale();
        rect = RECT{at.x + LONG((box.x - host.x) * scale), at.y + LONG((box.y - host.y) * scale),
                    at.x + LONG((box.x - host.x + box.w) * scale), at.y + LONG((box.y - host.y + box.h) * scale)};
        return IsWindowVisible(surface->Handle());
    }
    return false;
}

void ActivityChips::ApplyRowOrder(float& dx, auto& motion) {
    // Side by side: the chip follows the pointer along the row; passing a neighbour's middle (a chip's, or,
    // c19, the media capsule's place) swaps them in the order.
    float wideHeld = motion.w > 1 ? motion.w : chips[size_t(held)].w;
    float lowest = std::min(chips[0].x, mediaSlotX >= 0 ? mediaSlotX : chips[0].x) - 12;
    float highest = chips.back().x + 12;
    // the pressed point stays under the pointer, also while the chip changes shape.
    float grab = heldGrab * wideHeld / heldWidth;
    heldPointer = std::clamp(heldFrom + dx, lowest, highest) + heldGrab;
    motion.x = heldPointer - grab;
    motion.speed = 0;
    // by where it is held (it changes shape as it goes), well past the neighbour's middle.
    float middle = heldPointer;
    std::wstring mine = Identity(items[size_t(held)]);
    auto here = std::find(rowTokens.begin(), rowTokens.end(), mine);
    if (here != rowTokens.end()) {
        size_t at = size_t(here - rowTokens.begin());
        auto centreOf = [&](const std::wstring& token) {
            if (token == L"M") return mediaSlotX + (mediaRound ? kRound : place().mediaWidth) / 2;
            for (size_t i = 0; i < items.size(); ++i)
                if (Identity(items[i]) == token) return chips[i].x + chips[i].w / 2;
            return -1.f;
        };
        std::wstring other;
        bool lastIsTurns = overflowAt >= 0;
        if (at > 0 && middle < centreOf(rowTokens[at - 1]) - 6) other = rowTokens[at - 1];
        if (at + 1 < rowTokens.size() - (lastIsTurns ? 1 : 0) && middle > centreOf(rowTokens[at + 1]) + 6) other = rowTokens[at + 1];
        if (!other.empty()) {
            auto a = std::find(order.begin(), order.end(), mine), b = std::find(order.begin(), order.end(), other);
            if (a != order.end() && b != order.end()) std::iter_swap(a, b);
            Layout();
            for (size_t i = 0; i < items.size(); ++i)
                if (Identity(items[i]) == mine) held = int(i);
        }
    }
}

bool ActivityChips::TrackHeldDrag(POINT& placement, float& dx) {
    float dy = (placement.y - heldStart.y) / heldScale;
    if (stack || held == overflowAt) {
        // one bar (and, c16, the last place taking turns) switches by dragging horizontally or vertically.
        pullIndex = held;
        if (!heldDragged && std::hypot(dx, dy) < 6) return true;
        if (!heldDragged) {
            pullHorizontal = std::fabs(dx) > std::fabs(dy);
            heldDragged = true;
            pressed = 0;
        }
        if (pullHorizontal) {
            heldPull = dx;
            pullX = (dx < 0 ? -1.f : 1.f) * 28.f * (1.f - std::exp(-std::fabs(dx) / 48.f));
            pullY = 0;
        } else {
            heldPull = dy;
            pullY = (dy < 0 ? -1.f : 1.f) * 18.f * (1.f - std::exp(-std::fabs(dy) / 40.f));
            pullX = 0;
        }
        pullXSpeed = pullYSpeed = 0;
        PlaceWindow();
        Paint();
        return true;
    }
    if (!heldDragged && std::fabs(dx) < 6) return true;
    heldDragged = true;
    pressed = 0;
    Motion& motion = motions[Identity(items[size_t(held)])];
    if (reordering) {
        ApplyRowOrder(dx, motion);
    } else {
        // Otherwise it gives a little, ever more stiffly (30 DIPs at most).
        heldPull = dx;
        motion.x = chips[size_t(held)].x + (dx < 0 ? -1.f : 1.f) * 30.f * (1.f - std::exp(-std::fabs(dx) / 55.f));
        motion.speed = 0;
    }
    return false;
}

void ActivityChips::SelectChip(int& id) {
    const int chipIndex = id - kChip;
    // a sign-in code opens into its card (Oriel's: the digits in boxes and a copy key) instead of copying at once.
    if (chipIndex >= 0 && size_t(chipIndex) < items.size() && activity::DirectPress(items[size_t(chipIndex)].kind) &&
        items[size_t(chipIndex)].kind != activity::Kind::LoginCode) {
        const auto item = items[size_t(chipIndex)];
        if (probeOpen) probeOpen(item);
        else activity::OpenItem(item);
        // the helper's notice is used up; a Prism record stays: it goes by itself when that device stops
        // playing, and hiding it would also hide the next time the same song plays there.
        if (item.kind == activity::Kind::InternetHelper) activity::DismissItem(item);
    } else if (chipIndex == open && !folding) {
        Fold();
    } else {
        Open(chipIndex);
    }
}

bool ActivityChips::FinishHeldPull() {
    bool dragged = heldDragged;
    int was = held;
    held = -1;
    heldDragged = false;
    if (GetCapture() == surface->Handle()) ReleaseCapture();
    if (dragged) {
        pressed = 0;
        if (reordering) SaveOrder();
        int direction = reordering ? 0 : heldPull > 60 ? 1 : heldPull < -60 ? -1 : 0;
        if (stack || was == overflowAt) direction = heldPull < -24 ? 1 : heldPull > 24 ? -1 : 0;  // up or left: next
        if (direction && (stack || was == overflowAt)) Switch(direction, pullHorizontal);
        Animate();
        return true;
    }
    return false;
}

void ActivityChips::UpdateHeldPosition(LPARAM& lParam, float& scale, float& x) {
    held = pressed - kChip;
    heldStart = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ClientToScreen(surface->Handle(), &heldStart);
    heldScale = scale;
    heldFrom = Drawn(size_t(held)).x;
    heldWidth = std::max(1.f, Drawn(size_t(held)).w);
    heldGrab = std::clamp(x - (heldFrom - host.x), 0.f, heldWidth);
    heldPointer = heldFrom + heldGrab;
    heldPull = 0;
    heldDragged = false;
    orderAtPress = order;
    reordering = !stack && (items.size() > 1 || mediaSlotX >= 0) && held != overflowAt;
}

void ActivityChips::OpenChipSource() {
    const auto item = items[heldIndex];
    longPressed = true;
    CancelHold();
    Fold();
    if (probeOpen) probeOpen(item);
    else activity::OpenItem(item);
}

void ActivityChips::DispatchLiveAction(int& id) {
    custom::RunLive(id == kMute ? custom::LiveAction::DiscordMute : id == kDeafen ? custom::LiveAction::DiscordDeafen
                    : id == kLeave ? custom::LiveAction::DiscordLeave : id == kMic ? custom::LiveAction::Microphone
                                                                       : custom::LiveAction::Camera);
    if (id == kLeave) Fold();
    else SetTimer(surface->Handle(), kKeyState, 400, nullptr);  // the key's state is read again shortly
}

void ActivityChips::ActivateOpenItem(int& id) {
    if (id >= kChip) {
        SelectChip(id);
    }
    else if (id == kMore) ShowList();
    else if (open >= 0 && (id == kToggle || id == kReset || id == kLap)) {
        const auto item = items[open];
        const auto action = id == kToggle ? activity::Control::Toggle : id == kReset ? activity::Control::Reset : activity::Control::Lap;
        if (probeControl) probeControl(item, action);
        else activity::ControlItem(item, action);
    } else if (open >= 0 && id == kOpen) {
        const auto item = items[open];
        Fold();
        if (probeOpen) probeOpen(item);
        else activity::OpenItem(item);
    } else if (open >= 0 && id == kClose) {
        const auto item = items[open];
        Fold();
        activity::DismissItem(item);
    } else if (open >= 0 && (id == kMute || id == kDeafen || id == kLeave || id == kMic || id == kCam) && size_t(open) < items.size() &&
               items[size_t(open)].key.rfind(L"dummy|", 0) == 0) {
        // a test item's keys do nothing (no keys to Discord, no microphone switched).
        if (id == kLeave) Fold();
    } else if (open >= 0 && (id == kMute || id == kDeafen || id == kLeave || id == kMic || id == kCam)) {
        DispatchLiveAction(id);
    } else if (id == kCopy) {
        CopyCode();
    } else if (open >= 0 && id == kKeep) {
        bool dummy = size_t(open) < items.size() && items[size_t(open)].key.rfind(L"dummy|", 0) == 0;
        if (!dummy) custom::KeepLive(openKind, !custom::LiveKept(openKind));
    } else if (open >= 0 && id == kStop) {
        Fold();
        activity::StopRecording();
    } else if (id == kCard) {
        Fold();
    }
}

void ActivityChips::ReleasePressedChip(int& id, int& was) {
    CancelHold();
    pressed = 0;
    if (id && id == was) {
        ActivateOpenItem(id);
    }
    if (shown) Paint();
}

std::optional<bool> ActivityChips::HandleChipPress(UINT& message, LPARAM& lParam, LRESULT& result, float& scale, float& x,
    auto& hit) {
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_LBUTTONDOWN:
        style::UsePanelMonitor(monitor ? monitor() : style::DockMonitor());
        pressed = hit();
        longPressed = false;
        heldAt = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        heldIndex = pressed >= kChip ? pressed - kChip : pressed == kCard ? open : -1;
        if (heldIndex >= 0) {
            SetCapture(surface->Handle());
            SetTimer(surface->Handle(), kHold, 550, nullptr);
        }
        if (pressed >= kChip && open < 0 && !style::DockVertical()) {
            UpdateHeldPosition(lParam, scale, x);
        }
        if (shown) Paint();
        return true;
    }
    return std::nullopt;
}

std::optional<bool> ActivityChips::HandleChipMove(UINT& message, WPARAM& wParam, LPARAM& lParam, float& scale) {
    switch (message) {
    case WM_MOUSEMOVE: {
        if (heldIndex >= 0 && (std::abs(GET_X_LPARAM(lParam) - heldAt.x) > 8 * scale || std::abs(GET_Y_LPARAM(lParam) - heldAt.y) > 8 * scale)) CancelHold();
        if (held < 0 || held >= int(chips.size())) return true;
        POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ClientToScreen(surface->Handle(), &at);
        float dx = (at.x - heldStart.x) / heldScale;
        if (TrackHeldDrag(at, dx)) return true;
        PlaceWindow();
        Paint();
        Animate();
        return true;
    }
    case WM_MOUSEWHEEL:
        if (open < 0 && (stack || overflowCount > 1)) Switch(GET_WHEEL_DELTA_WPARAM(wParam) < 0 ? 1 : -1);
        return true;
    case WM_CANCELMODE:
        CancelHold();
        if (held >= 0 && heldDragged && reordering && !orderAtPress.empty()) {
            order = orderAtPress;
            Layout();
        }
        held = -1;
        heldDragged = false;
        pressed = 0;
        Animate();
        return true;
    }
    return std::nullopt;
}

std::optional<bool> ActivityChips::HandleChipRelease(UINT& message, LPARAM& lParam, auto& hit) {
    switch (message) {
    case WM_LBUTTONUP: {
        const int released = pressed;
        const bool heldLong = longPressed;
        if (held >= 0) {
            if (FinishHeldPull()) return true;
        }
        int id = hit(), was = heldLong ? 0 : released;
        ReleasePressedChip(id, was);
        return true;
    }
    case WM_CAPTURECHANGED:
        if (reinterpret_cast<HWND>(lParam) == surface->Handle()) return false;
        if (held >= 0 && heldDragged && reordering && !orderAtPress.empty()) {
            order = orderAtPress;
            Layout();
        }
        held = -1;
        heldDragged = false;
        CancelHold();
        pressed = 0;
        return false;
    case WM_RBUTTONUP: {
        Fold();
        ShowList();
        return true;
    }
    }
    return std::nullopt;
}

std::optional<bool> ActivityChips::HandleChipTimer(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_TIMER:
        if (wParam == kCopyFold) {
            KillTimer(surface->Handle(), kCopyFold);
            if (open >= 0) Fold();
            return true;
        }
        if (wParam == kHold && heldIndex >= 0 && heldIndex < int(items.size())) {
            OpenChipSource();
        }
        if (wParam == kClock) Tick();
        // The expansion spring already paints every frame. Once settled the
        // open loading bar still needs frames between 500 ms activity ticks.
        if (shown && wParam == kCardFrames && otb_display_on() && !FrameClock::Instance().Running(this) && !FrameClock::Instance().Running(&growTime)) Paint();
        if (wParam == kKeyState) {
            KillTimer(surface->Handle(), kKeyState);
            if (shown) Paint();
        }
        if (wParam == kPeekTimer) {
            KillTimer(surface->Handle(), kPeekTimer);
            peekOut = false;
            Layout();
            Animate();
        }
        return true;
    case kMediaMoved:
        if (mediaMoved && !mediaDragging) mediaMoved();
        return true;
    }
    return std::nullopt;
}

int ActivityChips::HitChip(float& x, float& y) {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return 0;
}

bool ActivityChips::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface->Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    auto hit = [&] { return HitChip(x, y); };
    if (auto handled = HandleChipPress(message, l, result, scale, x, hit)) return *handled;
    if (auto handled = HandleChipMove(message, w, l, scale)) return *handled;
    if (auto handled = HandleChipRelease(message, l, hit)) return *handled;
    if (auto handled = HandleChipTimer(message, w)) return *handled;
    switch (message) {
    case kHideNow:
        if (chips.empty() && leaving.empty() && shown) {
            FrameClock::Instance().Stop(this);
            animating = false;
            surface->Hide();
            shown = false;
        }
        return true;
    case kPeekDone:
        if (!peek.empty() && !peekOut) {
            peek.clear();
            Refresh();
        }
        return true;
    case activity::kChangedMessage:
        if (changed) changed();
        else Refresh();
        return true;
    case kOutside:
        Fold();
        return true;
    case WM_DISPLAYCHANGE:
        host = Box{};
        Refresh();
        return false;
    default:
        return false;
    }
}

LRESULT CALLBACK ActivityChips::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && !hooked->fixedProbe && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        // The window's input region is the card and the chips.
        if (WindowFromPoint(data->pt) != hooked->surface->Handle()) PostMessageW(hooked->surface->Handle(), kOutside, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
