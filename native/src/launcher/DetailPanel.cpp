#include "launcher/DetailPanel.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "ui/Loc.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"

#include <atomic>
#include <mutex>
#include <algorithm>
#include <cmath>
#include <thread>

#include <windowsx.h>

#include "custom/Power.h"
#include <cmath>
#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "search/SearchData.h"
#include "shell/Icons.h"
#include "ui/MediaCard.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"
#include "ui/GlassMenu.h"
#include "ui/Draw.h"
#include "ui/BudsSymbol.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/BatteryPill.h"
#include "ui/PillSlider.h"
#include "shell/AppWindows.h"
#include "system/AudioWatcher.h"

namespace otb {

std::wstring LegacyDataFolder();

using draw::Label;
using draw::TextHeight;

namespace {

constexpr float kWidth = 380, kHeight = 540, kRadius = 30, kMargin = 20, kHeader = 44, kHeaderGap = 12;
constexpr UINT kScanMessage = WM_APP + 74, kConnectMessage = WM_APP + 75, kOutputMessage = WM_APP + 76, kLinkMessage = WM_APP + 77, kSamsungMessage = WM_APP + 78, kPowerMessage = WM_APP + 79;
// AudioOutputView colours.
D2D1_COLOR_F OutputInk() { return style::Day() ? material::Text() : D2D1::ColorF(colour::kSoftWhite); }
D2D1_COLOR_F OutputMuted() { return style::Day() ? material::Muted() : D2D1::ColorF(colour::kOutputPanelMuted); }
constexpr UINT_PTR kSpinTimer = 95, kReloadTimer = 92, kBlinkTimer = 93, kTickTimer = 94;  // 91: LauncherPanel

// ScanIndicator: "M6,6 A8,8 0 1 1 4,15 M6,2 L6,7 11,7" on a 24 grid, 1.8 round strokes, a turn every 850 ms.
void DrawScanIndicator(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float size, float angle) {
    auto* factory = Graphics::Instance().D2DFactory();
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(factory->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return;
    sink->BeginFigure(D2D1::Point2F(6, 6), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(4, 15), D2D1::SizeF(8, 8), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->BeginFigure(D2D1::Point2F(6, 2), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(6, 7));
    sink->AddLine(D2D1::Point2F(11, 7));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    D2D1_STROKE_STYLE_PROPERTIES style = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    Com<ID2D1StrokeStyle> stroke;
    factory->CreateStrokeStyle(style, nullptr, 0, stroke.Put());
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(material::OnFace(), brush.Put());
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    float scale = size / 24;
    context->SetTransform(D2D1::Matrix3x2F::Translation(-12, -12) * D2D1::Matrix3x2F::Rotation(angle) * D2D1::Matrix3x2F::Scale(scale, scale) *
                          D2D1::Matrix3x2F::Translation(centre.x, centre.y) * before);
    context->DrawGeometry(path.Get(), brush.Get(), 1.8f, stroke.Get());
    context->SetTransform(before);
}

}  // namespace

struct DetailPanel::Scan {
    std::atomic<bool> cancel{false};
    WifiSnapshot result;
    BluetoothSnapshot peers;
    bool bluetooth = false;
};

DetailPanel::DetailPanel() : LauncherPanel(L"One TaskBar · detail", kRadius, Style::Rise) {
    password.masked = true;
    password.redraw = [this] {
        if (surface.Visible()) Render();
    };
    password.changed = [this] {
        if (surface.Visible()) Render();
    };
}

DetailPanel::~DetailPanel() {
    if (scan) scan->cancel = true;
}

void DetailPanel::OpenPage(const std::wstring& name, LauncherPanel* from) {
    HideNow(); // release the prior Home footprint before switching route
    LeaveStartRoute();
    expandedHomeRoute=false;homeReturn={};
    page = name;
    if (from) OpenReplacing(*from);
    else Open();
}

void DetailPanel::OpenHomePage(const std::wstring& name,const RECT& anchor,std::function<void()> returnHome) {
    HideNow(); // clears any prior status anchor before setting the Home seam
    LeaveStartRoute();
    expandedHomeRoute=!IsRectEmpty(&anchor);page=name;
    homeReturn=std::move(returnHome);
    if(!IsRectEmpty(&anchor))FromStatusCapsule(anchor);
    else FromTop(2);
    Open();
}

void DetailPanel::CheckHomeFrame(auto& page, RECT& lastPublished, auto& aligned, RECT& frame, bool& passed) {
    const auto deadline=GetTickCount64()+1000;
    while(IsWindowVisible(page.Handle()) && GetTickCount64()<deadline){
        if(FrameClock::Instance().Active())FrameClock::Instance().Tick();
        if(IsWindowVisible(page.Handle()))passed&=page.VisibleFootprint(frame)&&aligned(frame)&&EqualRect(&lastPublished,&frame);
        Sleep(8);
    }
}

bool DetailPanel::CheckHomeGeometry(const RECT& source,const std::wstring& name,std::string& report,
                                    std::function<void(bool)> ownership,std::function<bool(const RECT&)> outline){
    // Use the real popup path but no radio requests, scans, input, activation, or live contents.
    struct OwnPage final:DetailPanel{void Load() override{} void Content(ID2D1DeviceContext*) override{}};
    OwnPage page;page.openWithoutFocus=true;int backs=0,takes=0,gives=0,poses=0,releases=0;
    RECT lastPublished{};
    bool safe=true;
    page.homeSourceOwnership=[&](bool owned){if(owned)++takes;else ++gives;if(ownership)ownership(owned);};
    page.homeFootprintChanged=[&](const RECT& visible){
        lastPublished=visible;
        if(IsRectEmpty(&visible))++releases;else ++poses;
        if(outline)safe=outline(visible)&&safe;
    };
    page.OpenHomePage(name,source,[&]{++backs;});
    const auto aligned=[&](RECT r){
        return std::abs(r.left-source.left)<=1 && std::abs(r.right-source.right)<=1 && std::abs(r.top-source.top)<=1;
    };
    RECT first{},frame{};
    const bool opening=page.VisibleFootprint(first)&&aligned(first)&&(!style::Animations()||std::abs(first.bottom-source.bottom)<=1);
    const LONG goal=source.top+LONG(std::lround(page.height*page.surface.Scale()));
    bool ok=opening;
    const auto end=GetTickCount64()+(style::Animations()?1100:1);
    do{
        if(FrameClock::Instance().Active())FrameClock::Instance().Tick();
        ok&=page.VisibleFootprint(frame)&&aligned(frame)&&EqualRect(&lastPublished,&frame);
        Sleep(8);
    }while(GetTickCount64()<end);
    ok&=std::abs(frame.bottom-goal)<=1 && EqualRect(&lastPublished,&frame);
    report+="Detail rect x/top/width/height source="+std::to_string(source.left)+","+std::to_string(source.top)+","+std::to_string(source.right-source.left)+","+std::to_string(source.bottom-source.top)
        +" start="+std::to_string(first.left)+","+std::to_string(first.top)+","+std::to_string(first.right-first.left)+","+std::to_string(first.bottom-first.top)
        +" final="+std::to_string(frame.left)+","+std::to_string(frame.top)+","+std::to_string(frame.right-frame.left)+","+std::to_string(frame.bottom-frame.top)+"\n";
    ok&=page.Back() && backs==1;
    if(style::Animations()){
        CheckHomeFrame(page, lastPublished, aligned, frame, ok);
    }
    ok&=!IsWindowVisible(page.Handle())&&!page.Back()&&takes==1&&gives==1;
    report+="Detail footprint callbacks: "+std::to_string(poses)+" live, "+std::to_string(releases)+" release\n";
    return ok && safe && poses>=(style::Animations()?2:1) && releases==1 && IsRectEmpty(&lastPublished);
}
bool DetailPanel::CheckHomeReturn() {
    // A private probe handle, with no live radio scan, no settings changes and no system inputs.
    DetailPanel fixture;
    int called=0;
    fixture.homeReturn=[&]{++called;};
    const bool key=fixture.Back() && called==1 && !fixture.Back();
    fixture.homeReturn=[&]{++called;};
    fixture.Pressed(kBack);
    return key && called==2 && !fixture.homeReturn;
}

bool DetailPanel::ReturnHome(){
    if (startRoute && startReturn) {
        auto returnStart = std::move(startReturn);
        startReturn = {};
        returnStart();
        return true;
    }
    if(!homeReturn)return false;
    auto returnToOwner=std::move(homeReturn);
    homeReturn={};
    Close();
    returnToOwner();
    if(surface.Visible())SetWindowPos(surface.Handle(),HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    return true;
}

void DetailPanel::LeaveStartRoute() {
    if (startRoute) leftAnchor = {};
    startRoute = false;
    startReturn = {};
}

void DetailPanel::OpenFromStart(LauncherPanel& start, std::function<void()> returnStart) {
    HideNow();
    LeaveStartRoute();
    expandedHomeRoute = false;
    homeReturn = {};
    page = L"sound";
    startRoute = true;
    startReturn = std::move(returnStart);
    startHeight = start.Extent().height;
    leftAnchor = start.leftAnchor;
    OpenReplacing(start);
}

void DetailPanel::OpenOutput(const Bud& source) {
    if(expandedHomeRoute || startRoute)HideNow();
    LeaveStartRoute();
    expandedHomeRoute=false;homeReturn={};
    page = L"sound";
    OpenAtActivity(source);
}

std::wstring DetailPanel::Title() const {
    // DetailWindow.PageName.
    if (page == L"wifi") return L"Wi-Fi";
    if (page == L"bluetooth") return L"블루투스";
    if (page == L"sound") return appsPage ? L"앱별 음량" : L"소리 및 출력";
    if (page == L"power") return L"배터리 및 전원";
    if (page == L"focus") return L"집중 타이머";
    return L"디스플레이";
}

void DetailPanel::LoadSamsungApp(const HWND& window) {
    changingSamsung = false;
    askSamsung = true;
    TakePower();  // what was read last, until the worker answers
    LoadPower();
    status = L"Windows의 실제 전원 관리 옵션을 표시합니다.";
    // The ticker re-reads the selections every second while the page shows.
    SetTimer(window, kTickTimer, 1000, nullptr);
}

void DetailPanel::Load() {
    scroll = 0;
    appsPage = false;
    blurEnabled = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["Blur"].Bool(true);
    draggedApp = -1;
    appVolumes.clear();
    asking = -1;
    password.Clear();
    status.clear();
    networks.clear();
    peers.clear();
    peerRects.clear();
    HWND window = surface.Handle();
    if (!radios) radios.reset(new Radios(window));
    radio = radios->Read();
    hotspot = false;
    if (page == L"wifi")
        for (const auto& app : LoadCatalog())
            if (app.appId.rfind(L"Microsoft.YourPhone_", 0) == 0) hotspot = true;
    // Opening a wireless page scans (DetailWindow.IsVisibleChanged -> Reload).
    if (Wireless()) Rescan();
    if (page == L"power") {
        LoadSamsungApp(window);
    }
    if (page == L"sound") {
        if (!audio) audio.reset(new AudioWatcher(window));
        audio->Read(volume, muted);
        if (!session) session.reset(new MediaSession(window));
        media = session->Read();
        switching = false;
        LoadOutputs();
    }
}

D2D1_SIZE_F DetailPanel::Preferred() {
    HMONITOR monitor = PlacementMonitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float sh = (info.rcMonitor.bottom - info.rcMonitor.top) / surface.Scale();
    float preferred = Reference95() ? (page == L"sound" ? 692.f : 696.f) : kHeight;
    // In Start's place it keeps Start's top and bottom edges, so only the sides move.
    if (startRoute) preferred = std::max(480.f, startHeight);
    return D2D1::SizeF(kWidth, std::min(preferred, std::max(320.f, sh - 100)));
}

D2D1_POINT_2F DetailPanel::Position(float w, float h, float sw, float sh, const D2D1_RECT_F& work) {
    if (startRoute) return LauncherPanel::Position(w, h, sw, sh, work);
    // DockGeometry.Popup, as quick settings.
    float x = sw - w - 12, y = sh - h - (style::DockVertical() ? 0.f : style::DockReserved()) - 8;
    return D2D1::Point2F(std::max(12.f, std::min(sw - w - 12, x)), std::max(12.f, std::min(sh - h - 12, y)));
}

void DetailPanel::Rescan() {
    // DetailWindow.ReloadWireless: one scan at a time, the older one cancelled; the rows stay until the new list comes.
    if (!Wireless()) return;
    if (scan) scan->cancel = true;
    auto current = std::make_shared<Scan>();
    current->bluetooth = page == L"bluetooth";
    scan = current;
    scanning = true;
    spinStart = FrameClock::Milliseconds();
    RestartOrb();
    status = current->bluetooth ? L"주변 블루투스 기기를 다시 검색하는 중…" : L"Wi-Fi 네트워크를 다시 검색하는 중…";
    HWND window = surface.Handle();
    if (!HasLoadingClock()) frame_timer::Start(window, kSpinTimer);
    background::Run("DetailPanel.Rescan", [current, window] {
        if (current->bluetooth) current->peers = ScanBluetooth(current->cancel);
        else current->result = ScanWifi(current->cancel);
        PostMessageW(window, kScanMessage, 0, reinterpret_cast<LPARAM>(current.get()));
    });
}

void DetailPanel::Select(int index) {
    // DetailWindow.SelectNetwork: a connected, open or saved network goes at once; a new secured one asks its password.
    if (index < 0 || index >= int(networks.size())) return;
    const auto& network = networks[index];
    if (network.connected || !network.secure || !network.profile.empty()) {
        Connect(index, L"");
        return;
    }
    asking = index;
    password.Clear();
    password.Focus(surface.Handle(), true);
    SetTimer(surface.Handle(), kBlinkTimer, TextField::BlinkMilliseconds(), nullptr);
    ResetPresses();
    Render();
}

void DetailPanel::Connect(int index, const std::wstring& key) {
    if (index < 0 || index >= int(networks.size())) return;
    WifiNetwork network = networks[index];
    status = network.connected ? L"연결 해제 중…" : L"연결 중…";
    asking = -1;
    password.Focus(surface.Handle(), false);
    password.Clear();
    KillTimer(surface.Handle(), kBlinkTimer);
    ResetPresses();
    Render();
    HWND window = surface.Handle();
    std::wstring secret = key;
    background::Run("DetailPanel.Connect", [network, secret, window]() mutable {
        auto* error = new std::wstring(ConnectWifi(network, secret));
        SecureZeroMemory(secret.data(), secret.size() * sizeof(wchar_t));
        if (!PostMessageW(window, kConnectMessage, 0, reinterpret_cast<LPARAM>(error))) delete error;
    });
}

void DetailPanel::ToggleRadio() {
    bool isWifi = page == L"wifi";
    if (!radios || !radio.known || !(isWifi ? radio.wifiPresent : radio.bluetoothPresent)) {
        status = L"Windows가 무선 장치 제어를 허용하지 않았습니다.";
        Render();
        return;
    }
    radios->Toggle(isWifi);
}

void DetailPanel::AddLevelText(float& actionHeight, auto& add, auto& text) const {
    bool connected = false;
    int level = BatteryLevel(connected);
    if (level >= 0 || desktopWatts > 0) add(Row::Battery, L"", -1, 40 + 26, 5, 5);
    // the current charge/discharge power, and the live estimate on a PC without a battery.
    std::wstring flowText;
    if (level >= 0) {
        double flow = custom::BatteryFlow();
        if (!std::isnan(flow)) flowText = L" · " + loc::Fill(connected ? L"현재 충전 {}" : L"현재 방전 {}", {custom::PowerText(flow)});
        // Windows knows how long it lasts a minute or so after unplugging.
        SYSTEM_POWER_STATUS power{};
        if (!connected && GetSystemPowerStatus(&power) && power.BatteryLifeTime != DWORD(-1)) {
            const int minutes = int(power.BatteryLifeTime / 60);
            wchar_t left[80];
            swprintf(left, 80, loc::Say(L" · %d시간 %d분 남음", L" · %d h %d min left", L" · 残り%d時間%d分", L" · 剩余%d小时%d分钟"), minutes / 60, minutes % 60);
            flowText += left;
        }
    }
    text(level >= 0 ? (connected ? L"전원에 연결되어 있습니다" : L"배터리를 사용하고 있습니다") + flowText : std::wstring(L"배터리가 없는 PC · Windows 전원 관리를 사용합니다"), 12, 10, 10);
    if (level < 0 && desktopWatts > 0) {
        double draw = custom::DesktopDraw(desktopWatts);
        text(draw >= 0 ? L"현재 약 " + custom::PowerText(draw) + L" (센서 또는 CPU·그래픽카드 사용률로 추정한 값입니다. 설정의 전력 보정으로 맞출 수 있습니다)"
                       : std::wstring(L"표시된 W 값은 사용자가 직접 입력한 값이며 실시간 소비전력 측정값이 아닙니다."), 12, 10, 10);
    }
    if (samsungState.available) {
        text(L"삼성 성능 모드", 12, 10, 10);
        add(Row::Samsung, L"", -1, 13 + 43 + 7 + TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60) + 12, 0, 0);
        if (samsungState.selected == 3)
            text(L"최대 팬 모드 · " + std::wstring(samsungState.stale ? L"상태 확인 중" : samsungState.maximumFan < 0 ? L"정보 없음" : samsungState.maximumFan ? L"켜짐" : L"꺼짐"), 11, 9, 0);
        text(samsungStatus, 11, 9, 5);
        add(Row::Action, L"삼성 설정에서 성능 모드 열기  ›", kSamsungOpen, actionHeight, 5, 5);
    }
    if (samsungState.protection.available) {
        text(L"배터리 보호", 12, 10, 10);
        add(Row::Protect, L"", -1, samsungState.protection.adjustable ? 108.f : 60.f, 0, 5);
        add(Row::Action, L"삼성 설정에서 배터리 보호 열기  ›", kProtectOpen, actionHeight, 5, 5);
    }
    if (!powerKnown) return;
    text(L"Windows 성능 모드", 12, 10, 10);
    if (modeKnown) {
        float choiceHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_NORMAL, 300, 60) + 22;
        for (size_t i = 0; i < modes.size(); ++i) add(Row::Choice, modes[i].name, int(i), choiceHeight, 3, 3);
    } else {
        text(L"이 Windows 환경은 성능 모드 변경을 지원하지 않습니다.", 12, 10, 10);
    }
    text(L"전원 관리 옵션", 12, 10, 10);
    for (size_t i = 0; i < plans.size(); ++i) add(Row::Action, (plans[i].current ? L"✓  " : L"") + plans[i].name, kPlans + int(i), actionHeight, 5, 5);
}

void DetailPanel::MeasureDetailCard(auto& lines, float& actionHeight, auto& add) const {
    float nameHeight = TextHeight(L"가", 14, DWRITE_FONT_WEIGHT_NORMAL, 300, 60), detailHeight = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    if (hotspot) add(Row::Hotspot, L"인스턴트 핫스팟", -1, std::max(28.f, nameHeight + detailHeight) + 24, 4, 7);
    bool on = radio.known ? radio.wifiOn : true;
    add(Row::Action, on ? L"Wi-Fi 끄기" : L"Wi-Fi 켜기", -1, actionHeight, 5, 5);
    for (size_t i = 0; i < networks.size(); ++i) {
        if (int(i) == asking) {
            // The password card under the radio key (body.Insert(1)): the name, a 15 pt box (padding 8, 10 apart),
            // and "연결".
            float labelHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
            float boxHeight = TextHeight(L"가", 15, DWRITE_FONT_WEIGHT_NORMAL, 300, 60) + 18;
            Line card;
            card.kind = Row::Password;
            card.text = networks[i].name + L" 비밀번호";
            card.index = int(i);
            card.height = 26 + labelHeight + 20 + boxHeight + actionHeight;
            card.before = card.after = 5;
            lines.insert(lines.begin() + (hotspot ? 2 : 1), card);
        }
    }
    for (size_t i = 0; i < networks.size(); ++i) add(Row::Network, networks[i].name, int(i), std::max(39.f, nameHeight + 3 + detailHeight) + 20, 4, 4);
}

void DetailPanel::AddOutputRows(float& inner, float& actionHeight, auto& add) const {
    // AudioOutputView: what plays (34 cover or the volume glyph, title and artist, play key; 4 in, 18 under it),
    // then the outputs with the current one first on its own #303236 card (82 high: name, then the volume bar
    // and mute key), the others as rows of at least 56 with a separator; then "앱별 음량  ›".
    float titleHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60), artistHeight = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    if (media.active) add(Row::Media, media.title.empty() ? L"미디어" : media.title, -1, std::max(34.f, titleHeight + artistHeight), 0, 18);
    std::vector<int> order;
    for (size_t i = 0; i < outputs.size(); ++i)
        if (outputs[i].current) order.push_back(int(i));
    for (size_t i = 0; i < outputs.size(); ++i)
        if (!outputs[i].current) order.push_back(int(i));
    for (int i : order) {
        float label = std::min(38.f, TextHeight(outputs[i].name, 13, outputs[i].current ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, inner - 5 - 42 - 12, 38));
        float height = outputs[i].current ? std::max(82.f, 9 + label + 9 + 22 + 1 + 9) : std::max(56.f, label + 18);
        add(Row::Output, outputs[i].name, i, height, 2, outputs[i].current ? 2 : 2.7f);
    }
    if (outputs.empty()) add(Row::Text, L"사용 가능한 출력 장치가 없습니다", -1, TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_NORMAL, 300, 60), 0, 0);
    add(Row::Action, L"앱별 음량  ›", kAppVolumes, actionHeight, 5, 5);
}

