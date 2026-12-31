#include "launcher/NoticePanel.h"

#include "core/RustFeatures.h"
#include "ui/Loc.h"
#include "ui/FluidLook.h"

#include <windowsx.h>

#include <algorithm>
#include <map>

#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/Icons.h"
#include "system/NotificationActivation.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "ui/GlassMenu.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/ArtworkPalette.h"
#include "ui/Material.h"
#include "ui/TouchInput.h"
#include "custom/Look.h"
#include "custom/SeenStore.h"
#include "custom/LiveSources.h"
#include <propkey.h>
#include <shellapi.h>
#include <shobjidl.h>

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;
using namespace notice_card;

namespace {

constexpr float kWidth = 394, kHeight = 584, kRadius = 30;
constexpr float kLeft = 20, kTop = 22, kRight = 20, kBottom = 16;
constexpr UINT_PTR kClockTimer = 101;

}  // namespace

NoticePanel::NoticePanel() : LauncherPanel(L"One TaskBar · notifications", kRadius, Style::Rise) {}

NoticePanel::~NoticePanel() {
    FrameClock::Instance().Stop(&reshaping);
    FrameClock::Instance().Stop(&swipe);
    if (frontHook) UnhookWinEvent(frontHook);
    if (watching == this) watching = nullptr;
}

void NoticePanel::Reshape(const std::wstring& key) {
    auto before = shownHeights.find(key);
    if (before == shownHeights.end()) return;
    Reshaping& motion = reshaping[key];
    motion.from = before->second;
    motion.t = Tween{};
    motion.t.value = 0;
    motion.t.Start(1, .28, 1);
    FrameClock::Instance().Run(&reshaping, [this](double seconds) {
        bool moving = false;
        for (auto& [name, item] : reshaping) {
            item.t.Step(seconds * style::Pace());
            moving = moving || item.t.Moving();
        }
        if (surface.Visible()) Render();
        return moving && surface.Visible();
    });
}

// Motion.Morph: SwiftEase with the 9.5 interface, else the smooth spring.
float NoticePanel::ShownHeight(const std::wstring& key, float target, float* fade) const {
    if (fade) *fade = 1;
    auto motion = reshaping.find(key);
    if (motion == reshaping.end() || !motion->second.t.Moving()) return target;
    const Tween& t = motion->second.t;
    double progress = t.elapsed / t.duration;
    double eased = style::Glass95() && !style::FluidMotion() ? SwiftPosition(progress) : SpringPosition(progress, 1);
    if (fade) *fade = .65f + .35f * float(SpringPosition(std::min(1.0, t.elapsed / .21), 1));
    return motion->second.from + (target - motion->second.from) * float(eased);
}

void NoticePanel::ProbeGroup(const std::wstring& key) {
    Reshape(key);
    if (!expanded.erase(key)) expanded.insert(key);
    Render();
}

void NoticePanel::Start() {
    HWND window = surface.Handle();
    if (!feed) feed.reset(new NotificationFeed(window));
    if (!disturb) disturb.reset(new DoNotDisturb(window));
    if (!session) session.reset(new MediaSession(window));
    if (!audio) audio.reset(new AudioWatcher(window));
    feed->Refresh();
}

void NoticePanel::ProbeSample(bool unfold, int extra) {
    probe = true;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    INT64 ticks = (INT64(now.dwHighDateTime) << 32) | now.dwLowDateTime, minute = 600000000LL;
    auto entry = [&](UINT32 id, const wchar_t* app, const wchar_t* title, int age) {
        NotificationFeed::Item item;
        item.id = id;
        item.appId = app;
        item.app = std::wstring(app) == L"browser" ? L"브라우저" : L"One TaskBar";
        item.title = title;
        item.body = L"같은 앱의 알림을 펼쳐 확인할 수 있습니다.";
        item.created = ticks - age * minute;
        return item;
    };
    notices = NotificationFeed::State();
    notices.access = NotificationFeed::Access::Allowed;
    expanded.clear();
    if (unfold) expanded.insert(L"id:browser");
    media = MediaCard::Sample();
    notices.items = {entry(3, L"browser", L"새 글을 확인해 보세요.", 0), entry(4, L"one", L"업데이트를 적용했습니다.", 1),
                     entry(2, L"browser", L"새로운 답글이 있습니다.", 2), entry(1, L"browser", L"댓글이 달렸습니다.", 4)};
    notices.items[1].body = L"설치가 끝나면 앱을 다시 시작해 주세요. 변경 내용은 설정의 정보 화면에서 확인할 수 있으며, 이전 설정과 고정한 앱은 그대로 유지됩니다. 문제가 있으면 알려 주세요.";
    for (int i = 0; i < extra; ++i)
        notices.items.push_back(entry(10 + i, (L"extra" + std::to_wstring(i)).c_str(), (L"extra " + std::to_wstring(i + 1)).c_str(), 5 + i));
    full.clear();
}

