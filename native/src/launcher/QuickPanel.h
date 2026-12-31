#pragma once
#include <optional>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "dock/CompanionHomeId.h"
#include "launcher/QuickModel.h"
#include "system/DoNotDisturb.h"
#include "system/MediaSession.h"
#include "system/Radios.h"
#include "system/WifiWatcher.h"
#include "system/LinkedApps.h"
#include "ui/MediaCard.h"
#include "ui/TextField.h"
#include "ui/ScrollView.h"
#include "ui/Style.h"
#include "ui/BudsSymbol.h"

namespace otb {

class AudioWatcher;
class Brightness;

// The native quick settings (the C# QuickWindow with QuickGridSurface, UI 9.5, non-Dex): a 380 x 650 glass panel
// above the status pill. The clock (seconds) and date with the Samsung settings, power and One TaskBar keys; the
// widget board of the C# layout (QuickModel: four columns, 60-high rows 10 apart; Wi-Fi, Bluetooth, the toggle group,
// brightness and volume sliders, single toggles and shortcuts, the media row); the battery, "배치 편집" and "알림" at
// the bottom. "배치 편집" edits the board in place (QuickEdit.cpp). It opens with PanelMorph.Appear.
class QuickPanel : public LauncherPanel {
public:
    QuickPanel();
    ~QuickPanel() override;
    // --panel-probe: shows the C# media9 check's sample track (a pink cover, 1:43 of 3:34, playing) instead of the
    // system's session until the app ends.
    void ProbeMedia();
    // An end set for do-not-disturb before the app started goes on.
    static constexpr UINT kQuietOver = WM_APP + 266;
    void KeepQuiet();
    static bool CheckConnections();
    // ShowDetail: the owner swaps quick settings for one of its pages ("wifi", ...).
    std::function<void(const std::wstring&)> showDetail;
    // The clock: the calendar beside this panel.
    std::function<void(HWND)> openCalendar;
    std::function<void(HWND)> openClipboard;  // custom
    std::function<void()> showAppVolumes;     // the sound page's app volume list
    // "알림 ›" at the bottom (ToggleNotifications): the notification centre takes this panel's place.
    std::function<void()> openNotices;
    // The header's home key (One TaskBar settings).
    std::function<void()> openSettings;
    // A toggle changed this settings.json key; the owner applies it.
    std::function<void(const std::string&)> preferenceChanged;
    // --panel-probe: edit mode (1), the toggle group's contents (2) or the add picker (3); nothing is saved.
    void ProbeEdit(int stage);
    // --panel-probe: unfolds or folds the toggle group, as its bar does.
    void ProbeExpand() { ToggleExpanded(); }
    // The same commands from the fullscreen media board, without opening quick settings.
    void InvokeAction(const std::wstring& key);

protected:
    std::wstring SpotName(int id) const override;
    std::optional<bool> Switched(int id) const override;

public:
    companion_home::QuickSnapshot SnapshotForHome();
    std::function<void()> openFullscreen;

private:
    // What stands around the board (DIPs), for drawing it and for the panel's height.
    static constexpr float kHeaderTop = 22, kHeaderHeight = 66, kFooter = 31, kFooterGap = 9, kBottom = 14, kHintHeight = 66;
    static constexpr float kEditorTop = 94, kEditorBottom = 65;  // the 9.5 editor's own header and footer
    static constexpr float kWidth = 380, kHeight = 713, kLeast = 320;
    static float HeaderGap() { return style::Glass95() ? 10.f : 12.f; }
    // A widget's rectangle on its way to a new place (board coordinates, unscrolled).
    struct FrameMotion {
        D2D1_RECT_F from{}, to{}, now{};
        Tween t;
    };
    // A widget being moved or resized in edit mode, or a toggle dragged in the group.
    struct Drag {
        std::wstring key;
        bool sizing = false, member = false, moved = false;
        D2D1_POINT_2F origin{}, at{};
        QuickSlot original;
        std::vector<QuickSlot> before;
    };
    enum Hot : int {
        kClock = 1,
        kSamsung,
        kPower,
        kHome,
        kBattery,
        kEdit,
        kNotices,
        kExpand,
        kMediaArt,
        kMediaPlay,
        kMediaOutput,
        kMediaPrevious,
        kMediaNext,
        kMediaShuffle,
        kMediaSeek,
        kPowerMode,  // the % / W / ⚡W switch beside the battery
        kClipboard,  // the clipboard panel key in the header
        kBrightness = 50,
        kVolume,
        kTiles = 100,    // + slot index: the tile
        kCircles = 200,  // + slot index: its round toggle
        kToggles = 300,  // + member index: the toggle group's circles
        kRemove = 400,   // + slot index: edit mode's "−"
        kContentEdit = 450,
        kAddItem,
        kResetBoard,
        kPickClose,
        kPick = 500,  // + index in `pickable`
        kClassic = 600,  // + classicKeys index (UI 8.5)
    };