void DetailPanel::AddRegisteredPeers(float& inner, float& actionHeight, auto& add) const {
    // RadioAction, then "등록된 기기" and "새 기기", each with its rows (BluetoothDeviceView: as a network row).
    bool on = radio.known && radio.bluetoothOn;
    add(Row::Action, on ? L"블루투스 끄기" : L"블루투스 켜기", -1, actionHeight, 5, 5);
    float nameHeight = TextHeight(L"가", 14, DWRITE_FONT_WEIGHT_NORMAL, 300, 60), detailHeight = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    for (bool registered : {true, false}) {
        bool any = false;
        for (const auto& peer : peers) any |= peer.paired == registered;
        if (!any) continue;
        std::wstring heading = registered ? L"등록된 기기" : L"새 기기";
        add(Row::Text, heading, -1, TextHeight(heading, 12, DWRITE_FONT_WEIGHT_NORMAL, inner - 10, 60) + 20, 0, 0);
        for (size_t i = 0; i < peers.size(); ++i)
            if (peers[i].paired == registered) add(Row::Peer, peers[i].name, int(i), std::max(39.f, nameHeight + 3 + detailHeight) + 20, 4, 4);
    }
}

std::vector<DetailPanel::Line> DetailPanel::AddWifiRows(float& inner, auto& lines, float& actionHeight, auto& add) const {
    if (page == L"wifi") {
        MeasureDetailCard(lines, actionHeight, add);
    } else if (page == L"power") {
        // DetailWindow.Reload("power"): the battery on a card, where the power comes from, Samsung's performance mode
        // (picker, fan and access lines, its own key), the Windows performance modes, the power plans.
        auto text = [&](const std::wstring& words, float size, float top, float bottom) {
            if (words.empty()) return;
            add(Row::Text, words, -1, TextHeight(words, size, DWRITE_FONT_WEIGHT_NORMAL, inner - 10, 200) + top + bottom, 0, 0);
            lines.back().textSize = size;
            lines.back().padTop = top;
            lines.back().padBottom = bottom;
        };
        AddLevelText(actionHeight, add, text);
    } else if (page == L"bluetooth") {
        AddRegisteredPeers(inner, actionHeight, add);
    } else if (page == L"sound" && appsPage) {
        // AppVolumeView: a hint (12) over one #303236 card (radius 23, 5 in) of the apps' rows (50, 2 apart), or a note.
        if (appVolumes.empty()) {
            std::wstring none = L"소리를 내는 앱이 없습니다. 앱에서 소리를 재생하면 여기에 나타납니다";
            add(Row::AppHint, none, -1, TextHeight(none, 13, DWRITE_FONT_WEIGHT_NORMAL, inner - 10, 120), 10, 4);
        } else {
            add(Row::AppHint, L"앱 아이콘을 누르면 그 앱만 음소거됩니다", 0, TextHeight(L"가", 12, DWRITE_FONT_WEIGHT_NORMAL, 300, 60), 0, 8);
            for (size_t i = 0; i < appVolumes.size(); ++i) add(Row::App, appVolumes[i].name, int(i), 50, i ? 1.f : 6.f, i + 1 == appVolumes.size() ? 6.f : 1.f);
        }
    } else if (page == L"sound") {
        AddOutputRows(inner, actionHeight, add);
    } else {
        add(Row::Text, L"이 페이지는 아직 네이티브로 옮기지 않았습니다.", -1, TextHeight(L"이 페이지는 아직 네이티브로 옮기지 않았습니다.", 12, DWRITE_FONT_WEIGHT_NORMAL, inner - 10, 200) + 20, 0, 0);
    }
    float y = 0;
    for (auto& line : lines) {
        y += line.before;
        line.top = y;
        y += line.height + line.after;
    }
    return lines;
}

