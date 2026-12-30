#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "gfx/Graphics.h"
#include "gfx/WinComp.h"
#include "ui/TouchInput.h"

namespace otb {

// The display the pointer is on: where a window that was asked for opens.
inline HMONITOR PointerMonitor() {
    POINT at{};
    GetCursorPos(&at);
    return MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY);
}

// A top-level Win32 window with no redirection bitmap whose content is a Windows.UI.Composition visual tree:
// optionally the system's live backdrop blur cut to a mask (glass), and over it a Direct2D-drawn layer. DWM composes
// both directly; nothing is copied per frame and nothing stale is left when the window is shown again.
// Coordinates on the public side are DIPs; surfaces are sized in device pixels for the window's DPI.
class Surface {
public:
    using DrawFn = std::function<void(ID2D1DeviceContext*)>;
    using MessageFn = std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)>;

    Surface(const wchar_t* title, bool clickThrough, bool glass = false);
    ~Surface();
    static bool CheckQuality();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    // Places the window in screen pixels and resizes the drawing surfaces when the size changes.
    void Place(int x, int y, int width, int height);
    // Which point of the window keeps its place on the screen when the size changes (0..1; the foot of a panel over the
    // dock is 1 down). Windows moves the window before the new picture arrives: without it the old picture hangs at the
    // top left for a frame and what stands at the foot jumps up. The owner sets the input area again after each Place.
    void SetAnchor(float x, float y);
    // told whenever a surface puts itself on top (placed or shown), so an open Now Bar can stay over the
    // dock pieces that keep raising themselves.
    static inline std::function<void(HWND)> raised;
    void Show();
    void Hide();
    // A hidden transient outline can release its large buffers. Place and repaint both layers before showing again.
    bool ReleaseHiddenDrawing();
    // Calls draw with a context already transformed to DIPs and cleared to transparent.
    void Draw(const DrawFn& draw);
    // Draws again only what is inside `part` (DIPs); the rest of the picture stays as it is.
    void DrawPart(const D2D1_RECT_F& part, const DrawFn& draw);
    // Glass windows only: the live blur shows inside this rounded rectangle (DIPs; WPF CornerRadius), or a squircle.
    void SetGlassShape(const D2D1_RECT_F& shape, float radius, bool squircle = false);
    // The same for any outline, given in DIPs.
    void SetGlassOutline(ID2D1Geometry* outline);
    // Let composition raster the visible curve; the native region retains its AA fringe.
    void SetSmoothViewport(bool enabled);
    int ViewportFringe() const { return smoothViewport ? 2 : 0; }
    // Glass windows only: a drawn layer between the blur and the content, for the tint and rim, so the content can move
    // (SetContentMotion) while the glass stays.
    void DrawPlate(const DrawFn& draw);
    // The dock pieces use the liquid glass's lighter blur.
    void SetDockGlass(bool enabled = true) { dockGlass = enabled; }
    // -1 restores the selected UI's default; non-negative values apply the custom material's actual radius.
    void SetBackdropBlur(float radius) { customBlur = radius; }
    void SetPlateOpacity(float opacity);
    void SetBackdropOpacity(float opacity);
    // A piece with its own background keeps no live blur, whatever opacity motion asks for.
    void SetBackdropHidden(bool hidden);
    bool HasBackdrop() const { return backdropAvailable; }
    // Makes DWM read the live backdrop again, shortly after a window that lay under this one went away: it can keep the
    // picture it took with that window still there (the tint and saturation then show twice).
    void Resample();
    // The same at once, driven by the caller's frames: one call moves the window a pixel aside, the next one back.
    void Nudge() { if (shown && backdrop) StepResample(); }
    // The part of the window that takes the pointer, in DIPs; outside it clicks reach what is underneath.
    void SetInputArea(const D2D1_RECT_F& area,float corner=0);
    void SetPresentation(float opacity, bool acceptsInput);
    // Independent scene fade, without replacing a local source/animation opacity or viewport.
    void SetScenePresentation(float opacity, bool acceptsInput);
    // Viewport for a temporarily elastic surface (DIPs). Pixels outside it pass through and
    // client pointer messages are inverse-mapped, so a visible control stays under the finger.
    void ElasticPose(float x,float y,float w,float h,float designW,float designH,float corner);
    void ResetElasticPose();
    bool ElasticContains(POINT screen) const;
    bool VisibleFootprint(RECT& screen) const;
    // Moves the drawn layer as a whole without redrawing it (the glass stays put): opacity, a scale about the point
    // (originX, originY) as fractions of the window, and a vertical shift in DIPs. Used for the launcher motion.
    void SetContentMotion(float opacity, float scale, float originX, float originY, float shiftY);
    // The compositor itself moves the content sideways, over and over (DIPs, seconds; 0 seconds stops it).
    bool SlideContent(float from, float to, double seconds, int steps = 0);
    // Cuts the content to an outline given in the content's own DIPs (it moves with the content); null removes it.
    void SetContentClip(ID2D1Geometry* outline);
    void OnMessage(MessageFn handler) { message = std::move(handler); }
    void TouchScroll(std::function<input::TouchScroll()> scrolling) { touch.Bind(window, std::move(scrolling)); }

    HWND Handle() const { return window; }
    float Scale() const { return scale; }
    // Draws everything this much larger than its DIPs say (the dock size setting); Scale() includes it.
    void SetZoom(float factor);
    void UseMonitorDpi(HMONITOR monitor);
    bool Visible() const { return shown; }
    int PixelWidth() const { return pixelWidth; }
    int PixelHeight() const { return pixelHeight; }
    // Where a Sprite hangs its pictures: over everything, or in the drawn layer, whose motion, opacity and clip it shares.
    Com<wc::C::IContainerVisual> Root() const { return root; }
    // Where a MovingPicture hangs, over all of that; made when first asked for. It does not follow the window's own motion.
    Com<IDCompositionVisual2> Over();
    Com<wc::C::IContainerVisual> Content() const { return content.visual.As<wc::C::IContainerVisual>(); }
    // How the drawing under way has moved its context from the window's DIPs. False when it is not this window's own
    // picture that `context` draws on, or when it is turned or stretched.
    struct Spot {
        float scale = 1, x = 0, y = 0;
        bool operator==(const Spot&) const = default;
        D2D1_RECT_F Of(const D2D1_RECT_F& box) const { return {box.left * scale + x, box.top * scale + y, box.right * scale + x, box.bottom * scale + y}; }
    };
    bool Where(ID2D1DeviceContext* context, Spot& spot) const;
    // For something shown over the drawn layer that belongs to what is drawn: each whole drawing has to claim it again,
    // or `*gone` runs as that drawing ends. It is forgotten with its owner.
    void Claim(const std::shared_ptr<std::function<void()>>& gone);
    static void Failed(const char* step, HRESULT hr);
    static inline unsigned drawings = 0;  // of any window's picture, whole or in part (checks)

