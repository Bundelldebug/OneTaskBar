#pragma once
#include <optional>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "system/AppVolumes.h"
#include "system/AudioOutputs.h"
#include "system/BluetoothDevices.h"
#include "system/MediaSession.h"
#include "system/PowerMode.h"
#include "system/SamsungPerformance.h"
#include "system/Radios.h"
#include "system/WifiScan.h"
#include "ui/TextField.h"
#include "ui/ScrollView.h"

namespace otb {

// The quick settings pages (C# DetailWindow, UI 9.5 non-Dex): a 380 x 540 glass panel where quick settings was, with
// a back key, the page's name (21 semibold) and the re-scan key over a scrolled list, and a status line under it.
// Wi-Fi: Instant Hotspot (with Phone Link), "Wi-Fi 끄기 / 켜기", the scanned networks (connect, disconnect, or a
// password card for a new secured one).
class AudioWatcher;

class DetailPanel : public LauncherPanel {
public:
    // Reads what the power page shows ahead of its opening, on a worker.
    static void WarmPower();
    DetailPanel();
    ~DetailPanel() override;
    // From quick settings the page takes its outline over (PanelMorph.Replace); `from` is that panel.
    // --panel-probe: the app volume list, or the frame going to another row of it. Changes nothing.
    void ProbeApps(int row) {
        if (row < 0) {
            ShowApps(true);
            return;
        }
        touchedApp = row;
        Render();
    }
    void OpenPage(const std::wstring& page, LauncherPanel* from = nullptr);
    std::function<void(bool)> homeSourceOwnership;
    std::function<void(const RECT&)> homeFootprintChanged;
    void OpenHomePage(const std::wstring& name,const RECT& anchor,std::function<void()> returnHome);
    void OpenOutput(const Bud& source);
    // Start's media card: Start's outline changes into the sound page where Start stands; back changes it into Start again.
    void OpenFromStart(LauncherPanel& start, std::function<void()> returnStart);
    bool OverStart() const { return startRoute && Visible(); }
    static bool CheckActivityOutput();
    static bool CheckHomeReturn();
    static bool CheckHomeGeometry(const RECT& source,const std::wstring& name,std::string& report,
                                  std::function<void(bool)> ownership={},
                                  std::function<bool(const RECT&)> outline={});
    // The back key: quick settings comes back (taking this page's outline over).
    std::function<void()> back;
    // The sound page's per-app volume list; back returns to the outputs.
    void ShowApps(bool on);

private:
    enum Hot : int { kBack = 1, kRescan, kRadio, kHotspot, kPasswordBox, kPasswordConnect, kMediaApp, kMediaPlay, kMute, kVolume, kAppVolumes, kSamsungOpen, kSystemSettings, kTitleSettings, kProtect, kProtectOpen, kRows = 100, kOutputs = 300, kPeers = 500, kSamsungModes = 600, kLimits = 650, kModes = 700, kPlans = 800, kAppMutes = 900 };
    enum class Row { Action, Text, Network, Hotspot, Password, Media, Output, Peer, Battery, Samsung, Protect, Choice, AppHint, App };
    struct Line {
        Row kind;
        std::wstring text;
        int index = -1;  // the network
        float top = 0, height = 0, before = 0, after = 0;
        float textSize = 12, padTop = 10, padBottom = 10;  // Text rows: DetailWindow.Text is 12 with 10 above and below
    };

    void Load() override;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    bool ReferenceConnection() const;
    D2D1_RECT_F DrawReferenceConnection(ID2D1DeviceContext* context);
    bool ReferenceOutput() const;
    void DrawReferenceOutput(ID2D1DeviceContext* context);
    void UpdateCover(ID2D1DeviceContext* context);
    Com<ID2D1SolidColorBrush> outputBrush;
    ID2D1DeviceContext* outputContext = nullptr;
    friend struct ReferenceUiChecks;
    friend struct FeatureChecks;
    // The ring waits for a scan and becomes the first card of the list.
    D2D1_RECT_F firstCard{};
    D2D1_RECT_F currentBox{};
    float currentCorner = 23;
    int currentKey = 0, touchedApp = 0;
    bool touchedPlanMode = false;  // the Windows mode was chosen last, not the Samsung one
    void Current(const D2D1_RECT_F& box, float corner, int key);
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        bool current = currentBox.right > currentBox.left;
        box = current ? currentBox : firstCard;
        corner = std::min(current ? currentCorner : 23.f, (box.bottom - box.top) / 2);
        return true;
    }
    // The frame stays on what is current: the output in use, the app last turned, the mode or network in effect.
    bool KeepsFocus() const override { return currentBox.right > currentBox.left; }
    int FocusKey() const override { return currentKey; }
    bool FluidLoading() const override { return scanning; }
    void Pressed(int id) override;
    bool Plain(int id) const override { return id == kPasswordBox || id == kVolume; }
    // C# DetailWindow's sound page (not Dex): AudioOutputView.Glass / Solid, dark whatever the theme.
    bool SolidPlate(D2D1_COLOR_F& colour) const override;    bool Pointer(UINT message, float x, float y) override;
    bool Back() override;
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;