std::vector<DetailPanel::Line> DetailPanel::Lines(float inner) const {
    // The rows with their margins, as the C# StackPanel lays them out.
    std::vector<Line> lines;
    float actionHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_NORMAL, 300, 60) + 24;
    auto add = [&](Row kind, const std::wstring& text, int index, float height, float before, float after) {
        Line line;
        line.kind = kind;
        line.text = text;
        line.index = index;
        line.height = height;
        line.before = before;
        line.after = after;
        lines.push_back(line);
    };
    return AddWifiRows(inner, lines, actionHeight, add);
}

void DetailPanel::Current(const D2D1_RECT_F& box, float corner, int key) {
    currentBox = box;
    currentCorner = corner;
    currentKey = key;
}

void DetailPanel::DrawBudsBox(ID2D1DeviceContext*& context, auto& line, D2D1_RECT_F& box, auto& output, bool& current,
    auto& has) {
    const char* kind = has(L"buds") || has(L"airpods") || has(L"earphone") || has(L"이어") || has(L"버즈") || has(L"headphone") || has(L"headset") ||
                               has(L"헤드")
                           ? "headphones"
                           : "volume";
    auto weight = current ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    float textLeft = box.left + 5 + 42, textRight = box.right - 12;
    float label = std::min(38.f, TextHeight(output.name, 13, weight, textRight - textLeft, 38));
    if (current) {
        Com<ID2D1SolidColorBrush> card;
        context->CreateSolidColorBrush(style::Fluid() ? fluid_look::Card() : D2D1::ColorF(colour::kOutputKey), card.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(box, 23, 23), card.Get());
        float bodyHeight = label + 9 + 22 + 1, top = (box.top + box.bottom - bodyHeight) / 2;
        D2D1_POINT_2F mark = D2D1::Point2F(box.left + 5 + 21, (box.top + box.bottom) / 2);
        if (!DrawOutputBuds(context, output.name, OutputInk(), mark, 28, muted || volume <= 0))
            glyphs::Draw(context, muted || volume <= 0 ? "mute" : kind, OutputInk(), mark, 23);
        Label(context, output.name, 13, weight, Align::Leading, D2D1::RectF(textLeft, top, textRight, top + label), OutputInk(), true, true);
        volumeRect = D2D1::RectF(textLeft, top + label + 9, textRight - 34, top + label + 9 + 22);
        Spot(kVolume, volumeRect);
        DrawGlassSlider(context, volumeRect, muted ? 0 : volume, nullptr);
        D2D1_RECT_F mute = D2D1::RectF(box.right - 2 - 30, box.bottom - 7 - 30, box.right - 2, box.bottom - 7);
        Press(context, kMute, mute, [&] {
            auto center = D2D1::Point2F(mute.left + 15, mute.top + 15);
            if (!DrawOutputBuds(context, output.name, OutputInk(), center, 19, muted))
                glyphs::Draw(context, muted ? "mute" : "volume", OutputInk(), center, 17);
        });
    } else {
        Press(context, kOutputs + line.index, box, [&] {
            D2D1_POINT_2F mark = D2D1::Point2F(box.left + 5 + 21, (box.top + box.bottom) / 2);
            if (!DrawOutputBuds(context, output.name, OutputMuted(), mark, 28)) glyphs::Draw(context, kind, OutputMuted(), mark, 23);
            float top = (box.top + box.bottom - label) / 2;
            Label(context, output.name, 13, weight, Align::Leading, D2D1::RectF(textLeft, top, textRight, top + label), OutputMuted(), true, true);
        });
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(style::Day() ? material::Wash(.2f) : D2D1::ColorF(colour::kOutputKeyLit), line.Put());
        context->FillRectangle(D2D1::RectF(box.left + 47, box.bottom + 2, box.right - 8, box.bottom + 2.7f), line.Get());
    }
}