void NoticePanel::Load() {
    Start();
    if (!probe) notices = feed->Read();
    quiet = disturb->Read();
    if (!probe) media = session->Read();
    player.Reset();
    player.Update(surface.Handle(), true, media);
    disturb->Refresh();
    feed->Refresh();
    scroll = 0;
    swipe = Swipe{};
    reshaping.clear();
    shownHeights.clear();
    if (!probe) {
        expanded.clear();
        full.clear();
    }
    SetTimer(surface.Handle(), kClockTimer, 1000 - GetTickCount() % 1000 + 10, nullptr);
}

D2D1_SIZE_F NoticePanel::Preferred() {
    HMONITOR monitor = style::DockMonitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float sh = (info.rcMonitor.bottom - info.rcMonitor.top) / surface.Scale();
    return D2D1::SizeF(kWidth, std::min(kHeight, std::max(320.f, sh - 100)));
}

int NoticePanel::Unseen() {
    if (!seenLoaded) {
        seenLoaded = true;
        for (const auto& line : custom::LoadLines(L"notice-seen.txt")) seenIds.insert(UINT32(wcstoul(line.c_str(), nullptr, 10)));
    }
    if (notices.access != NotificationFeed::Access::Allowed) return 0;
    // Forget the ones Windows no longer has.
    std::set<UINT32> present;
    for (const auto& item : notices.items) present.insert(item.id);
    size_t before = seenIds.size();
    for (auto it = seenIds.begin(); it != seenIds.end();) it = present.count(*it) ? std::next(it) : seenIds.erase(it);
    if (seenIds.size() != before) SaveSeen();
    int unseen = 0;
    for (const auto& item : notices.items) unseen += !seenIds.count(item.id);
    return unseen;
}

void NoticePanel::SeeAll() {
    Unseen();
    size_t before = seenIds.size();
    for (const auto& item : notices.items) seenIds.insert(item.id);
    if (seenIds.size() != before) SaveSeen();
}

void NoticePanel::SeeApp(HWND window) {
    // The app in front: its app id (the window's own, else its program's file name), matched with the senders'.
    std::wstring id, program;
    Com<IPropertyStore> store;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.Put()))) && store) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal) id = value.pwszVal;
        PropVariantClear(&value);
    }
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
        wchar_t image[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(handle, 0, image, &size)) {
            const wchar_t* leaf = wcsrchr(image, L'\\');
            program = leaf ? leaf + 1 : image;
        }
        CloseHandle(handle);
    }
    auto lower = [](std::wstring text) {
        for (auto& c : text) c = wchar_t(towlower(c));
        return text;
    };
    std::wstring idLow = lower(id), programLow = lower(program);
    if (programLow.size() > 4) programLow.resize(programLow.size() - 4);  // without ".exe"
    size_t before = seenIds.size();
    for (const auto& item : notices.items) {
        std::wstring sender = lower(item.appId);
        bool same = (!idLow.empty() && sender == idLow) || (!programLow.empty() && programLow.size() >= 3 && sender.find(programLow) != std::wstring::npos);
        if (same) seenIds.insert(item.id);
    }
    if (seenIds.size() == before) return;
    SaveSeen();
    lastCount = Unseen();
    if (countChanged) countChanged(surface.Visible() ? 0 : lastCount);
}

void NoticePanel::SaveSeen() {
    std::vector<std::wstring> lines;
    for (UINT32 id : seenIds) lines.push_back(std::to_wstring(id));
    custom::SaveLines(L"notice-seen.txt", lines);
}

void CALLBACK NoticePanel::FrontChanged(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD) {
    if (watching && window) watching->SeeApp(window);
}

D2D1_POINT_2F NoticePanel::Position(float w, float h, float sw, float sh, const D2D1_RECT_F&) {
    // DockGeometry.Popup, as quick settings.
    float x = sw - w - 12, y = sh - h - (style::DockVertical() ? 0.f : style::DockReserved()) - 8;
    return D2D1::Point2F(std::max(12.f, std::min(sw - w - 12, x)), std::max(12.f, std::min(sh - h - 12, y)));
}

std::vector<NoticePanel::Group> NoticePanel::Groups() const { return notice_card::Groups(notices.items); }

