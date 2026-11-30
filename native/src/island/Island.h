#pragma once
#include <functional>
#include <memory>
#include <string>

#include "gfx/Surface.h"
#include "system/MediaSession.h"
#include "system/NotificationFeed.h"
#include "ui/Spring.h"

namespace otb {

class AudioWatcher;

// The native Dynamic Island, in the squircle style: a black squircle at the top centre of the primary display.
// - At rest a small pill; with media playing a wider pill with the cover tile and the title.
// - Volume changes and plugging in the charger show a pill with a coloured tile, a label and a percentage for a moment,
//   then the island goes back to what it showed.
// - Pressing the media pill opens the card: cover, title, artist and previous / play-pause / next. A press outside
//   the card closes it.
// The shape springs first and the content fades in after it, as in the owner's One UI clips.
class Island {
public:
    Island();
    ~Island();

    void ShowVolume(int volume, bool muted);
    void ShowCharge(int percent);
    // A new Windows notification in place of its popup (IslandNotificationView) for 7 s; the pointer holds it, a press
    // runs `open`, the chevron folds it. False while the island cannot take it (hidden or its card open).
    bool ShowNotice(const NotificationFeed::Item& item, std::function<void(const NotificationFeed::Item&)> open);
    void SetExpanded(bool expanded);
    // Draws again after the version or colour mode changed.
    void Refresh() { Render(); }
    D2D1_RECT_F Shape() const { return current; }
    HWND Handle() const { return surface.Handle(); }
    float Scale() const { return surface.Scale(); }
    bool Expanded() const { return content.kind == Kind::Card; }
    const MediaSession::State& Media() const { return media; }

private:
    enum class Kind { Idle, Media, Volume, Charge, Card, Notice };
    struct Content {
        Kind kind = Kind::Idle;
        int value = 0;
        bool muted = false;
    };

    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void PlaceHost();
    // What the island shows when nothing temporary is on it.
    Content Resting() const;
    void Present(const Content& next, UINT holdMilliseconds);
    D2D1_RECT_F TargetShape(Kind kind) const;
    bool Step(double seconds);
    void Render();
    // The Fluid UI's arrival: the ring waits where the picture will be and becomes its outline.
    void DrawArrival(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner);
    // Words that come in from the left behind the arrival; plain in the other versions.
    void Arriving(ID2D1DeviceContext* context, const D2D1_RECT_F& area, double from, const std::function<void()>& body);
    void DrawPill(ID2D1DeviceContext* context, float alpha);
    void DrawCard(ID2D1DeviceContext* context, float alpha);
    void DrawNotice(ID2D1DeviceContext* context, float alpha);
    NotificationFeed::Item notice;
    std::function<void(const NotificationFeed::Item&)> openNotice;
    void Press(float x, float y);
    ID2D1Bitmap* Cover(ID2D1DeviceContext* context);
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Surface surface;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<MediaSession> session;
    MediaSession::State media;
    Com<ID2D1Bitmap> cover;
    unsigned coverVersion = 0;
    HPOWERNOTIFY power = nullptr;
    bool powerSeen = false, onAc = false;
    D2D1_RECT_F from{}, to{}, current{};
    Spring spring;
    double contentAge = 1;  // seconds since the content changed
    bool plated = false;    // the Fluid UI's black base is on the plate layer
    Content content;
    HHOOK outside = nullptr;
    double renderMs = 0;
    int renderCount = 0;
};

}  // namespace otb