    std::wstring Title() const;
    std::vector<Line> Lines(float inner) const;
    void Rescan();
    void Select(int index);
    void Connect(int index, const std::wstring& password);
    void ToggleRadio();
    void SelectPeer(int index, bool menu);
    void LoadPower();
    void TakePower();
    bool PowerArrived();
    // what: 0 the performance mode, 1 battery protection, 2 its limit
    void ChangeSamsung(int what, int value);
    void LoadOutputs();
    void ChooseOutput(int index);
    void DrawWash(ID2D1DeviceContext* context);
    void VolumeAt(float x);
    bool Wireless() const { return page == L"wifi" || page == L"bluetooth"; }

    std::function<void()> homeReturn;
    bool ReturnHome();
    bool startRoute = false;
    float startHeight = 0;
    std::function<void()> startReturn;
    void LeaveStartRoute();
    bool expandedHomeRoute=false,holdingHomeSource=false;
    bool FromExpandedHome()const override{return expandedHomeRoute;}
    void StatusFaceVisible(const RECT&, const RECT& visible) override {
        if(expandedHomeRoute && homeFootprintChanged)homeFootprintChanged(visible);
    }
    std::wstring page;
    std::wstring status;
    std::unique_ptr<Radios> radios;
    Radios::State radio;
    bool hotspot = false;  // Phone Link is installed

    // Scans run on a worker; a newer scan or hiding the panel cancels the older one.
    struct Scan;
    std::shared_ptr<Scan> scan;
    bool scanning = false;
    double spinStart = 0;  // FrameClock::Milliseconds
    static constexpr double kSpinMs = 850;
    std::vector<WifiNetwork> networks;
    std::vector<BluetoothPeer> peers;
    std::vector<std::pair<D2D1_RECT_F, int>> peerRects;  // where each device row was drawn, for the right-click menu
    int peerActions = 0;
    // The power page: the Windows performance modes and plans, Samsung'"'"'s performance mode.
    std::vector<powermode::Choice> modes, plans;
    bool modeKnown = false, changingSamsung = false, keptBefore = false;
    int changedSamsung = 0;
    GUID selectedMode{};
    samsung::State samsungState;
    // The selections are read on a worker (the power service takes 45 to 100 ms); powerKnown is false until the first answer.
    bool powerKnown = false, powerReading = false, powerAgain = false, askSamsung = false;
    std::wstring samsungStatus;
    int asking = -1;  // the network whose password card is open
    TextField password{64};
    float scroll = 0, listHeight = 0, viewHeight = 0;
    ScrollView viewer;
    // The sound page: the outputs, the current one's volume, what plays (and its cover, blurred behind the top).
    std::vector<OutputDevice> outputs;
    bool switching = false, dragging = false;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<MediaSession> session;
    MediaSession::State media;
    int volume = 0;
    bool muted = false;
    bool appsPage = false;
    bool blurEnabled = true;
    // the Windows Settings page for this page's title.
    std::wstring SettingsUri() const {
        if (appsPage) return L"ms-settings:apps-volume";
        if (page == L"wifi") return L"ms-settings:network-wifi";
        if (page == L"bluetooth") return L"ms-settings:bluetooth";
        if (page == L"sound") return L"ms-settings:sound";
        if (page == L"power") return L"ms-settings:batterysaver";
        if (page == L"display" || page == L"brightness") return L"ms-settings:display";
        return L"";
    }
    std::vector<AppVolume> appVolumes;
    std::vector<D2D1_RECT_F> appRects;  // each app's slider
    int draggedApp = -1;
    void AppVolumeAt(float x);
    D2D1_RECT_F volumeRect{};
    Com<ID2D1Bitmap> coverBitmap;
    Com<IWICBitmapSource> coverSource;
    ID2D1DeviceContext* coverContext = nullptr;
    Com<ID2D1Bitmap> washBitmap;
    Com<IWICBitmapSource> washSource;
    ID2D1DeviceContext* washContext = nullptr;
    float washWidth = 0, washHeight = 0;