ID2D1Bitmap* NoticePanel::Logo(ID2D1DeviceContext* context, const NotificationFeed::Item& item, bool own) {
    // `own`: this one notification, which shows the picture it brought in the logo's place; a group shows its app.
    const Com<IWICBitmapSource>& face = own ? item.Face() : item.logo;
    // Windows' logo for the sender; without one (desktop apps) the installed app's icon, as C# NotificationService does.
    if (!face) return item.appId.empty() ? nullptr : Icons::Get(context, L"shell:AppsFolder\\" + item.appId, int(42 * surface.Scale() + .5f));
    if (logoContext != context) {
        logos.clear();
        logoContext = context;
    }
    auto found = logos.find(face.Get());
    if (found != logos.end()) return found->second.Get();
    Com<ID2D1Bitmap> bitmap;
    context->CreateBitmapFromWicBitmap(face.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(bitmap.Put()));
    ID2D1Bitmap* raw = bitmap.Get();
    logos[face.Get()] = bitmap;
    return raw;
}

ID2D1Bitmap* NoticePanel::Hero(ID2D1DeviceContext* context, const NotificationFeed::Item& item) {
    if (!item.artwork) return nullptr;
    if (logoContext != context) {
        logos.clear();
        logoContext = context;
    }
    auto found = logos.find(item.artwork.Get());
    if (found != logos.end()) return found->second.Get();
    Com<ID2D1Bitmap> bitmap;
    context->CreateBitmapFromWicBitmap(item.artwork.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(bitmap.Put()));
    ID2D1Bitmap* raw = bitmap.Get();
    logos[item.artwork.Get()] = bitmap;
    return raw;
}

float NoticePanel::DrawCapsule(ID2D1DeviceContext* context, const Group& group, int index, float top, bool draw) {
    // NotificationStackView.Capsule (non-Dex): padding 16 17 (17 or 39) 17, at least 80 high; the icon (42) in a 53
    // column, the title (14 semibold) with the time (10) at its right, two lines of body (12), the group's count (18)
    // at the right. The card is a pill (radius up to 64).
    const auto& item = notices.items[group.items.front()];
    bool grouped = group.items.size() > 1;
    float left = kLeft, right = width - kRight;
    if (!grouped && full.count(item.id)) {
        float height = EntryHeight(context, item, false);
        if (!draw) return 4 + height + 7;
        D2D1_RECT_F card = D2D1::RectF(left, top + 4, right, top + 4 + height);
        hits.emplace_back(card, kGroups + index);
        Swiped(context, kGroups + index, card, [&] {
            Press(context, kGroups + index, card, [&] {
                PaintCard(context, card, 28, CardFace());
                DrawEntry(context, item, card, false);
            });
            DrawMore(context, group.items.front(), D2D1::RectF(right - 34, card.bottom - 32, right - 7, card.bottom - 5));
        });
        return 4 + height + 7;
    }
    ID2D1Bitmap* logo=Logo(context,item,!grouped);
    const Capsule capsule(item,group.items.size(),left,right,top,logo!=nullptr);
    if(!draw)return capsule.rowHeight;
    hits.emplace_back(capsule.box,kGroups+index);
    ArriveCard(context,capsule.box,std::min(40.f,capsule.height/2),index,[&]{
        Swiped(context,kGroups+index,capsule.box,[&]{
            Press(context,kGroups+index,capsule.box,[&]{notice_card::Draw(context,item,group.items.size(),capsule,logo);});
            if(capsule.disclosure)DrawMore(context,group.items.front(),capsule.more);
        });
    });
    return capsule.rowHeight;
}

void NoticePanel::ArriveCard(ID2D1DeviceContext* context, const D2D1_RECT_F& card, float radius, int index, const std::function<void()>& body) {
    if (Reference95()) {
        RevealRow(context, index + 2, body);
        return;
    }
    if (!style::Fluid()) {
        body();
        return;
    }
    // A card is one element: what is inside it (its keys too) comes with it.
    Element(context, Turn(card) + .002f * float(index), card, radius, body, false);
}

float NoticePanel::EntryHeight(ID2D1DeviceContext* context, const NotificationFeed::Item& item, bool grouped) {
    const bool whole=full.count(item.id)>0;
    return notice_card::Entry(item,{kLeft,0,width-kRight,0},Logo(context,item,true)!=nullptr,grouped,whole,
        whole?notice_card::ArtworkHeight(item,width-kLeft-kRight-26):0).height;
}

void NoticePanel::DrawEntry(ID2D1DeviceContext* context,const NotificationFeed::Item& item,const D2D1_RECT_F& row,bool grouped) {
    auto* logo=Logo(context,item,true);
    const bool whole=full.count(item.id)>0;
    const notice_card::Entry entry(item,row,logo!=nullptr,grouped,whole,
        whole?notice_card::ArtworkHeight(item,row.right-row.left-26):0);
    notice_card::DrawEntry(context,item,entry,grouped,logo,whole?Hero(context,item):nullptr);
}

