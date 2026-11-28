#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"
#include "system/DoNotDisturb.h"
#include "system/MediaSession.h"
#include "system/Radios.h"
#include "system/WifiWatcher.h"

namespace otb {

class AudioWatcher;
class Brightness;

// The native quick settings (the C# QuickWindow with QuickGridSurface, UI 9.5, non-Dex): a 380 x 650 glass panel
// above the status pill. The clock (seconds) and date with the Samsung settings, power and One TaskBar keys; the
// widget board of the C# layout (Data\quick-layout-9.json: four columns, 60-high rows 10 apart; Wi-Fi, Bluetooth, the
// toggle group in the order of quick-toggle-order-9.json, brightness and volume sliders, dark mode and mute, the media
// row, shortcuts); the battery, "배치 편집" and "알림" at the bottom. It opens with PanelMorph.Appear.
class QuickPanel : public LauncherPanel {
public:
    QuickPanel();
    ~QuickPanel() override;
    // --panel-probe: shows the C# media9 check's sample track (a pink cover, 1:43 of 3:34, playing) instead of the
    // system's session until the app ends.
    void ProbeMedia();
    // ShowDetail: the owner swaps quick settings for one of its pages ("wifi", ...).
    std::function<void(const std::wstring&)> showDetail;

private:
    struct Slot {
        std::wstring key;
        int x = 0, y = 0, columns = 1, rows = 1;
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
        kBrightness = 50,
        kVolume,
        kTiles = 100,    // + slot index: the tile
        kCircles = 200,  // + slot index: its round toggle
        kToggles = 300,  // + member index: the toggle group's circles
    };

    void Load() override;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    bool Enabled(int id) const override;
    bool Plain(int id) const override { return id == kBrightness || id == kVolume || id == kMediaSeek; }
    void Wheel(int delta) override;
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    bool Pointer(UINT message, float x, float y) override;

    void LoadLayout();
    std::vector<Slot> Presented() const;
    void DrawTile(ID2D1DeviceContext* context, const Slot& slot, int index, const D2D1_RECT_F& rect);
    void DrawToggles(ID2D1DeviceContext* context, const D2D1_RECT_F& rect);
    void DrawSlider(ID2D1DeviceContext* context, const std::wstring& key, const D2D1_RECT_F& rect);
    void DrawMedia(ID2D1DeviceContext* context, const D2D1_RECT_F& rect);
    void DrawPlayer(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner);
    void DrawWave(ID2D1DeviceContext* context, const D2D1_RECT_F& bar, double value, bool enabled);
    void UpdateWave();
    double SeekValue() const;
    void Toggle(const std::wstring& key);
    bool On(const std::wstring& key) const;
    void Shortcut(const std::wstring& key);
    void SliderAt(int which, float x);
    void PowerMenu();

    std::vector<Slot> layout;
    std::vector<std::wstring> members;  // the toggle group, in order
    std::vector<D2D1_RECT_F> sliderRects{2};
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<Brightness> brightness;
    std::unique_ptr<MediaSession> session;
    std::unique_ptr<WifiWatcher> wifi;
    std::unique_ptr<Radios> radios;
    std::unique_ptr<DoNotDisturb> disturb;
    Radios::State radio;
    DoNotDisturb::State quiet;
    MediaSession::State media;
    WifiWatcher::State network;
    int volume = 0, light = -1;
    bool muted = false, expanded = false;
    int dragging = -1;  // 0 brightness, 1 volume, 2 the media position
    // The media card: the cover as a bitmap of the current device context and its palette, the wave's strength (eases to
    // 1 while playing over .26 s) and clock, and the position held for a second after a seek.
    Com<ID2D1Bitmap> coverBitmap;
    Com<IWICBitmapSource> coverSource;  // held, so the pointer compared against stays this cover
    ID2D1DeviceContext* coverContext = nullptr;
    D2D1_COLOR_F progressColor{}, toneColor{};
    bool waveRunning = false, probeMedia = false;
    double waveStrength = 0, waveFrom = 0, waveTarget = 0, waveAt = 0;
    ULONGLONG waveStart = 0;
    D2D1_RECT_F seekRect{};
    double seekShown = 0;
    ULONGLONG seekUntil = 0;
    float scroll = 0, boardHeight = 0, viewHeight = 0;
    std::wstring samsungSettings;
};

}  // namespace otb