    static void CheckOutputSource(auto& check, auto& pump, auto& detail, auto& source, RECT& origin,
        RECT& panel);
    static bool CheckStaleLease(bool& passed, auto& checks, auto& check, auto& original);
    static void SetOutputFixture(auto& original);
    static void CheckBottomOutput(auto& check, auto& pump, auto& detail, int& quickBack, auto& source,
        RECT& origin, RECT& panel);
    static void CheckOwnOutput(auto& check, auto& pump);
    void DrawOutputSummary(ID2D1DeviceContext*& context, auto& fill, auto& ink, auto& soft,
        const D2D1_RECT_F& card);
    void DrawOutputSlider(ID2D1DeviceContext*& context, auto& fill, auto& ink, auto& soft,
        const D2D1_RECT_F& view, size_t& index, auto& output, const D2D1_RECT_F& row);
    void DrawOutputList(ID2D1DeviceContext*& context, auto& fill, auto& ink, auto& soft,
        const D2D1_RECT_F& card, const D2D1_RECT_F& view);
    bool PressChoice(int& id);
    void ChoosePlan(size_t index);
    bool SelectDevice(int& id);
    bool CompletePeerScan(LPARAM& lParam);
    bool HandleConnectionError(LPARAM& lParam);
    bool RefreshPowerDetails();
    bool HandlePowerError(WPARAM& wParam, LPARAM& lParam);
    bool ShowPeerActions(WPARAM& wParam, LPARAM& lParam);
    bool ResolveVolumeHit(LPARAM& lParam);
    static void CheckHomeFrame(auto& page, RECT& lastPublished, auto& aligned, RECT& frame, bool& passed);
    void LoadSamsungApp(const HWND& window);
    void AddLevelText(float& actionHeight, auto& add, auto& text) const;
    void MeasureDetailCard(auto& lines, float& actionHeight, auto& add) const;
    void AddOutputRows(float& inner, float& actionHeight, auto& add) const;
    void AddRegisteredPeers(float& inner, float& actionHeight, auto& add) const;
    std::vector<DetailPanel::Line> AddWifiRows(float& inner, auto& lines, float& actionHeight, auto& add) const;
    void DrawBudsBox(ID2D1DeviceContext*& context, auto& line, D2D1_RECT_F& box, auto& output, bool& current,
        auto& has);
    void DrawVolumeBox(ID2D1DeviceContext*& context, auto& line, D2D1_RECT_F& box);
    void DrawNetworkBox(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, D2D1_RECT_F& box,
        auto& network);
    void DrawModeChoice(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_RECT_F& box, bool& whole);
    void DrawProtection(ID2D1DeviceContext* context, D2D1_COLOR_F ink, D2D1_COLOR_F soft, const D2D1_RECT_F& box);
    void DrawPasswordField(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& line, D2D1_RECT_F& box);
    void DrawPeerBox(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, D2D1_RECT_F& box,
        auto& peer);
    void DrawVolumeSlider(ID2D1DeviceContext*& context, auto& line, D2D1_RECT_F& box);
    void DrawDetailHeader(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, float& centerY,
        float& headerTop, D2D1_RECT_F& backKey);
    void DrawDetailRow(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& line, D2D1_RECT_F& box, bool& selected);
    void DrawPhoneBox(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& line,
        D2D1_RECT_F& box);
    void DrawDetailLines(auto& lines);
    void DrawConnectedDevice(ID2D1DeviceContext*& context, D2D1_RECT_F& box);
    bool DrawCurrentOutput(ID2D1DeviceContext*& context);
    void DrawConnectionBody(float& left, float& right, float& inner, D2D1_RECT_F& connectionView, float& listTop,
        float& listBottom);
    void DrawLineAt(auto& line, D2D1_RECT_F& box, bool& whole);
    void DrawSelectedLine(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& line, D2D1_RECT_F& box);
    void DrawIndexedLine(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& line,
        D2D1_RECT_F& box);
    void DrawConnectedNetwork(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, auto& line,
        D2D1_RECT_F& box);
    void MeasureDetailList(bool& connection, float& listBottom, float& listTop, auto& lines);
    void DrawConnectionRows(float& left, float& right, float& inner, bool& connection, D2D1_RECT_F& connectionView,
        float& listTop, float& listBottom);
    void DrawConnectionPanel(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, float& left, float& right, float& centerY,
        float& headerTop, D2D1_RECT_F& backKey, bool& connection, D2D1_RECT_F& connectionView);
    bool ReleaseDetailPointer(UINT& message, float& x);
    void DrawRescanControl(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink);
    bool HandleDetailNavigation(int& id);
    bool HandleDetailAction(int& id);
    std::optional<bool> HandleDetailVisibility(UINT& message, WPARAM& wParam);
    std::optional<bool> HandleScanResult(UINT& message, WPARAM& wParam, LPARAM& lParam);
    std::optional<bool> HandleOutputEvent(UINT& message, WPARAM& wParam, LPARAM& lParam);
    bool DrawMediaRows(auto& line, ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_RECT_F& box);
    bool DrawDeviceRows(auto& line, ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink,
        D2D1_RECT_F& box, bool& whole);
    void DrawVisibleLine(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, D2D1_COLOR_F& soft, float& left, float& right,
        float& listTop, float& listBottom, auto& lines);
};

}  // namespace otb