void NoticePanel::DrawMore(ID2D1DeviceContext* context, int item, const D2D1_RECT_F& box) {
    bool whole = full.count(notices.items[item].id) > 0;
    Press(context, kMore + item, box, [&] {
        D2D1_POINT_2F at = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
        D2D1_MATRIX_3X2_F before;
        context->GetTransform(&before);
        context->SetTransform(D2D1::Matrix3x2F::Rotation(whole ? -90.f : 90.f, at) * before);
        glyphs::Draw(context, "chevron", CardMuted(), at, 13);
        context->SetTransform(before);
    });
}

float NoticePanel::DrawExpanded(ID2D1DeviceContext* context, const Group& group, int index, float top, bool draw) {
    // An unfolded group: "App  ·  N개" with a chevron (11, 28 high, 13 in), then a card per item: the time (10), the
    // title (14 semibold, up to 44 high) and the body (12, up to 90 high), the icon (32) in a 40 column; radius 28.
    const auto& first = notices.items[group.items.front()];
    float left = kLeft, right = width - kRight;
    std::vector<float> heights;
    float total = 8 + 28;
    for (int itemIndex : group.items) {
        float h = EntryHeight(context, notices.items[itemIndex], true);
        heights.push_back(h);
        total += h;
    }
    if (!draw) return 4 + total + 7;
    D2D1_RECT_F card = D2D1::RectF(left, top + 4, right, top + 4 + total);
    PaintCard(context, card, 28, CardFace());
    const auto header=D2D1::RectF(left+13,card.top+8,right-38,card.top+36);
    Press(context,kHeaders+index,header,[&]{notice_card::DrawGroupHeading(context,first,group.items.size(),header);});
    float y = card.top + 36;
    for (size_t i = 0; i < group.items.size(); ++i) {
        const auto& item = notices.items[group.items[i]];
        D2D1_RECT_F row = D2D1::RectF(left, y, right, y + heights[i]);
        int id = kItems + group.items[i];
        hits.emplace_back(row, id);
        Swiped(context, id, row, [&] { Press(context, id, row, [&] { DrawEntry(context, item, row, true); }); });
        float w = std::max(1.f, right - 38 - (left + 13 + (Logo(context, item, true) ? 40.f : 0.f)));
        if (full.count(item.id) || TextHeight(item.title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, w, 2000) > 44 ||
            (!item.body.empty() && TextHeight(item.body, 12, DWRITE_FONT_WEIGHT_NORMAL, w, 2000) > 90) || item.artwork)
            DrawMore(context, group.items[i], D2D1::RectF(right - 34, row.bottom - 32, right - 7, row.bottom - 5));
        y += heights[i];
    }
    return 4 + total + 7;
}

void NoticePanel::DrawNoticeTime(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& left,
    float& right) {
    // The header (79 with 13 under it, 5 / 3 in): the time and the date, centred together; do not disturb (42) at the right.
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[32];
    swprintf(time, 32, L"%d:%02d:%02d", now.wHour, now.wMinute, now.wSecond);
    const std::wstring date = loc::Date(now, L"M월 d일 dddd");
    float headerTop = kTop, headerHeight = 79 - 13;
    float clockHeight = TextHeight(time, 28, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60), dateHeight = TextHeight(date, 12, DWRITE_FONT_WEIGHT_NORMAL, 300, 40);
    float blockTop = headerTop + (headerHeight - clockHeight - dateHeight) / 2;
    // The time and date are one key: the calendar (NotificationWindow "달력 열기").
    float clockWidth = std::max(TextWidth(time, 28, DWRITE_FONT_WEIGHT_SEMI_BOLD), TextWidth(date, 12, DWRITE_FONT_WEIGHT_NORMAL)) + 2;
    D2D1_RECT_F clockKey = D2D1::RectF(left + 5, blockTop, left + 5 + clockWidth, blockTop + clockHeight + dateHeight);
    Press(context, kClock, clockKey, [&] {
    Label(context, time, 28, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 5, blockTop, right - 50, blockTop + clockHeight), ink, false, true);
    Label(context, date, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 5, blockTop + clockHeight, right - 50, blockTop + clockHeight + dateHeight), soft, false, true);
    });
    float dx = right - 3 - 21, dy = headerTop + headerHeight / 2;
    D2D1_RECT_F dnd = D2D1::RectF(dx - 21, dy - 21, dx + 21, dy + 21);
    Press(context, kDisturb, dnd, [&] {
        if (quiet.enabled) {
            Com<ID2D1SolidColorBrush> white;
            context->CreateSolidColorBrush(material::OnFace(), white.Put());
            context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dx, dy), 21, 21), white.Get());
        } else {
            material::Film(context, dnd, 21);
        }
        glyphs::Draw(context, "dnd", quiet.enabled ? material::OnInk() : ink, D2D1::Point2F(dx, dy), 20);
    }, 21);
}