void DetailPanel::DrawVolumeBox(ID2D1DeviceContext*& context, auto& line, D2D1_RECT_F& box) {
    const AppVolume& app = appVolumes[line.index];
    if (line.index == 0) {
        // The card under all the rows.
        float rows = float(appVolumes.size()) * 50 + float(appVolumes.size() - 1) * 2;
        Com<ID2D1SolidColorBrush> card;
        context->CreateSolidColorBrush(style::Fluid() ? fluid_look::Card() : D2D1::ColorF(colour::kOutputKey), card.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left, box.top - 6, box.right, box.top + rows + 6), 23, 23), card.Get());
    }
    float mid = (box.top + box.bottom) / 2, cx = box.left + 5 + 24;
    Press(context, kAppMutes + line.index, D2D1::RectF(cx - 20, mid - 20, cx + 20, mid + 20), [&] {
        ID2D1Bitmap* icon = Icons::Get(context, app.path, int(std::lround(26 * surface.Scale())), L"", false);
        if (icon)
            context->DrawBitmap(icon, D2D1::RectF(cx - 13, mid - 13, cx + 13, mid + 13), app.muted ? .45f : 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        else
            glyphs::Draw(context, "volume", OutputInk(), D2D1::Point2F(cx, mid), 20);
        if (app.muted) glyphs::Draw(context, "mute", OutputInk(), D2D1::Point2F(cx + 10, mid + 10), 16);
    });
    float textLeft = box.left + 5 + 48, textRight = box.right - 5 - 8;
    float nameHeight = TextHeight(L"가", 12, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    float top = mid - (nameHeight + 3 + 22) / 2;
    Label(context, app.name, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(textLeft, top, textRight, top + nameHeight), OutputInk(), false, true);
    D2D1_RECT_F slider = D2D1::RectF(textLeft, top + nameHeight + 3, textRight, top + nameHeight + 25);
    appRects[line.index] = slider;
    Spot(kVolume, slider);
    DrawGlassSlider(context, slider, app.muted ? 0 : int(std::lround(app.level * 100)), nullptr);
}

void DetailPanel::DrawNetworkBox(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, D2D1_RECT_F& box,
    auto& network) {
    material::Film(context, box, 18);
    float mid = (box.top + box.bottom) / 2, bx = box.left + 12 + 19.5f;
    if (network.connected) {
        Com<ID2D1SolidColorBrush> white;
        context->CreateSolidColorBrush(material::OnFace(), white.Put());
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, mid), 19.5f, 19.5f), white.Get());
    }
    WifiMark mark;
    mark.bars = network.signal >= 75 ? 3 : network.signal >= 40 ? 2 : network.signal > 0 ? 1 : 0;
    mark.generation = network.generation;
    glyphs::Draw(context, "wifi", network.connected ? material::OnInk() : ink, D2D1::Point2F(bx, mid), 29, &mark);
    std::wstring state = std::wstring(network.connected ? L"연결됨 · " : L"") +
                         (network.generation >= 4 ? L"Wi-Fi " + std::to_wstring(network.generation) : L"Wi-Fi") + L" · " +
                         (network.secure ? L"보안" : L"공개");
    auto weight = network.connected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    float nameHeight = TextHeight(network.name, 14, weight, 300, 60), detailHeight = TextHeight(state, 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    float wordsTop = mid - (nameHeight + 3 + detailHeight) / 2, wordsLeft = box.left + 12 + 49;
    Label(context, network.name, 14, weight, Align::Leading, D2D1::RectF(wordsLeft, wordsTop, box.right - 14, wordsTop + nameHeight), ink, false, true);
    Label(context, state, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(wordsLeft, wordsTop + nameHeight + 3, box.right - 14, wordsTop + nameHeight + 3 + detailHeight), soft, false, true);
}

void DetailPanel::DrawModeChoice(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_RECT_F& box, bool& whole) {
    // SamsungModePicker: a card (radius 32, padding 8 13 8 12) of four columns: a 43 key (white when selected, else
    // #30000000) with the mode's glyph (23) over its name (11); unsupported modes are left out of their column.
    material::Film(context, box, 32);
    float cell = (box.right - box.left - 16) / 4;
    const char* glyphsFor[] = {"moon", "volume-low", "leaf", "bolt"};
    const wchar_t* names[] = {L"조용함", L"저소음", L"최적화", L"고성능"};
    for (int id = 0; id < 4; ++id) {
        bool supported = false;
        for (const auto& mode : samsungState.modes) supported |= mode.id == id;
        if (!supported) continue;
        float cx = box.left + 8 + cell * (id + .5f), top = box.top + 13;
        bool selected = samsungState.selected == id, enabled = !changingSamsung;
        D2D1_RECT_F key = D2D1::RectF(cx - 21.5f, top, cx + 21.5f, top + 43);
        if (selected && whole && !touchedPlanMode) Current(key, 21.5f, 300 + id);
        Press(context, kSamsungModes + id, key, [&] {
            Com<ID2D1SolidColorBrush> face;
            context->CreateSolidColorBrush(selected ? material::OnFace() : D2D1::ColorF(colour::kBlack, 0x30 / 255.f), face.Put());
            face->SetOpacity(enabled || selected ? 1 : .55f);
            context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, top + 21.5f), 21.5f, 21.5f), face.Get());
            glyphs::Draw(context, glyphsFor[id], selected ? material::OnInk() : ink, D2D1::Point2F(cx, top + 21.5f), 23);
        }, 21.5f);
        Label(context, names[id], 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(cx - cell / 2, top + 43 + 7, cx + cell / 2, box.bottom - 12), ink, false, true);
    }
}

void DetailPanel::DrawProtection(ID2D1DeviceContext* context, D2D1_COLOR_F ink, D2D1_COLOR_F soft, const D2D1_RECT_F& box) {
    // The card of the other rows: what it does now and its switch, and under them the five limits.
    const auto& state = samsungState.protection;
    material::Film(context, box, 26);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(state.on ? D2D1::ColorF(colour::kSwitchOn) : D2D1::ColorF(colour::kSwitchOff), brush.Put());
    const D2D1_RECT_F row = D2D1::RectF(box.left, box.top, box.right, box.top + 60);
    const float middle = (row.top + row.bottom) / 2, x = row.right - 34;
    Press(context, kProtect, row, [&] {
        wchar_t words[96];
        swprintf(words, 96, state.on ? loc::Say(L"%d%%까지만 충전", L"Charges only up to %d%%", L"%d%%までに制限", L"最多充电至 %d%%")
                                     : loc::Say(L"%d%%까지 충전", L"Charges to %d%%", L"%d%%まで充電", L"充电至 %d%%"), state.on ? state.limit : 100);
        Label(context, state.on ? L"사용 중" : L"사용 안 함", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(row.left + 16, middle - 19, x - 24, middle + 1), ink, false, true);
        Label(context, words, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(row.left + 16, middle + 2, x - 24, middle + 19), soft, false, true);
        brush->SetOpacity(changingSamsung ? .55f : 1);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x - 18, middle - 10, x + 18, middle + 10), 10, 10), brush.Get());
        brush->SetColor(D2D1::ColorF(colour::kWhite));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + (state.on ? 8.f : -8.f), middle), 8, 8), brush.Get());
    }, 26);
    if (!state.adjustable) return;
    const float left = box.left + 12, gap = 6, wide = (box.right - 12 - left - 4 * gap) / 5;
    for (int i = 0; i < 5; ++i) {
        const int percent = 50 + i * 10;
        const float at = left + i * (wide + gap);
        const D2D1_RECT_F key = D2D1::RectF(at, box.top + 62, at + wide, box.top + 96);
        const bool chosen = state.on && state.limit == percent;
        Press(context, kLimits + i, key, [&] {
            brush->SetColor(chosen ? material::OnFace() : D2D1::ColorF(colour::kBlack, 0x30 / 255.f));
            brush->SetOpacity(chosen ? 1 : state.on && !changingSamsung ? 1 : .55f);
            context->FillRoundedRectangle(D2D1::RoundedRect(key, 17, 17), brush.Get());
            D2D1_COLOR_F number = chosen ? material::OnInk() : ink;
            if (!state.on) number.a *= .5f;
            Label(context, std::to_wstring(percent) + L"%", 12, chosen ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, Align::Center, key, number, false);
        }, 17);
    }
}

void DetailPanel::DrawPasswordField(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& line, D2D1_RECT_F& box) {
    // DetailWindow.Card (radius 22, padding 13) with the name, the password box and "연결".
    material::Film(context, box, 22);
    float labelHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    float boxHeight = TextHeight(L"가", 15, DWRITE_FONT_WEIGHT_NORMAL, 300, 60) + 18;
    float x0 = box.left + 13, x1 = box.right - 13, y = box.top + 13;
    Label(context, line.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x0, y, x1, y + labelHeight), ink, false, true);
    y += labelHeight + 10;
    // The WPF PasswordBox: white with a grey border, dark text.
    D2D1_RECT_F field = D2D1::RectF(x0, y, x1, y + boxHeight);
    Spot(kPasswordBox, field);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite), brush.Put());
    context->FillRectangle(field, brush.Get());
    brush->SetColor(password.Focused() ? D2D1::ColorF(colour::kWindowsBlue) : D2D1::ColorF(colour::kOutputPanelMuted));
    context->DrawRectangle(draw::Inset(field, .5f, .5f), brush.Get(), 1);
    password.Draw(context, D2D1::RectF(field.left + 9, field.top + 1, field.right - 9, field.bottom - 1), 15, D2D1::ColorF(colour::kBlack), L"", D2D1::ColorF(colour::kOutputTrack));
    y += boxHeight + 10;
    float actionHeight = box.bottom - 13 - y;
    D2D1_RECT_F connect = D2D1::RectF(x0, y, x1, box.bottom - 13);
    Press(context, kPasswordConnect, connect, [&] {
        material::Card(context, connect, actionHeight / 2);
        Label(context, L"연결", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, connect, ink, false);
    }, actionHeight / 2);
}

void DetailPanel::DrawPeerBox(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, D2D1_RECT_F& box,
    auto& peer) {
    material::Film(context, box, 18);
    float mid = (box.top + box.bottom) / 2, bx = box.left + 12 + 19.5f;
    if (peer.connected) {
        Com<ID2D1SolidColorBrush> white;
        context->CreateSolidColorBrush(material::OnFace(), white.Put());
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, mid), 19.5f, 19.5f), white.Get());
    }
    glyphs::Draw(context, peer.icon, peer.connected ? material::OnInk() : ink, D2D1::Point2F(bx, mid), 27);
    std::wstring state = peer.State();
    auto weight = peer.connected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    float nameHeight = TextHeight(peer.name, 14, weight, 300, 60), detailHeight = TextHeight(state, 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    float wordsTop = mid - (nameHeight + 3 + detailHeight) / 2, wordsLeft = box.left + 12 + 49;
    Label(context, peer.name, 14, weight, Align::Leading, D2D1::RectF(wordsLeft, wordsTop, box.right - 14, wordsTop + nameHeight), ink, false, true);
    Label(context, state, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(wordsLeft, wordsTop + nameHeight + 3, box.right - 14, wordsTop + nameHeight + 3 + detailHeight), soft, false, true);
}