    void Load() override;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    // The pieces come out of one another, from the first tile.
    bool AutoElements() const override { return false; }
    bool RingFromTop() const override { return true; }
    void Pressed(int id) override;
    bool Enabled(int id) const override;
    bool Plain(int id) const override { return id == kBrightness || id == kVolume || id == kMediaSeek; }
    bool Back() override;
    void Leaving() override;
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    bool Pointer(UINT message, float x, float y) override;

    void LoadLayout();
    // QuickWidgetBoard.DisplayLayout's visible widgets.
    std::vector<QuickSlot> Presented() const;
    int GroupRows() const;
    void DrawBoard(ID2D1DeviceContext* context);
    void DrawWidget(ID2D1DeviceContext* context, const QuickSlot& slot, int index, const D2D1_RECT_F& rect);
    void DrawTile(ID2D1DeviceContext* context, const QuickSlot& slot, int index, const D2D1_RECT_F& rect);
    // The rectangle to draw `key` at on its way to `target`.
    D2D1_RECT_F FrameRect(const std::wstring& key, const D2D1_RECT_F& target);
    // QuickEdit.cpp
    void SetEditing(bool value);
    void SetContents(bool value);
    void DrawEditHint(ID2D1DeviceContext* context, float top);
    void DrawEditFrame(ID2D1DeviceContext* context, const QuickSlot& slot, int index, const D2D1_RECT_F& rect);
    void DrawPicker(ID2D1DeviceContext* context);
    void DrawReferenceEditor(ID2D1DeviceContext* context);
    void StartEditorMotion();
    bool AutoHeight() const;
    float ReferenceHeight() const;
    void ResizeReference();
    Tween heightMotion;
    void OpenPicker(bool value);
    bool EditPointer(UINT message, float x, float y);
    void DragTo(float x, float y);
    void EndDrag(bool cancelled);
    void ExtractMember(const std::wstring& key, const D2D1_POINT_2F* at);
    void Regroup(const std::wstring& key);
    std::wstring TitleOf(const std::wstring& key) const;
    void DrawToggles(ID2D1DeviceContext* context, const D2D1_RECT_F& rect);
    void DrawSlider(ID2D1DeviceContext* context, const QuickSlot& slot, const D2D1_RECT_F& rect);
    void DrawMedia(ID2D1DeviceContext* context, const D2D1_RECT_F& rect);
    void Toggle(const std::wstring& key);
    bool On(const std::wstring& key) const;
    void Shortcut(const std::wstring& key);
    void SliderAt(int which, float x);
    void PowerMenu();
    // The line under Wi-Fi / Bluetooth.
    std::wstring Caption(const std::wstring& key) const;
    // UI 8.5 (QuickClassic.cpp): its saved order, and its sections between the header and footer.
    void LoadClassic();
    void DrawClassic(ID2D1DeviceContext* context, float boardTop, float boardBottom);