void NoticePanel::DrawNoticeGroups(ID2D1DeviceContext*& context, float& listTop, auto& groups,
    const D2D1_RECT_F& scrolledView) {
    float y = listTop - scroll;
    for (size_t i = 0; i < groups.size(); ++i) {
        bool open = expanded.count(groups[i].key) && groups[i].items.size() > 1;
        float h = open ? DrawExpanded(context, groups[i], int(i), y, false) : DrawCapsule(context, groups[i], int(i), y, false);
        float fade = 1, shown = ShownHeight(groups[i].key, h, &fade);
        bool morphing = shown != h || fade < 1;
        // Against the whole view: scrolled cards also pass through the media card's place.
        if (y + shown >= scrolledView.top && y <= scrolledView.bottom) {
            if (morphing)
                context->PushLayer(D2D1::LayerParameters1(D2D1::RectF(0, y, width, y + shown), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), fade),
                                   nullptr);
            if (open) DrawExpanded(context, groups[i], int(i), y, true);
            else DrawCapsule(context, groups[i], int(i), y, true);
            if (morphing) context->PopLayer();
        }
        shownHeights[groups[i].key] = shown;
        y += shown;
    }
}

void NoticePanel::DrawNoticeTone(ID2D1DeviceContext*& context, D2D1_RECT_F& box) {
    // The player is one element: the ring makes the card and never visits the keys inside it.
    Element(context, Turn(box), box, 28, [&] {
    // MediaPlayerView.MediaBackground: the cover under its tone (drawn by the card), else the neutral tone.
    if (!media.cover) {
        Com<ID2D1SolidColorBrush> tone;
        D2D1_COLOR_F neutral = ArtworkPalette::Neutral().background;
        neutral.a = 220 / 255.f;
        context->CreateSolidColorBrush(neutral, tone.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 28, 28), tone.Get());
    }
    MediaCard::Hooks hooks;
    hooks.press = [&](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) { Press(context, id, rect, body); };
    hooks.spot = [&](int id, const D2D1_RECT_F& rect) { Spot(id, rect); };
    if (viewer.Whole(box)) hooks.over = Unveiled(box);
    player.Draw(context, box, 28, media, audio ? audio->DeviceName() : L"", surface.Scale(), hooks);
    }, false);
}

void NoticePanel::DrawWindowsList(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& left,
    float& right, bool& allowed, float& listTop, float& listBottom, auto& groups, float& mediaSpace) {
    const size_t scrolled = SpotCount();
    const D2D1_RECT_F scrolledView = D2D1::RectF(0, listTop, width, listBottom);
    viewer.Begin(context, scrolledView, scroll, listHeight);
    if (media.active) {
        D2D1_RECT_F box = D2D1::RectF(left, listTop - scroll, right, listTop - scroll + 130);
        DrawNoticeTone(context, box);
    }
    listTop += mediaSpace;
    if (groups.empty()) {
        // The empty state: "알림이 없습니다." or "Windows 알림 연결" (15 semibold) with why (12), 32 under the row.
        std::wstring message = allowed ? L"알림이 없습니다." : L"Windows 알림 연결";
        std::wstring why = notices.access == NotificationFeed::Access::Unavailable ? L"Windows 알림이 아직 연결되지 않았습니다. 아래 버튼으로 연결하세요."
                           : notices.access == NotificationFeed::Access::Denied ? L"Windows 설정에서 알림 접근이 꺼져 있습니다."
                           : allowed                                            ? L""
                                                                                : L"알림을 읽으려면 Windows의 허용이 필요합니다.";
        float y = listTop - scroll + 4 + 32;
        float messageHeight = TextHeight(message, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, right - left - 40, 60);
        Label(context, message, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(left + 20, y, right - 20, y + messageHeight), ink, false, true);
        if (!why.empty())
            Label(context, why, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left + 20, y + messageHeight + 9, right - 20, y + messageHeight + 9 + 60), soft, true, true);
    } else {
        DrawNoticeGroups(context, listTop, groups, scrolledView);
    }
    viewer.End(context);
    ClipSpots(scrolled, scrolledView);
}