void DetailPanel::DrawVolumeSlider(ID2D1DeviceContext*& context, auto& line, D2D1_RECT_F& box) {
    D2D1_RECT_F inside = D2D1::RectF(box.left + 4, box.top, box.right - 4, box.bottom);
    float mid = (inside.top + inside.bottom) / 2;
    if (coverBitmap) {
        draw::Cover(context, coverBitmap.Get(), D2D1::RectF(inside.left, mid - 17, inside.left + 34, mid + 17), 9);
    } else {
        glyphs::Draw(context, "volume", OutputInk(), D2D1::Point2F(inside.left + 17, mid), 25);
    }
    D2D1_RECT_F words = D2D1::RectF(inside.left + 43, inside.top, inside.right - 38, inside.bottom);
    Press(context, kMediaApp, words, [&] {
        float titleHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60);  // one line, trimmed
        float artistHeight = media.artist.empty() ? 0 : TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
        float top = mid - (titleHeight + artistHeight) / 2;
        Label(context, line.text, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(words.left, top, words.right, top + titleHeight), OutputInk(), false, true);
        if (!media.artist.empty())
            Label(context, media.artist, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(words.left, top + titleHeight, words.right, top + titleHeight + artistHeight),
                  OutputMuted(), false, true);
    });
    D2D1_RECT_F play = D2D1::RectF(inside.right - 36, mid - 17, inside.right - 2, mid + 17);
    Press(context, kMediaPlay, play, [&] { glyphs::Draw(context, media.playing ? "pause" : "play", OutputInk(), D2D1::Point2F(play.left + 17, mid), 19); });
}

void DetailPanel::DrawDetailHeader(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, float& centerY,
    float& headerTop, D2D1_RECT_F& backKey) {
    Press(context, kBack, backKey, [&] { glyphs::Draw(context, "back", ink, D2D1::Point2F(left + 17, centerY), 18); });
    // the page title opens the matching Windows Settings page (the app volume list: its own page).
    if (!SettingsUri().empty()) {
        float titleWidth = std::min(right - 30 - (left + 40), draw::TextWidth(Title(), 21, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 4);
        D2D1_RECT_F titleBox = D2D1::RectF(left + 40, headerTop + 6, left + 40 + titleWidth, headerTop + kHeader - 6);
        Press(context, kTitleSettings, titleBox, [&] {
            Label(context, Title(), 21, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 40, headerTop, right - 30, headerTop + kHeader), ink, false);
        });
    } else
    Label(context, Title(), 21, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 40, headerTop, right - 30, headerTop + kHeader), ink, false);
    D2D1_RECT_F rescanKey = D2D1::RectF(right - 34, centerY - 17, right, centerY + 17);
    float angle = scanning ? float(std::fmod(FrameClock::Milliseconds() - spinStart, kSpinMs) / kSpinMs * 360) : 0;
    Press(context, kRescan, rescanKey, [&] { DrawScanIndicator(context, D2D1::Point2F(right - 17, centerY), 20, angle); });
}

void DetailPanel::DrawDetailRow(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& line, D2D1_RECT_F& box,
    bool& selected) {
    if (selected) {
        Com<ID2D1SolidColorBrush> white;
        context->CreateSolidColorBrush(material::OnFace(), white.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(box, line.height / 2, line.height / 2), white.Get());
    } else {
        material::Film(context, box, line.height / 2);
    }
    Label(context, (selected ? L"✓  " : L"") + line.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.left + 13, box.top, box.right - 13, box.bottom),
          selected ? material::OnInk() : ink, false);
}

void DetailPanel::DrawPhoneBox(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& line,
    D2D1_RECT_F& box) {
    material::Film(context, box, 18);
    float mid = (box.top + box.bottom) / 2;
    glyphs::Draw(context, "phone", ink, D2D1::Point2F(box.left + 13 + 14, mid), 28);
    float nameHeight = TextHeight(line.text, 14, DWRITE_FONT_WEIGHT_NORMAL, 300, 60), detailHeight = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 60);
    float wordsTop = mid - (nameHeight + detailHeight) / 2;
    Label(context, line.text, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.left + 55, wordsTop, box.right - 13, wordsTop + nameHeight), ink, false, true);
    Label(context, L"Windows에서 기기 선택 · 연결", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(box.left + 55, wordsTop + nameHeight, box.right - 13, wordsTop + nameHeight + detailHeight), soft, false, true);
}

void DetailPanel::DrawDetailLines(auto& lines) {
    lines.erase(std::remove_if(lines.begin(), lines.end(), [](const Line& line) { return line.kind == Row::Action && line.index < 0; }), lines.end());
    float top = 0;
    for (auto& line : lines) {
        top += line.before;
        line.top = top;
        top += line.height + line.after;
    }
}

void DetailPanel::DrawConnectedDevice(ID2D1DeviceContext*& context, D2D1_RECT_F& box) {
    // DetailWindow.Card(BatteryPill 140 x 40): radius 22, padding 13.
    material::Film(context, box, 22);
    bool connected = false;
    int level = BatteryLevel(connected);
    const float middle = (box.left + box.right) / 2;
    DrawBatteryPill(context, D2D1::RectF(middle - 70, box.top + 13, middle + 70, box.top + 13 + 40), level, connected);
    return;
}

bool DetailPanel::DrawCurrentOutput(ID2D1DeviceContext*& context) {
    currentBox = D2D1_RECT_F{};
    currentKey = 0;
    if (ReferenceOutput()) {
        DrawReferenceOutput(context);
        return true;
    }
    viewer.Bar(0);
    return false;
}

void DetailPanel::DrawConnectionBody(float& left, float& right, float& inner, D2D1_RECT_F& connectionView, float& listTop,
    float& listBottom) {
    left = connectionView.left;
    right = connectionView.right;
    inner = right - left;
    listTop = connectionView.top;
    listBottom = connectionView.bottom;
}

void DetailPanel::DrawLineAt(auto& line, D2D1_RECT_F& box, bool& whole) {
    if (whole && line.kind == Row::App && line.index == touchedApp) Current(box, 23, 200 + line.index);
    if (whole && line.kind == Row::Output && outputs[line.index].current) Current(box, 23, 100 + line.index);
    if (whole && line.kind == Row::Network && networks[line.index].connected) Current(box, 18, 400 + line.index);
    if (whole && line.kind == Row::Peer && peers[line.index].connected && currentKey == 0) Current(box, 18, 500 + line.index);
    if (whole && line.kind == Row::Choice && modeKnown && IsEqualGUID(modes[line.index].id, selectedMode) && (touchedPlanMode || currentKey == 0))
        Current(box, line.height / 2, 600 + line.index);
}

void DetailPanel::DrawSelectedLine(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& line, D2D1_RECT_F& box) {
    // A Windows performance mode: white with "✓" and dark words when selected, else the card face.
    bool selected = modeKnown && IsEqualGUID(modes[line.index].id, selectedMode);
    Press(context, kModes + line.index, box, [&] {
        DrawDetailRow(context, ink, line, box, selected);
    }, line.height / 2);
}

void DetailPanel::DrawIndexedLine(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& line,
    D2D1_RECT_F& box) {
    // BluetoothDeviceView: the device's glyph (27) on a 39 badge, white while connected; name over its state.
    const auto& peer = peers[line.index];
    peerRects.emplace_back(box, line.index);
    Press(context, kPeers + line.index, box, [&] {
        DrawPeerBox(context, ink, soft, box, peer);
    }, 18);
}

void DetailPanel::DrawConnectedNetwork(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& line,
    D2D1_RECT_F& box) {
    // WifiNetworkView: a 39 badge (white while connected) with the Wi-Fi glyph (29, generation and signal) in a 49
    // column, padding 12 10 14 10; the name (14, semibold when connected) over "연결됨 · Wi-Fi 6 · 보안" (11).
    const auto& network = networks[line.index];
    Press(context, kRows + line.index, box, [&] {
        DrawNetworkBox(context, ink, soft, box, network);
    });
}

void DetailPanel::MeasureDetailList(bool& connection, float& listBottom, float& listTop, auto& lines) {
    if (connection) {
        DrawDetailLines(lines);
    }
    listHeight = lines.empty() ? 0 : lines.back().top + lines.back().height + lines.back().after;
    viewHeight = listBottom - listTop;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, listHeight - viewHeight));
}

void DetailPanel::DrawConnectionRows(float& left, float& right, float& inner, bool& connection, D2D1_RECT_F& connectionView,
    float& listTop, float& listBottom) {
    if (connection) {
        DrawConnectionBody(left, right, inner, connectionView, listTop, listBottom);
    }
    peerRects.clear();
    appRects.assign(appVolumes.size(), D2D1_RECT_F{});
}

void DetailPanel::DrawConnectionPanel(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, float& centerY,
    float& headerTop, D2D1_RECT_F& backKey, bool& connection, D2D1_RECT_F& connectionView) {
    if (connection) connectionView = DrawReferenceConnection(context);
    // Motion.Reveal on the page's DockPanel: the header, the status line, then the list.
    if (!connection) RevealRow(context, 0, [&] {
        DrawDetailHeader(context, ink, left, right, centerY, headerTop, backKey);
    });
}

bool DetailPanel::DrawMediaRows(auto& line, ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_RECT_F& box) {
    switch (line.kind) {
    case Row::AppHint:
        Label(context, line.text, line.index == 0 ? 12.f : 13.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.left + 5, box.top, box.right - 5, box.bottom),
              OutputMuted(), true, true);
        break;
    case Row::App: {
        DrawVolumeBox(context, line, box);
        break;
    }
    case Row::Action:
        // Paint.Action: a pill card (Glass95 card and rim), 13 pt words 13 in.
        Press(context, line.index >= 0 ? line.index : kRadio, box, [&] {
            material::Card(context, box, line.height / 2);
            Label(context, line.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.left + 13, box.top, box.right - 13, box.bottom), ink, false);
        }, line.height / 2);
        break;
    case Row::Media: {
        DrawVolumeSlider(context, line, box);
        break;
    }
    case Row::Output: {
        const auto& output = outputs[line.index];
        bool current = output.current;
        // OutputIcons.Kind: earbuds and headphones get the headphones glyph, displays the computer, others volume.
        std::wstring lower = output.name;
        for (auto& c : lower) c = towlower(c);
        auto has = [&](const wchar_t* word) { return lower.find(word) != std::wstring::npos; };
        DrawBudsBox(context, line, box, output, current, has);
        break;
    }
    default: return false;
    }
    return true;
}