    QuickLayout board;
    QuickOrder order;
    std::vector<std::wstring> members;  // the toggle group, in order
    std::map<std::wstring, FrameMotion> frames;
    bool animateFrames = false;
    // Edit mode: the board, the group's contents, the add picker.
    bool editing = false, contents = false, picking = false, probing = false;
    Tween editorMotion;
    Drag drag;
    std::vector<std::wstring> pickable;
    std::vector<std::pair<std::wstring, D2D1_RECT_F>> memberRects;
    // ExpandToggles: where each member's circle was drawn (from the group's corner), and where it moves from while the
    // group folds or unfolds (300 ms; members and names that were not there fade in over 220 ms).
    std::map<std::wstring, D2D1_POINT_2F> memberCentres, expandFrom;
    Tween expandMotion;
    void ToggleExpanded();
    TextField search{40};
    float pickScroll = 0, pickRows = 0, pickView = 0;
    D2D1_RECT_F pickBox{}, searchBox{};
    float step = 88.5f, rowStep = 70, boardTop = 0, boardBottom = 0, groupScroll = 0;
    // UI 8.5: the order of the sections, the pair, the action circles and the first shortcuts; the circles' folded size.
    std::vector<std::wstring> sections, connections, circles, shortcuts;
    std::vector<std::pair<std::wstring, bool>> classicKeys;  // what was drawn: key, and whether the press toggles it
    int columns = 4, rows = 1;
    bool budsShortcut = false;  // QuickGalaxyBuds: the 8.5 device shortcut opens Galaxy Buds
    // The board's elements in the order they split off (by row, then column), and how many there are.
    float elementCount = 0, currentTurn = 0;
    std::vector<D2D1_RECT_F> sliderRects{2};
    bool vertical[2] = {false, false};
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<Brightness> brightness;
    std::unique_ptr<MediaSession> session;
    std::unique_ptr<WifiWatcher> wifi;
    std::unique_ptr<Radios> radios;
    std::unique_ptr<DoNotDisturb> disturb;
    Radios::State radio;
    DoNotDisturb::State quiet;
    MediaSession::State media;
    Com<ID2D1Bitmap> miniCoverBitmap;
    Com<IWICBitmapSource> miniCoverSource;
    ID2D1DeviceContext* miniCoverContext = nullptr;
    WifiWatcher::State network;
    int volume = 0, light = -1;
    bool muted = false, expanded = false;
    int dragging = -1;  // 0 brightness, 1 volume, 2 the media position
    // The 4 x 2 media widget while something plays (its wave timer is 82).
    // Timers of its window.
    static constexpr UINT_PTR kClockTimer = 81, kWaveTimer = 82, kScrollTimer = 83, kBlinkTimer = 84;
    MediaCard player{{kMediaOutput, kMediaShuffle, kMediaPrevious, kMediaPlay, kMediaNext, kMediaSeek, 0, kMediaArt}, kWaveTimer};
    bool probeMedia = false;
    float scroll = 0, boardHeight = 0, viewHeight = 0;
    ScrollView viewer;
    std::wstring samsungSettings;
    // The connected Bluetooth devices for the tile captions, read on a worker thread.
    std::wstring bluetoothNames, budsNames;
    std::unique_ptr<LinkedApps> linkedApps;
    linked::State linkedState;
    int bluetoothAge = 0;
    ULONGLONG nextHomeRead = 0;
    void ReadBluetooth();
    BudsSymbol budsSymbol;
    // The Buds toggle's glyph from the Galaxy Wearable app when it has one.
    bool DrawBuds(ID2D1DeviceContext* context, const std::wstring& key, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size);
    bool BudsOutput() const;
    friend struct ReferenceUiChecks;