void NoticePanel::DrawQuickAccess(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right,
    bool& allowed, float& bottom, D2D1_RECT_F& quick) {
    if (!allowed) {
        D2D1_RECT_F access = D2D1::RectF(left, bottom - 40, right, bottom);
        Press(context, kAccess, access, [&] {
            material::Card(context, access, 20);
            Label(context, L"Windows 알림 연결", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, access, ink, false);
        }, 20);
        bottom -= 48;
    }
    quick = D2D1::RectF(left, bottom - 36, right, bottom);
    quickBox = quick;
    Press(context, kQuick, quick, [&] {
        material::Card(context, quick, 18);
        Label(context, L"빠른 설정  ›", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, quick, ink, false);
    }, 18);
}

void NoticePanel::DrawNoticeCount(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, int& count,
    float& rowTop) {
    std::wstring countText = count > 0 ? L"알림  " + std::to_wstring(count) : L"알림";
    Label(context, countText, 17, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 6, rowTop, right - 120, rowTop + 39), ink, false);
    std::wstring clearText = L"모두 지우기";
    float clearWidth = TextWidth(clearText, 13, DWRITE_FONT_WEIGHT_NORMAL) + 24 + 1.3f;
    D2D1_RECT_F clear = D2D1::RectF(right - 3 - clearWidth, rowTop, right - 3, rowTop + 39);
    Press(context, kClear, clear, [&] {
        float alpha = count > 0 ? 1 : .4f;
        material::Card(context, clear, 19.5f, alpha);
        Label(context, clearText, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, clear, material::Text(alpha), false);
    }, 19.5f);
}

void NoticePanel::Content(ID2D1DeviceContext* context) {
    hits.clear();
    D2D1_COLOR_F ink = material::Text(), soft = material::Muted();
    float left = kLeft, right = width - kRight;
    DrawNoticeTime(context, ink, soft, left, right);

    // "알림  N" (17 semibold) and "모두 지우기" (11, padding 12 7) on a 39 row, 6 / 3 in, 7 above the list.
    bool allowed = notices.access == NotificationFeed::Access::Allowed;
    int count = allowed ? int(notices.items.size()) : 0;
    float rowTop = kTop + 79;
    // Motion.Reveal on the list's DockPanel: its label row, then the bottom keys, then the list.
    RevealRow(context, 0, [&] {
        DrawNoticeCount(context, ink, left, right, count, rowTop);
    });

    // The bottom keys: "Windows 알림 연결" (40) at the very bottom while access is missing, "빠른 설정  ›" (36) above.
    float bottom = height - kBottom;
    D2D1_RECT_F quick{};
    RevealRow(context, 1, [&] {
        DrawQuickAccess(context, ink, left, right, allowed, bottom, quick);
    });

    // The list, scrolled between the row and the bottom keys.
    float listTop = rowTop + 39 + 7, listBottom = quick.top - 8;
    viewHeight = listBottom - listTop;
    auto groups = allowed ? Groups() : std::vector<Group>{};
    float total = 0;
    for (size_t i = 0; i < groups.size(); ++i)
        total += ShownHeight(groups[i].key, expanded.count(groups[i].key) && groups[i].items.size() > 1 ? DrawExpanded(context, groups[i], int(i), 0, false)
                                                                                                       : DrawCapsule(context, groups[i], int(i), 0, false));
    // The media card first while something plays (non-Dex): 130 high, radius 28, 12 above the cards.
    float mediaSpace = media.active ? 130.f + 12 : 0.f;
    listHeight = total + mediaSpace;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, listHeight - viewHeight));
    auto list = [&] {
        DrawWindowsList(context, ink, soft, left, right, allowed, listTop, listBottom, groups, mediaSpace);
    };
    if (style::Fluid()) list();
    else RevealRow(context, 2, list);
}

void NoticePanel::OpenItem(const NotificationFeed::Item& item) {
    // The notification's own action, or the sending app.
    Close();
    activation::Open(item);
}

void NoticePanel::Menu(int id) {
    // Right click: a single notification can be deleted; a folded group offers "이 앱의 알림 모두 지우기".
    std::vector<UINT32> targets = Targets(id);
    if (targets.empty()) return;
    const wchar_t* label = id < kItems && targets.size() > 1 ? L"이 앱의 알림 모두 지우기" : L"삭제";
    const std::wstring text = TextOf(targets);  // the list may change while the menu is open
    std::vector<GlassMenuItem> entries;
    if (!text.empty()) entries.push_back({2, L"내용 복사", "clipboard"});
    entries.push_back({3, L"Windows 알림 설정", "settings"});
    entries.push_back({});
    entries.push_back({1, label, "close"});
    POINT at;
    input::PointerPosition(&at);
    int choice = glass_menu::Run(entries, at);
    if (choice == 2) shell::CopyText(text);
    if (choice == 3) {
        Close();
        shell::Open(L"ms-settings:notifications");
    }
    if (choice != 1) return;
    for (UINT32 target : targets) feed->Remove(target);
}