bool DetailPanel::DrawDeviceRows(auto& line, ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink,
    D2D1_RECT_F& box, bool& whole) {
    switch (line.kind) {
    case Row::Text:
        Label(context, line.text, line.textSize, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.left + 5, box.top + line.padTop, box.right - 5, box.bottom - line.padBottom), soft, true, true);
        break;
    case Row::Hotspot:
        // RadioAction's Instant Hotspot row: the phone glyph (28) in a 42 column, the name (14) and "Windows에서 기기
        // 선택 · 연결" (11).
        Press(context, kHotspot, box, [&] {
            DrawPhoneBox(context, ink, soft, line, box);
        }, 18);
        break;
    case Row::Battery: {
        DrawConnectedDevice(context, box);
        break;
    }
    case Row::Samsung: {
        DrawModeChoice(context, ink, box, whole);
        break;
    }
    case Row::Protect: {
        DrawProtection(context, ink, soft, box);
        break;
    }
    case Row::Choice: {
        DrawSelectedLine(context, ink, line, box);
        break;
    }
    case Row::Peer: {
        DrawIndexedLine(context, ink, soft, line, box);
        break;
    }
    case Row::Network: {
        DrawConnectedNetwork(context, ink, soft, line, box);
        break;
    }
    default: return false;
    }
    return true;
}

void DetailPanel::DrawVisibleLine(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& left,
    float& right, float& listTop, float& listBottom, auto& lines) {
    const size_t scrolled = SpotCount();
    const D2D1_RECT_F scrolledView = D2D1::RectF(0, listTop, width, listBottom);
    viewer.Begin(context, scrolledView, scroll, listHeight);
    firstCard = D2D1_RECT_F{};
    for (const auto& line : lines) {
        float top = listTop + line.top - scroll;
        D2D1_RECT_F box = D2D1::RectF(left, top, right, top + line.height);
        if (box.bottom < listTop || box.top > listBottom) continue;
        // Only what is wholly in view can be framed.
        bool whole = box.top >= listTop - 1 && box.bottom <= listBottom + 1;
        DrawLineAt(line, box, whole);
        if (firstCard.right <= 0 && line.kind != Row::Text && line.kind != Row::AppHint && box.top >= listTop && box.bottom <= listBottom) firstCard = box;
        if (!DrawMediaRows(line, context, ink, box) &&
            !DrawDeviceRows(line, context, soft, ink, box, whole)) {
            switch (line.kind) {
            case Row::Password: {
                DrawPasswordField(context, ink, line, box);
                break;
            }
            }
        }
    }
    viewer.End(context);
    ClipSpots(scrolled, scrolledView);
}

void DetailPanel::Content(ID2D1DeviceContext* context) {
    if (DrawCurrentOutput(context)) return;
    // The sound page is always dark (AudioOutputView.Ink / Muted).
    D2D1_COLOR_F ink = page == L"sound" ? OutputInk() : material::Text(), soft = page == L"sound" ? OutputMuted() : material::Muted();
    float left = kMargin, right = width - kMargin, inner = right - left;
    if (page == L"sound") DrawWash(context);
    // Header: back (34, glyph 18), the title 40 in (21 semibold), the re-scan key (34) at the right.
    float headerTop = kMargin, cy = headerTop + kHeader / 2;
    D2D1_RECT_F backKey = D2D1::RectF(left, cy - 17, left + 34, cy + 17);
    bool connection = ReferenceConnection();
    D2D1_RECT_F connectionView{};
    DrawConnectionPanel(context, ink, left, right, cy, headerTop, backKey, connection, connectionView);

    // The status line at the bottom (12, muted, wrapped; 10 above it, 5 in from the sides).
    float statusHeight = status.empty() ? 0 : TextHeight(status, 12, DWRITE_FONT_WEIGHT_NORMAL, inner - 10, 120);
    float statusTop = height - kMargin - statusHeight;
    if (!status.empty()) RevealRow(context, 1, [&] { Label(context, status, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 5, statusTop, right - 5, height - kMargin), soft, true, true); });

    float listTop = headerTop + kHeader + kHeaderGap, listBottom = statusTop - (status.empty() ? 0 : 10);
    DrawConnectionRows(left, right, inner, connection, connectionView, listTop, listBottom);
    auto lines = Lines(inner);
    MeasureDetailList(connection, listBottom, listTop, lines);
    RevealRow(context, 2, [&] {
        DrawVisibleLine(context, ink, soft, left, right, listTop, listBottom, lines);
    });
}

namespace {
struct PowerRead {
    std::vector<powermode::Choice> modes, plans;
    bool modeKnown = false;
    GUID selected{};
    samsung::State samsung;
};
// Kept past exit: a worker may still be answering then.
std::mutex& powerGate = *new std::mutex;
std::shared_ptr<const PowerRead>& powerLast = *new std::shared_ptr<const PowerRead>;

bool SamsungInstalled() {
    // The app list is a file of its own; a new install shows within five minutes.
    static std::atomic<ULONGLONG> looked{0};
    static std::atomic<bool> installed{false};
    if (looked == 0 || GetTickCount64() - looked > 300000) {
        bool found = false;
        for (const auto& app : LoadCatalog())
            if (app.appId.rfind(L"SAMSUNGELECTRONICSCO.LTD.SamsungSettings", 0) == 0) found = true;
        installed = found;
        looked = GetTickCount64();
    }
    return installed;
}

void ReadPower() {
    auto read = std::make_shared<PowerRead>();
    read->modes = powermode::Modes();
    read->modeKnown = powermode::ReadMode(read->selected);
    read->plans = powermode::Plans();
    read->samsung = samsung::Read(SamsungInstalled());
    std::lock_guard<std::mutex> lock(powerGate);
    powerLast = read;
}
}  // namespace

void DetailPanel::WarmPower() {
    {
        std::lock_guard<std::mutex> lock(powerGate);
        if (powerLast) return;
    }
    static std::atomic<bool> warming{false};
    if (warming.exchange(true)) return;
    background::Run("DetailPanel.WarmPower", [] {
        ReadPower();
        warming = false;
    });
}

void DetailPanel::TakePower() {
    std::shared_ptr<const PowerRead> read;
    {
        std::lock_guard<std::mutex> lock(powerGate);
        read = powerLast;
    }
    if (!read) return;
    powerKnown = true;
    modes = read->modes;
    modeKnown = read->modeKnown;
    selectedMode = read->selected;
    plans = read->plans;
    samsungState = read->samsung;
    if (!changingSamsung) samsungStatus = samsungState.stale ? samsungState.error : samsung::AccessMessage();
}

void DetailPanel::LoadPower() {
    if (powerReading) {
        powerAgain = true;  // something changed after that reading began
        return;
    }
    powerReading = true;
    HWND window = surface.Handle();
    background::Run("DetailPanel.LoadPower", [window] {
        ReadPower();
        PostMessageW(window, kPowerMessage, 0, 0);
    });
}

bool DetailPanel::PowerArrived() {
    powerReading = false;
    if (powerAgain) {
        powerAgain = false;
        LoadPower();
        return true;
    }
    if (page != L"power") return true;
    TakePower();
    if (std::exchange(askSamsung, false) && samsungState.available) {
        // Whether the Samsung service takes changes from here (CheckSamsungAccess).
        HWND window = surface.Handle();
        background::Run("DetailPanel.PowerArrived", [window] {
            samsung::Probe(false);
            PostMessageW(window, kSamsungMessage, 0, 0);
        });
    }
    if (surface.Visible()) Render();
    return true;
}

void DetailPanel::ChangeSamsung(int what, int value) {
    if (changingSamsung) return;
    changingSamsung = true;
    changedSamsung = what;
    status = what ? L"배터리 보호 설정을 적용하는 중…" : L"삼성 성능 모드를 적용하는 중…";
    // Samsung Settings takes the foreground for a moment when it opens; this page stays.
    keptBefore = std::exchange(keepOnDeactivate, true);
    Render();
    HWND window = surface.Handle();
    background::Run("DetailPanel.ChangeSamsung", [what, value, window] {
        auto* error = new std::wstring(what == 0 ? samsung::Set(value) : what == 1 ? samsung::SetProtection(value != 0) : samsung::SetLimit(value));
        if (!PostMessageW(window, kSamsungMessage, 1, reinterpret_cast<LPARAM>(error))) delete error;
    });
}

void DetailPanel::LoadOutputs() {
    outputs = AudioOutputs();
    ResetPresses();
}

void DetailPanel::ChooseOutput(int index) {
    // AudioOutputView: one switch at a time, with "출력 장치를 전환하는 중…" until Windows has taken it.
    if (switching || index < 0 || index >= int(outputs.size())) return;
    switching = true;
    status = L"출력 장치를 전환하는 중…";
    Render();
    std::wstring id = outputs[index].id;
    HWND window = surface.Handle();
    background::Run("DetailPanel.ChooseOutput", [id, window] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool done = SetAudioOutput(id);
        if (SUCCEEDED(com)) CoUninitialize();
        PostMessageW(window, kOutputMessage, done ? 1 : 0, 0);
    });
}

void DetailPanel::VolumeAt(float x) {
    float w = volumeRect.right - volumeRect.left;
    if (w <= 0 || !audio) return;
    volume = int(std::lround(std::clamp((x - volumeRect.left) / w, 0.f, 1.f) * 100));
    audio->SetVolume(volume);
    if (muted && volume > 0) audio->SetMuted(false);
    Render();
}

void DetailPanel::ShowApps(bool on) {
    if (page != L"sound" || appsPage == on) return;
    appsPage = on;
    scroll = 0;
    touchedApp = 0;
    draggedApp = -1;
    if (on) appVolumes = AppVolumes();
    else LoadOutputs();
    volumeRect = D2D1_RECT_F{};
    ResetPresses();
    // Another list in the same panel: the ring makes it, from the button that asked for it.
    // Both pages share the output sheet. Replacing its HWND bounds here resets the
    // origin of a completed Fluid unfold while the composition visual stays in place.
    Recreate(PressedPoint());
    Render();
}