    static void CheckQuickShare(auto& check, auto& state);
    static bool CheckWorkerLifetime(bool& passed, auto& checks, auto& check, auto& state);
    static void CheckLogTail(auto& check);
    void DrawClassicConnections(ID2D1DeviceContext*& context, auto& fill, auto& disc, auto& action, auto& half, float& y);
    void DrawClassicVolume(ID2D1DeviceContext*& context, float& inner, float& left, auto& fill, auto& disc,
        auto& action, float& actionHeight, float& y);
    void DrawClassicSliderSection(ID2D1DeviceContext*& context, float& left, float& right, auto& fill, auto& disc,
        auto& action, float& y, auto& section);
    void DrawClassicDevices(auto& wide, auto& half, float& y);
    void MeasureClassicBoard(ID2D1DeviceContext*& context, float& boardTop, float& boardBottom, auto& heightOf);
    void DrawClassicLabel(ID2D1DeviceContext*& context, auto& action, const std::wstring& key, const char*& icon,
        const wchar_t*& title, const D2D1_RECT_F& box);
    void DrawPickerSearch(ID2D1DeviceContext*& context, bool& any, float& left, float& top);
    void DrawPickItem(ID2D1DeviceContext* context, size_t i, float itemTop, float y, float left, float right, const D2D1_COLOR_F& ink);
    bool HandleToggleDrag(float& x, float& y);
    bool HitTestQuickAction(auto& over);
    std::wstring ToggleAt(auto& over) const;
    // The Windows settings page a toggle belongs to; empty without one.
    static std::wstring SettingsPage(const std::wstring& key);
    bool DragQuickScroll();
    bool UpdateClockTimer();
    bool UpdateLinkedState();
    void DrawFooterPill(ID2D1DeviceContext*& context, float& footer, bool& connected, int& level);
    void PlaceQuickFooter(ID2D1DeviceContext*& context, float& kHeader, float& kHeaderGap, float& right, bool& reference,
        float& headerTop, bool& classic, float& footer);
    void DrawMiddleAction(ID2D1DeviceContext*& context, auto& tools, bool& classic, float& tool, auto& id, auto& glyph,
        D2D1_RECT_F& key);
    void BuildQuickTools(auto& tools);
    void DrawQuickClock(ID2D1DeviceContext* context, float headerTop, float kHeader, float clockRight);
    void DrawQuickTool(ID2D1DeviceContext*& context, float& kHeader, float& headerRight, float& headerTop,
        auto& tools, bool& classic);
    void DrawFooterBattery(ID2D1DeviceContext*& context, float& footer);
    void DrawBoardSlot(ID2D1DeviceContext*& context, auto& shown);
    void DrawToggleFace(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect);
    bool ApplyToggleOpacity(ID2D1DeviceContext*& context, float& opacity, auto& draw);
    void LayoutToggleCell(ID2D1DeviceContext*& context, bool& tall, float& cell, float& size, float& fading,
        auto& faded, auto& spec, float& centerX, float& centerY);
    bool DrawDraggedToggle(bool& tall, float& size, float& clipTop, float& clipBottom, int& index, float& centerX, float& centerY);
    void ResolveShortcut(const std::wstring& key);
    bool SelectBoardItem(int& id, auto& shown);
    void AddPicked(size_t index);
    bool SelectVisibleItem(int& id, auto& shown);
    void SelectQuickKey(int& id);
    bool HandleSoundPointer(float& x, float& y, auto& along);
    void ScrollToggleGroup(int& delta, auto& over);
    void DrawClassicSections(ID2D1DeviceContext*& context, float& boardTop, float& boardBottom, float& inner,
        float& left, float& right, auto& fill, auto& disc, auto& action, float& actionHeight, float& mediaHeight,
        auto& heightOf, auto& wide);
    std::optional<bool> HandleQuickEvents(UINT& message, WPARAM& wParam, LPARAM& lParam);
    std::optional<bool> HandleQuickDeviceChange(UINT& message, WPARAM& wParam);
    void DrawToggleMembers(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, bool& tall, float& cell,
        float& size, bool& unfolding, float& moved, float& fading, auto& centres, auto& faded, int& index, auto& spec,
        float& centerX, float& centerY);
    bool HandleHeaderPress(int& id);
    bool HandleShortcutPress(int& id);
};

}  // namespace otb