std::wstring NoticePanel::TextOf(const std::vector<UINT32>& targets) const {
    std::wstring text;
    for (const auto& item : notices.items) {
        if (std::find(targets.begin(), targets.end(), item.id) == targets.end()) continue;
        std::wstring one = item.title;
        if (!item.body.empty()) one += (one.empty() ? L"" : L"\r\n") + item.body;
        if (!one.empty()) text += (text.empty() ? L"" : L"\r\n\r\n") + one;
    }
    return text;
}

std::vector<UINT32> NoticePanel::Targets(int id) {
    std::vector<UINT32> targets;
    if (id >= kMore) return targets;
    if (id >= kItems) {
        size_t index = id - kItems;
        if (index < notices.items.size()) targets.push_back(notices.items[index].id);
    } else if (id >= kGroups && id < kHeaders) {
        auto groups = Groups();
        size_t index = id - kGroups;
        if (index < groups.size())
            for (int item : groups[index].items) targets.push_back(notices.items[item].id);
    }
    return targets;
}

void NoticePanel::ApplyFeedCommand(int& id) {
    if (id == kOutput) {
        if (openSound) openSound();
        return;
    }
    if (player.Run(id, session.get())) return;
    if (id == kClock) {
        if (openCalendar) openCalendar(surface.Handle());
        return;
    }
    switch (id) {
    case kDisturb:
        otb_quiet_for(0);
        if (disturb) disturb->Toggle();
        break;
    case kClear:
        if (feed && !notices.items.empty()) feed->Clear();
        break;
    case kAccess:
        // Without the identity there is no listener to ask: register it. A refused consent only changes in Windows.
        if (notices.access == NotificationFeed::Access::Unavailable) {
            if (link) link();
        } else if (feed) {
            feed->RequestAccess();
            if (notices.access == NotificationFeed::Access::Denied) shell::Open(L"ms-settings:privacy-notifications");
        }
        break;
    case kQuick:
        if (openQuick) openQuick();
        break;
    default:
        break;
    }
}

void NoticePanel::SelectNoticeGroup(int& id, auto& groups) {
    size_t index = id - kGroups;
    if (index >= groups.size()) return;
    // A folded group unfolds; a single notification opens.
    if (groups[index].items.size() > 1) {
        Reshape(groups[index].key);
        expanded.insert(groups[index].key);
        ResetPresses();
        Render();
    } else {
        OpenItem(notices.items[groups[index].items.front()]);
    }
    return;
}

void NoticePanel::Pressed(int id) {
    auto groups = Groups();
    if (id >= kMore) {
        size_t index = id - kMore;
        for (const auto& group : groups)
            for (int item : group.items)
                if (size_t(item) == index) Reshape(group.key);
        if (index < notices.items.size() && !full.erase(notices.items[index].id)) full.insert(notices.items[index].id);
        ResetPresses();
        Render();
        return;
    }
    if (id >= kItems) {
        size_t index = id - kItems;
        if (index < notices.items.size()) OpenItem(notices.items[index]);
        return;
    }
    if (id >= kHeaders) {
        size_t index = id - kHeaders;
        if (index < groups.size()) {
            Reshape(groups[index].key);
            expanded.erase(groups[index].key);
        }
        ResetPresses();
        Render();
        return;
    }
    if (id >= kGroups) {
        return SelectNoticeGroup(id, groups);
    }
    if (id == kArt) {
        if (MediaCard::CanOpen(media)) {
            std::wstring app = media.appId;
            Close();
            MediaCard::OpenApp(app);
        }
        return;
    }
    return ApplyFeedCommand(id);
}

bool NoticePanel::Enabled(int id) const { return player.Enabled(id, media); }

bool NoticePanel::Pointer(UINT message, float x, float y) {
    if (message == WM_CANCELMODE) {
        if (swipe.dragging)
            Settle(false);
        else
            swipe = Swipe{};
        seeking = false;
        player.CancelSeek();
        return true;
    }
    if (!seeking && SwipePointer(message, x, y)) return true;
    // Seeking on the media card'"'"'s timeline.
    if (message == WM_LBUTTONDOWN) {
        if (!player.Down(x, y, media)) return false;
        seeking = true;
        SetCapture(surface.Handle());
        Render();
        return true;
    }
    if (!seeking) return false;
    if (message == WM_MOUSEMOVE) player.Move(x);
    if (message == WM_LBUTTONUP) {
        player.Up(x, session.get());
        seeking = false;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
    }
    Render();
    return true;
}