void DetailPanel::AppVolumeAt(float x) {
    if (draggedApp < 0 || draggedApp >= int(appVolumes.size()) || draggedApp >= int(appRects.size())) return;
    D2D1_RECT_F rect = appRects[draggedApp];
    float level = std::clamp((x - rect.left) / std::max(1.f, rect.right - rect.left), 0.f, 1.f);
    // Moving the slider of a muted app brings its sound back.
    AppVolume& app = appVolumes[draggedApp];
    app.Apply(level, level > 0 ? false : app.muted);
    Render();
}

bool DetailPanel::SolidPlate(D2D1_COLOR_F& colour) const {
    if (ReferenceOutput()) {
        return false;
    }
    if (page != L"sound") return false;
    colour = D2D1::ColorF(colour::kOutputGround, blurEnabled ? 0xF2 / 255.f : 1.f);
    return true;
}

void DetailPanel::UpdateCover(ID2D1DeviceContext* context) {
    if (coverSource.Get() != media.cover.Get() || coverContext != context) {
        coverSource = media.cover;
        coverContext = context;
        coverBitmap.Reset();
        if (media.cover) context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(coverBitmap.Put()));
    }
}

void DetailPanel::DrawWash(ID2D1DeviceContext* context) {
    // The sound page's top: the cover blurred on 96px, fading down the first 260 units.
    // Cache the blurred offscreen bitmap so repaints skip the Gaussian blur unless cover/size/context changes.
    UpdateCover(context);
    if (!media.active || !coverBitmap) {
        washBitmap.Reset();
        washSource.Reset();
        washContext = nullptr;
        return;
    }
    const float washH = std::min(height, 260.f);
    D2D1_RECT_F area = D2D1::RectF(0, 0, width, washH);
    if (!washBitmap || washSource.Get() != coverSource.Get() || washContext != context ||
        washWidth != width || washHeight != washH) {
        washBitmap.Reset();
        washSource = coverSource;
        washContext = context;
        washWidth = width;
        washHeight = washH;
        Com<ID2D1BitmapRenderTarget> compatible;
        if (SUCCEEDED(context->CreateCompatibleRenderTarget(D2D1::SizeF(width, washH), compatible.Put()))) {
            Com<ID2D1DeviceContext> offscreen;
            if (SUCCEEDED(compatible->QueryInterface(IID_PPV_ARGS(offscreen.Put())))) {
                static const CLSID kGaussianBlur = {0x1FEB6D69, 0x2FE6, 0x4AC9, {0x8C, 0x58, 0x1D, 0x7F, 0x93, 0xE7, 0xA6, 0xA5}};
                Com<ID2D1Effect> blur;
                Com<ID2D1Bitmap> offCover;
                if (SUCCEEDED(offscreen->CreateBitmapFromWicBitmap(coverSource.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(offCover.Put()))) &&
                    SUCCEEDED(offscreen->CreateEffect(kGaussianBlur, blur.Put()))) {
                    D2D1_SIZE_F size = offCover->GetSize();
                    float deviation = 16.f / 3 * std::max(size.width, size.height) / 96;
                    blur->SetValue(0, D2D1_PROPERTY_TYPE_FLOAT, reinterpret_cast<const BYTE*>(&deviation), sizeof(deviation));
                    UINT32 hard = 1;  // D2D1_BORDER_MODE_HARD: the edges stay opaque
                    blur->SetValue(2, D2D1_PROPERTY_TYPE_ENUM, reinterpret_cast<const BYTE*>(&hard), sizeof(hard));
                    blur->SetInput(0, offCover.Get());
                    offscreen->BeginDraw();
                    offscreen->Clear(D2D1::ColorF(0, 0));
                    float scale = std::max(area.right / size.width, area.bottom / size.height);
                    offscreen->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                                            D2D1::Matrix3x2F::Translation((area.right - size.width * scale) / 2, (area.bottom - size.height * scale) / 2));
                    offscreen->DrawImage(blur.Get(), D2D1_INTERPOLATION_MODE_LINEAR);
                    if (SUCCEEDED(offscreen->EndDraw())) compatible->GetBitmap(washBitmap.Put());
                }
            }
        }
    }
    if (!washBitmap) return;
    Com<ID2D1RoundedRectangleGeometry> corners;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(D2D1::RectF(0, 0, width, height), kRadius, kRadius), corners.Put());
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour::kWhite, 170 / 255.f)}, {1.f, D2D1::ColorF(colour::kWhite, 0 / 255.f)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> fade;
    collection = gradient::Stops(context, stops, 2);
    if (collection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, area.bottom)), collection.Get(), fade.Put());
    context->PushLayer(D2D1::LayerParameters1(area, corners.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .45f, fade.Get()), nullptr);
    context->DrawBitmap(washBitmap.Get(), area, 1.f, D2D1_INTERPOLATION_MODE_LINEAR);
    context->PopLayer();
}

bool DetailPanel::ReleaseDetailPointer(UINT& message, float& x) {
    if (draggedApp >= 0) {
        if (message != WM_MOUSEMOVE && message != WM_LBUTTONUP) return false;
        AppVolumeAt(x);
        if (message == WM_LBUTTONUP) {
            draggedApp = -1;
            if (GetCapture() == surface.Handle()) ReleaseCapture();
        }
        return true;
    }
    if (!dragging) return false;
    if (message == WM_MOUSEMOVE) {
        VolumeAt(x);
        return true;
    }
    if (message == WM_LBUTTONUP) {
        VolumeAt(x);
        dragging = false;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        return true;
    }
    return false;
}

bool DetailPanel::Pointer(UINT message, float x, float y) {
    if (message == WM_CANCELMODE) {
        draggedApp = -1;
        dragging = false;
        return true;
    }
    if (message == WM_LBUTTONDOWN) {
        if (appsPage) {
            for (size_t i = 0; i < appRects.size(); ++i) {
                const D2D1_RECT_F& rect = appRects[i];
                if (x < rect.left || x >= rect.right || y < rect.top || y >= rect.bottom) continue;
                draggedApp = int(i);
                touchedApp = int(i);
                SetCapture(surface.Handle());
                AppVolumeAt(x);
                return true;
            }
            return false;
        }
        if (page == L"sound" && x >= volumeRect.left && x < volumeRect.right && y >= volumeRect.top && y < volumeRect.bottom) {
            dragging = true;
            SetCapture(surface.Handle());
            VolumeAt(x);
            return true;
        }
        return false;
    }
    return ReleaseDetailPointer(message, x);
}