private:
    struct Layer {
        Com<wc::C::ICompositionDrawingSurface> surface;
        Com<wc::C::ICompositionBrush> brush;
        Com<wc::C::ISpriteVisual> visual;
    };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    void MakeLayer(Layer& layer);
    void Resize(Layer& layer);
    void UpdateBackdrop();
    void ApplyInputRegion();
    void ApplyGlassClip(ID2D1Geometry* pixels);
    void Paint(Layer& layer, const DrawFn& draw, const RECT* part = nullptr);
    ID2D1DeviceContext* painting = nullptr;
    D2D1_MATRIX_3X2_F paintBase{};
    struct Claimed { std::weak_ptr<std::function<void()>> gone; bool again; };
    std::vector<Claimed> claims;

    HWND window = nullptr;
    float scale = 1.f, zoom = 1.f;
    int pixelWidth = 0, pixelHeight = 0;
    bool shown = false, glass = false;
    bool clickThrough = false;  // only drawn: what is under it (the dock, below a closing panel) gets the pointer
    bool nudged = false;  // the resample has moved the window aside
    void StepResample();
    void Rescale(float next);
    bool placing = false;
    RECT input{};
    int inputCorner=0;
    bool elasticActive=false;
    float elasticX=0,elasticY=0,elasticSX=1,elasticSY=1;
    int elasticCornerX=0,elasticCornerY=0;
    bool acceptsInput = true;
    bool smoothViewport = false;
    Com<ID2D1Geometry> multiInputOutline;
    float presentationOpacity = 1, sceneOpacity = 1;
    void ApplyRootOpacity();
    bool sceneInput = true;
    Com<wc::C::ICompositionTarget> target;
    Com<IDCompositionTarget> overTarget;
    Com<IDCompositionVisual2> over;
    Com<wc::C::IContainerVisual> stage, root, inkViewport;
    float anchorX = 0, anchorY = 0;
    void HoldAnchor();
    Layer content, plate;
    Com<wc::C::ISpriteVisual> backdrop;
    D2D1_RECT_F glassShape{};
    float glassRadius = -1;
    bool glassSquircle = false;
    bool dockGlass = false;
    float customBlur = -1;
    bool backdropHidden = false;
    bool backdropAvailable = false;
    float backdropOpacity = 1;
    int backdropKey = 0;
    MessageFn message;
    input::TouchInput touch;

    static void ApplySuggestedBounds(LPARAM& lParam, auto& self);
    void CreateSurfaceWindow(bool& glass);
    void CreateTarget();
    static void CheckCardColor(auto& record, bool& stoleFocus, auto& card);
    static void CheckSurfaceDpi(auto& samples, auto& record, bool& stoleFocus, auto& card, auto& visual,
        float& scale);
    static void CheckNativePane(auto& record, const float& scale, auto& pane, const float& radius);
    static void CheckSharedBounds(auto& samples, auto& record, bool& stoleFocus, auto& card);
    static bool CheckForegroundIsolation(bool& passed, auto& checks, auto& samples, auto& record, bool& stoleFocus);
    static void CheckRoundedViewport(auto& samples, auto& record, const float& scale, auto& pane, auto& oldCoverage,
        auto& softCoverage);
    static void CheckSurfaceRadius(auto& pane, const D2D1_RECT_F& bounds, const float& radius);
    static void CheckPaneBounds(bool& stoleFocus, auto& pane, const D2D1_RECT_F& bounds, const float& radius);
    static void ExerciseSurfaceScale(auto& samples, auto& record, bool& stoleFocus, const float& scale);
};

}  // namespace otb