void NoticePanel::Wheel(int delta) {
    scroll = std::clamp(scroll - delta / 120.f * 48, 0.f, std::max(0.f, listHeight - viewHeight));
    Render();
}

// a notification newer than the last read tells the Now Bar an app finished (Claude's answer).
static void TellNewest(const auto& items) {
    static INT64 newest = 0;
    INT64 top = newest;
    for (const auto& item : items)
        if (item.created > newest) {
            if (newest) custom::NoteNotification(item.appId);
            top = std::max(top, item.created);
        }
    newest = top;
}

void NoticePanel::RefreshNoticeCount() {
    if (feed && !probe) {
        notices = feed->Read();
        // Old raw WIC addresses can be reused by a later notification.
        std::erase_if(logos, [&](const auto& pair) {
            return std::none_of(notices.items.begin(), notices.items.end(), [&](const auto& item) {
                return pair.first == item.logo.Get() || pair.first == item.Face().Get() || pair.first == item.artwork.Get();
            });
        });
    }
    if (snapshot && !probe) snapshot(notices);
    int count = notices.access == NotificationFeed::Access::Allowed ? int(notices.items.size()) : 0;
    TellNewest(notices.items);
    if (count != lastTotal) {
        lastTotal = count;
        Log("notifications", "count " + std::to_string(count));
    }
    // the badge shows the unseen ones only.
    if (surface.Visible()) SeeAll();
    int unseen = count ? Unseen() : 0;
    if (unseen != lastCount) {
        lastCount = unseen;
        if (countChanged) countChanged(surface.Visible() ? 0 : unseen);
    }
    if (!frontHook) {
        watching = this;
        frontHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &NoticePanel::FrontChanged, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
    if (surface.Visible()) {
        ResetPresses();
        Render();
    }
}

bool NoticePanel::HandleNoticeBounds(LPARAM& lParam) {
    float scale = surface.Scale(), x = GET_X_LPARAM(lParam) / scale, y = GET_Y_LPARAM(lParam) / scale - originY;
    for (const auto& [rect, id] : hits)
        if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom) {
            Menu(id);
            return true;
        }
    return false;
}

std::optional<bool> NoticePanel::HandleNotificationEvent(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_TIMER:
        if (wParam == player.Timer()) {
            if (player.Tick(surface.Handle(), surface.Visible(), media)) RenderSoon();
            return true;
        }
        if (wParam != kClockTimer) return false;
        if (!surface.Visible()) {
            KillTimer(surface.Handle(), kClockTimer);
            return true;
        }
        SetTimer(surface.Handle(), kClockTimer, 1000 - GetTickCount() % 1000 + 10, nullptr);
        if (disturb) disturb->Refresh();
        Render();
        return true;
    case NotificationFeed::kNotificationMessage: {
        if (wParam == 1) {
            if (feed) feed->Refresh();
            return true;
        }
        RefreshNoticeCount();
        return true;
    }
    }
    return std::nullopt;
}

std::optional<bool> NoticePanel::HandleNoticeSurface(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_SHOWWINDOW:
        if (!wParam) {
            FrameClock::Instance().Stop(&swipe);
            swipe = Swipe{};
            player.Stop(surface.Handle());
            session.reset();
            if (!probe) media = {};
            logos.clear();
            logoContext = nullptr;
        }
        // DockHost.RefreshNoticeDot: the badge is gone while the centre is open.
        // DockHost.RefreshNoticeDot: the badge is gone while the centre is open. and what it showed is
        // seen, so it does not come back when it closes.
        if (wParam) SeeAll();
        lastCount = Unseen();
        if (countChanged) countChanged(wParam ? 0 : std::max(0, lastCount));
        return false;
    case MediaSession::kMediaMessage:
        if (session && !probe) media = session->Read();
        player.Update(surface.Handle(), surface.Visible(), media);
        if (surface.Visible()) {
            ResetPresses();
            Render();
        }
        return true;
    case AudioWatcher::kVolumeMessage:
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        if (surface.Visible()) Render();
        return true;
    case DoNotDisturb::kDisturbMessage:
        if (disturb) quiet = disturb->Read();
        if (surface.Visible()) Render();
        return true;
    }
    return std::nullopt;
}

bool NoticePanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT&) {
    if (auto handled = HandleNotificationEvent(message, w)) return *handled;
    if (auto handled = HandleNoticeSurface(message, w)) return *handled;
    switch (message) {
    case WM_RBUTTONUP: {
        return HandleNoticeBounds(l);
    }
    default:
        return false;
    }
}

}  // namespace otb