void DetailPanel::SelectPeer(int index, bool menu) {
    // DetailWindow.SelectBluetooth: a registered device connects, or disconnects when connected; its menu (right click)
    // offers Windows' own management and removal; a new device pairs.
    if (index < 0 || index >= int(peers.size()) || peerActions > 0) return;
    BluetoothPeer peer = peers[index];
    HWND window = surface.Handle();
    int kind = 0;  // 0 link, 1 pair or remove
    if (peer.paired && menu) {
        POINT at;
        GetCursorPos(&at);
        int choice = glass_menu::Run({{1, L"Windows에서 연결 관리"}, {2, L"등록된 기기 제거…"}}, at);
        if (choice == 1) {
            Close();
            shell::Open(L"ms-settings:bluetooth");
            return;
        }
        if (choice != 2) return;
        std::wstring question = peer.name + L" 기기의 등록을 해제할까요? 다시 사용하려면 페어링해야 합니다.";
        if (MessageBoxW(window, question.c_str(), L"기기 제거", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        kind = 1;
    } else if (!peer.paired) {
        kind = 1;
        status = L"페어링 중…";
    } else {
        status = peer.connected ? L"연결 끊는 중…" : L"연결 중…";
    }
    ++peerActions;
    Render();
    background::Run("DetailPanel.SelectPeer", [peer, kind, window] {
        auto* text = new std::wstring(kind == 1 ? PairBluetooth(peer.address, peer.paired, window) : SetBluetoothLink(peer.address, !peer.connected));
        if (!PostMessageW(window, kLinkMessage, kind, reinterpret_cast<LPARAM>(text))) delete text;
    });
}

void DetailPanel::ChoosePlan(size_t index) {
    if (index < plans.size()) {
        if (!powermode::SetPlan(plans[index].id)) status = L"전원 관리 옵션을 바꾸지 못했습니다.";
        else
            for (size_t i = 0; i < plans.size(); ++i) plans[i].current = i == index;
        LoadPower();
        Render();
    }
}

bool DetailPanel::PressChoice(int& id) {
    if (id >= kAppMutes) {
        size_t index = id - kAppMutes;
        if (index < appVolumes.size()) {
            touchedApp = int(index);
            appVolumes[index].Apply(appVolumes[index].level, !appVolumes[index].muted);
            Render();
        }
        return true;
    }
    if (id >= kPlans) {
        size_t index = id - kPlans;
        ChoosePlan(index);
        return true;
    }
    if (id >= kModes) {
        size_t index = id - kModes;
        if (index < modes.size()) {
            touchedPlanMode = true;
            bool applied = powermode::SetMode(modes[index].id);
            if (applied) selectedMode = modes[index].id;
            status = applied ? L"Windows 성능 모드를 적용했습니다."
                             : L"성능 모드를 변경하지 못했습니다: Windows가 선택한 모드를 적용하지 못했습니다. 현재 전원 관리 옵션을 확인해 주세요.";
            LoadPower();
            Render();
        }
        return true;
    }
    if (id >= kLimits) {
        if (samsungState.protection.on) ChangeSamsung(2, 50 + (id - kLimits) * 10);
        return true;
    }
    if (id >= kSamsungModes) {
        touchedPlanMode = false;
        ChangeSamsung(0, id - kSamsungModes);
        return true;
    }
    return false;
}

bool DetailPanel::SelectDevice(int& id) {
    if (id >= kPeers) {
        SelectPeer(id - kPeers, false);
        return true;
    }
    if (id >= kOutputs) {
        ChooseOutput(id - kOutputs);
        return true;
    }
    if (id >= kRows) {
        Select(id - kRows);
        return true;
    }
    return false;
}

bool DetailPanel::HandleDetailNavigation(int& id) {
    switch (id) {
    case kTitleSettings: {
        std::wstring uri = SettingsUri();
        Close();
        if (!uri.empty()) shell::Open(uri);
        break;
    }
    case kBack:
        if (appsPage) ShowApps(false);
        else if (ReturnHome()) break;
        else if (FromActivity()) Close();
        else if (back) back();
        else Close();
        break;
    case kRescan:
        if (appsPage) appVolumes = AppVolumes();
        else if (page == L"sound") LoadOutputs();
        else Rescan();
        Render();
        break;
    case kRadio:
        ToggleRadio();
        break;
    case kSystemSettings:
        Close();
        shell::Open(page == L"wifi" ? L"ms-settings:network-wifi" : L"ms-settings:bluetooth");
        break;
    default: return false;
    }
    return true;
}

bool DetailPanel::HandleDetailAction(int& id) {
    switch (id) {
    case kHotspot:
        Close();
        shell::Open(L"ms-availablenetworks:");
        break;
    case kPasswordBox:
        password.Focus(surface.Handle(), true);
        Render();
        break;
    case kMediaPlay:
        if (session) session->PlayPause();
        break;
    case kMediaApp:
        if (!media.appId.empty()) {
            Close();
            MediaCard::OpenApp(media.appId);
        }
        break;
    case kSamsungOpen:
        Close();
        samsung::Open();
        break;
    case kProtect:
        ChangeSamsung(1, !samsungState.protection.on);
        break;
    case kProtectOpen:
        Close();
        shell::Open(L"samsungsettings15:-Go-ProtectBattery");
        break;
    case kMute:
        if (audio) audio->SetMuted(!muted);
        break;
    case kAppVolumes:
        ShowApps(true);
        break;
    default: return false;
    }
    return true;
}

void DetailPanel::Pressed(int id) {
    if (PressChoice(id)) return;
    if (SelectDevice(id)) return;
    if (!HandleDetailNavigation(id) &&
        !HandleDetailAction(id)) {
        switch (id) {
        case kPasswordConnect:
            Connect(asking, password.Committed());
            break;
        default:
            break;
        }
    }
}

bool DetailPanel::Back() {
    if (appsPage) {
        ShowApps(false);
        return true;
    }
    // Escape closes the password card first.
    if (asking >= 0) {
        asking = -1;
        password.Focus(surface.Handle(), false);
        password.Clear();
        ResetPresses();
        Render();
        return true;
    }
    return ReturnHome();
}

void DetailPanel::Wheel(int delta) {
    scroll = std::clamp(scroll - delta / 120.f * 48, 0.f, std::max(0.f, listHeight - viewHeight));
    Render();
}

bool DetailPanel::CompletePeerScan(LPARAM& lParam) {
    if (!scan || reinterpret_cast<Scan*>(lParam) != scan.get()) return true;  // an older scan
    auto done = scan;
    scan.reset();
    scanning = false;
    frame_timer::Stop(surface.Handle(), kSpinTimer);
    if (done->cancel) return true;
    if (done->bluetooth) {
        peers = std::move(done->peers.devices);
        Log("bluetooth", "devices " + std::to_string(peers.size()) + (done->peers.notice.empty() ? "" : " (notice)"));
        status = !done->peers.notice.empty() ? done->peers.notice
                 : peers.empty()             ? L"주변 기기를 찾지 못했습니다. 기기의 페어링 모드를 켜고 다시 검색해 주세요."
                                             : L"새 기기를 눌러 페어링합니다. 등록된 기기는 메뉴에서 연결 관리 또는 제거를 선택할 수 있습니다.";
        ResetPresses();
        Render();
        return true;
    }
    networks = std::move(done->result.networks);
    if (asking >= int(networks.size())) asking = -1;
    status = !done->result.notice.empty() ? done->result.notice
             : networks.empty()           ? L"사용 가능한 네트워크가 없습니다. Wi-Fi 상태를 확인해 주세요."
                                          : L"저장된 네트워크는 바로 연결합니다. 새 네트워크는 비밀번호를 입력해 연결할 수 있습니다.";
    ResetPresses();
    Render();
    return true;
}

bool DetailPanel::HandleConnectionError(LPARAM& lParam) {
    std::unique_ptr<std::wstring> error(reinterpret_cast<std::wstring*>(lParam));
    if (error && !error->empty()) {
        status = *error;
        Render();
        return true;
    }
    // DetailWindow.Connect: the list comes again 1.5 s later.
    SetTimer(surface.Handle(), kReloadTimer, 1500, nullptr);
    return true;
}

bool DetailPanel::RefreshPowerDetails() {
    if (!surface.Visible() || page != L"power") {
        KillTimer(surface.Handle(), kTickTimer);
    } else if (!changingSamsung && !powerReading) {
        LoadPower();  // drawn when it arrives
    }
    return true;
}

bool DetailPanel::HandlePowerError(WPARAM& wParam, LPARAM& lParam) {
    if (wParam == 1) {
        std::unique_ptr<std::wstring> error(reinterpret_cast<std::wstring*>(lParam));
        changingSamsung = false;
        keepOnDeactivate = keptBefore;
        if (surface.Visible() && GetForegroundWindow() != surface.Handle()) SetForegroundWindow(surface.Handle());
        status = error && !error->empty() ? *error : changedSamsung ? L"배터리 보호 설정을 바꿨습니다." : L"삼성 성능 모드를 적용했습니다.";
    }
    if (page == L"power") LoadPower();
    if (surface.Visible()) Render();
    return true;
}

bool DetailPanel::ShowPeerActions(WPARAM& wParam, LPARAM& lParam) {
    std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
    peerActions = std::max(0, peerActions - 1);
    if (text) status = *text;
    Render();
    // A link change takes the device a moment (C# waits 1.8 s); a pairing is read again at once.
    SetTimer(surface.Handle(), kReloadTimer, wParam == 0 ? 1800 : 1, nullptr);
    return true;
}

bool DetailPanel::ResolveVolumeHit(LPARAM& lParam) {
    float scale = surface.Scale(), x = GET_X_LPARAM(lParam) / scale, y = GET_Y_LPARAM(lParam) / scale - originY;
    for (const auto& [rect, index] : peerRects)
        if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom && peers[index].paired) {
            SelectPeer(index, true);
            return true;
        }
    return false;
}

std::optional<bool> DetailPanel::HandleDetailVisibility(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_SHOWWINDOW:
        if(wParam && expandedHomeRoute && !holdingHomeSource){holdingHomeSource=true;if(homeSourceOwnership)homeSourceOwnership(true);}
        if(!wParam && holdingHomeSource){holdingHomeSource=false;if(homeSourceOwnership)homeSourceOwnership(false);}
        if (!wParam) {
            session.reset();
            media = {};
            coverSource.Reset();
            coverBitmap.Reset();
            washBitmap.Reset();
            washSource.Reset();
            washContext = nullptr;
            coverContext = nullptr;
            appVolumes.clear();
            outputs.clear();
            KillTimer(surface.Handle(), kBlinkTimer);
            KillTimer(surface.Handle(), kReloadTimer);
            frame_timer::Stop(surface.Handle(), kSpinTimer);
        }
        if (!wParam && scan) {
            // DetailWindow: hiding the page stops its scan.
            scan->cancel = true;
            scanning = false;
            frame_timer::Stop(surface.Handle(), kSpinTimer);
        }
        return false;
    }
    return std::nullopt;
}

std::optional<bool> DetailPanel::HandleScanResult(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case WM_TIMER:
        if (wParam == kSpinTimer) {
            if (!scanning || !surface.Visible() || HasLoadingClock()) frame_timer::Stop(surface.Handle(), kSpinTimer);
            else if (!FrameClock::Instance().Running(this)) Render();
            return true;
        }
        if (wParam == kTickTimer) {
            return RefreshPowerDetails();
        }
        if (wParam == kReloadTimer) {
            KillTimer(surface.Handle(), kReloadTimer);
            if (surface.Visible()) Rescan();
            return true;
        }
        if (wParam == kBlinkTimer) {
            if (!password.Focused() || !surface.Visible()) KillTimer(surface.Handle(), kBlinkTimer);
            else Render();
            return true;
        }
        return false;
    case kScanMessage: {
        return CompletePeerScan(lParam);
    }
    case kConnectMessage: {
        return HandleConnectionError(lParam);
    }
    case kPowerMessage: {
        return PowerArrived();
    }
    case kSamsungMessage: {
        return HandlePowerError(wParam, lParam);
    }
    }
    return std::nullopt;
}

std::optional<bool> DetailPanel::HandleOutputEvent(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case kLinkMessage: {
        return ShowPeerActions(wParam, lParam);
    }
    case WM_RBUTTONUP: {
        return ResolveVolumeHit(lParam);
    }
    case kOutputMessage:
        switching = false;
        status = wParam ? L"" : L"출력 장치를 바꾸지 못했습니다.";
        if (audio) audio->Rebind();
        if (audio) audio->Read(volume, muted);
        LoadOutputs();
        if (surface.Visible()) Render();
        return true;
    case AudioWatcher::kVolumeMessage:
        if (!dragging) {
            volume = int(wParam);
            muted = lParam != 0;
        }
        if (surface.Visible() && !dragging) Render();
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        if (page == L"sound" && surface.Visible() && !switching) {
            LoadOutputs();
            Render();
        }
        return true;
    }
    return std::nullopt;
}

bool DetailPanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (auto handled = HandleDetailVisibility(message, w)) return *handled;
    if (auto handled = HandleScanResult(message, w, l)) return *handled;
    if (auto handled = HandleOutputEvent(message, w, l)) return *handled;
    switch (message) {
    case MediaSession::kMediaMessage:
        if (session) media = session->Read();
        if (surface.Visible() && page == L"sound") {
            ResetPresses();
            Render();
        }
        return true;
    case Radios::kRadioMessage:
        if (radios) radio = radios->Read();
        if (surface.Visible()) {
            Render();
            if (page == L"wifi" && radio.wifiOn) SetTimer(surface.Handle(), kReloadTimer, 1500, nullptr);
        }
        return true;
    case WM_KEYDOWN:
        if (asking >= 0 && password.Focused() && w == VK_RETURN && !password.Composing()) {
            Connect(asking, password.Committed());
            return true;
        }
        [[fallthrough]];
    default:
        if (asking >= 0 && password.Focused()) return password.Message(surface.Handle(), message, w, l, result);
        return false;
    }
}

}  // namespace otb
