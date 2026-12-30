#include "gfx/Surface.h"
#include "gfx/Colours.h"
#include "gfx/FramePacer.h"
#include "ui/Access.h"
#include "shell/SamsungSelect.h"
#include <windowsx.h>
#include <shellscalingapi.h>

#include "gfx/Animations.h"
#include "gfx/BackdropEffect.h"
#include "ui/Style.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "shell/Recovery.h"
#include "ui/Shapes.h"

namespace otb::anchor {
// Windows.UI.Composition.IVisual2, which the toolchain's header only names (order and id read from Windows.UI.winmd).
struct IVisual2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_ParentForTransform(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ParentForTransform(IInspectable* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RelativeOffsetAdjustment(ABI::Windows::Foundation::Numerics::Vector3* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_RelativeOffsetAdjustment(ABI::Windows::Foundation::Numerics::Vector3 value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RelativeSizeAdjustment(ABI::Windows::Foundation::Numerics::Vector2* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_RelativeSizeAdjustment(ABI::Windows::Foundation::Numerics::Vector2 value) = 0;
};
constexpr GUID kVisual2{0x3052B611, 0x56C3, 0x4C3E, {0x8B, 0xF3, 0xF6, 0xE1, 0xAD, 0x47, 0x3F, 0x06}};

otb::Com<IVisual2> Of(IUnknown* visual) {
    otb::Com<IVisual2> out;
    if (visual) visual->QueryInterface(kVisual2, out.PutVoid());
    return out;
}
}  // namespace otb::anchor

namespace otb {

namespace {
const wchar_t* kClass = L"OneTaskBar.Native.Surface";
constexpr UINT_PTR kResampleTimer = 0x7A51;

void RegisterOnce() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW value{sizeof(value)};
    value.lpfnWndProc = DefWindowProcW;
    value.hInstance = GetModuleHandleW(nullptr);
    value.lpszClassName = kClass;
    value.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&value);
    done = true;
}

template<class T>
Com<wc::C::IVisual> AsVisual(const Com<T>& visual) { return visual.template As<wc::C::IVisual>(); }

void AddChild(wc::C::IContainerVisual* parent, wc::C::IVisual* child) {
    Com<wc::C::IVisualCollection> children;
    if (SUCCEEDED(parent->get_Children(children.Put()))) children->InsertAtTop(child);
}

void RemoveChild(wc::C::IContainerVisual* parent, wc::C::IVisual* child) {
    Com<wc::C::IVisualCollection> children;
    Check(parent->get_Children(children.Put()), "get_Children");
    Check(children->Remove(child), "remove composition child");
}
}  // namespace

void Surface::CreateTarget() {
    Com<wc::ICompositorDesktopInterop> interop;
    Check(wc::Compositor::Instance().Get()->QueryInterface(wc::IID_CompositorDesktopInterop, interop.PutVoid()), "ICompositorDesktopInterop");
    Com<IUnknown> raw;
    // The lower of a window's two layers: the upper one is for the pictures of Over. No window of ours has children.
    Check(interop->CreateDesktopWindowTarget(window, FALSE, raw.Put()), "CreateDesktopWindowTarget");
    Check(raw->QueryInterface(__uuidof(wc::C::ICompositionTarget), target.PutVoid()), "ICompositionTarget");
}

Com<IDCompositionVisual2> Surface::Over() {
    auto* device = Graphics::Instance().Composition();
    if (over || !device) return over;
    Com<IDCompositionVisual2> top;
    if (FAILED(device->CreateTargetForHwnd(window, TRUE, overTarget.Put())) || FAILED(device->CreateVisual(top.Put())) || FAILED(overTarget->SetRoot(top.Get()))) {
        overTarget.Reset();
        return over;
    }
    // As the window's own visuals are shown: soft edges, and between two pixels in part on both.
    top->SetBorderMode(DCOMPOSITION_BORDER_MODE_SOFT);
    top->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR);
    over = std::move(top);
    ApplyRootOpacity();
    return over;
}

void Surface::CreateSurfaceWindow(bool& glass) {
    if (!window) throw HrError{HRESULT_FROM_WIN32(GetLastError()), "CreateWindowEx"};
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Surface::Procedure));
    touch.Bind(window);
    scale = GetDpiForWindow(window) / 96.f;
    HRESULT backdropResult = E_NOTIMPL;
    if (glass) {
        // The host backdrop brush only has something to blur on a window that asks DWM for it.
        BOOL use = TRUE;
        backdropResult = DwmSetWindowAttribute(window, 17 /* DWMWA_USE_HOSTBACKDROPBRUSH */, &use, sizeof(use));
    }
    auto& comp = wc::Compositor::Instance();
    CreateTarget();
    Check(comp.Get()->CreateContainerVisual(root.Put()), "CreateContainerVisual");
    // The stage follows the window's own size, whenever Windows applies it; the root is held to a point of it.
    Check(comp.Get()->CreateContainerVisual(stage.Put()), "CreateContainerVisual");
    if (auto whole = anchor::Of(stage.Get())) whole->put_RelativeSizeAdjustment(wc::N::Vector2{1, 1});
    Check(target->put_Root(AsVisual(stage).Get()), "put_Root");
    AddChild(stage.Get(), AsVisual(root).Get());
    // Bitmap and geometric clip edges inherit antialiasing, including during fractional panel motion.
    Check(AsVisual(root)->put_BorderMode(wc::C::CompositionBorderMode_Soft), "visual soft borders");
    ApplyRootOpacity();
    if (glass) {
        // The live blur sits on the visual itself (inside a mask brush it does not blur); its shape is a geometric clip.
        auto blur = comp.HostBackdrop();
        Check(comp.Get()->CreateSpriteVisual(backdrop.Put()), "backdrop visual");
        backdropAvailable = SUCCEEDED(backdropResult) && bool(blur);
        if (blur) backdrop->put_Brush(blur.Get());
        else Log("surface", "host backdrop unavailable; glass shows the tint only");
        AddChild(root.Get(), AsVisual(backdrop).Get());
    }
    if (glass) {
        MakeLayer(plate);
        AddChild(root.Get(), AsVisual(plate.visual).Get());
    }
    MakeLayer(content);
    AddChild(root.Get(), AsVisual(content.visual).Get());
}

Surface::Surface(const wchar_t* title, bool through, bool glass) : glass(glass), clickThrough(through) {
    RegisterOnce();
    // No redirection bitmap, a tool window that is never activated by a click and stays above normal windows.
    DWORD exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    if (clickThrough) exStyle |= WS_EX_TRANSPARENT;
    window = CreateWindowExW(exStyle, kClass, title, WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CreateSurfaceWindow(glass);
}

Surface::~Surface() {
    ai_select::Retire(window);
    // the owner's message callback goes first. DestroyWindow below still sends messages, and the object that
    // set the callback is already being torn down (with libc++ its unique_ptr to this surface is null by then), so a
    // message reaching it crashed every exit (ActivityChips: alert restarts, notification linking, startup changes).
    message = nullptr;
    access::Withdraw(window);
    if (window) SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    touch.Detach();
    if (shown) Graphics::Instance().RestSoon();
    content = Layer{};
    plate = Layer{};
    backdrop.Reset();
    inkViewport.Reset();
    root.Reset();
    stage.Reset();
    target.Reset();
    over.Reset();
    overTarget.Reset();
    if (window) DestroyWindow(window);
}

void Surface::MakeLayer(Layer& layer) {
    auto& comp = wc::Compositor::Instance();
    ABI::Windows::Foundation::Size size{1, 1};
    const HRESULT made = comp.Device()->CreateDrawingSurface(size, ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
                                                             ABI::Windows::Graphics::DirectX::DirectXAlphaMode_Premultiplied, layer.surface.Put());
    if (FAILED(made)) Failed("CreateDrawingSurface", made);
    Check(made, "CreateDrawingSurface");
    auto surface = layer.surface.As<wc::C::ICompositionSurface>();
    Com<wc::C::ICompositionSurfaceBrush> brush;
    Check(comp.Get()->CreateSurfaceBrushWithSurface(surface.Get(), brush.Put()), "CreateSurfaceBrush");
    layer.brush = brush.As<wc::C::ICompositionBrush>();
    if (!layer.visual)
        Check(comp.Get()->CreateSpriteVisual(layer.visual.Put()), "CreateSpriteVisual");
    layer.visual->put_Brush(layer.brush.Get());
}

void Surface::ApplySuggestedBounds(LPARAM& lParam, auto& self) {
    // During Place the caller's rectangle stands.
    if (!self->placing) {
        const RECT* suggested = reinterpret_cast<RECT*>(lParam);
        self->Place(suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top);
    }
}

LRESULT CALLBACK Surface::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<Surface*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self) {
        if(message==WM_WINDOWPOSCHANGING && l) ai_select::BeforePosition(window,*reinterpret_cast<WINDOWPOS*>(l));
        if (message == WM_NCHITTEST) {
            if (self->clickThrough || !self->acceptsInput || !self->sceneInput) return HTTRANSPARENT;
            if (self->smoothViewport && (self->elasticActive || self->inputCorner || self->multiInputOutline)) {
                const POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                if (!self->ElasticContains(at)) return HTTRANSPARENT;
            }
        }
        if(self->elasticActive && message>=WM_MOUSEFIRST && message<=WM_MOUSELAST && message!=WM_MOUSEWHEEL && message!=WM_MOUSEHWHEEL){
            int x=short(LOWORD(l)),y=short(HIWORD(l));
            l=MAKELPARAM(int(std::lround((x-self->elasticX*self->scale)/self->elasticSX)),
                         int(std::lround((y-self->elasticY*self->scale)/self->elasticSY)));
        }
        if (self->touch.Message(message, w, l))
            return 0;
        LRESULT result = 0;
        if (access::Message(window, message, w, l, result)) return result;
        // A window that is not showing is told of no DPI change it can act on: take the new scale of its monitor, so the
        // next size is worked out with it.
        if (message == WM_DISPLAYCHANGE) FramePacer::Instance().DisplaysChanged();
        if (message == WM_DISPLAYCHANGE && !self->shown) self->UseMonitorDpi(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY));
        if (message == WM_DPICHANGED) {
            self->Rescale(HIWORD(w) / 96.f * self->zoom);
            ApplySuggestedBounds(l, self);
            if (self->message) self->message(message, w, l, result);
            return 0;
        }
        if (self->message && self->message(message, w, l, result)) return result;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (message == WM_TIMER && w == kResampleTimer) {
            self->StepResample();
            return 0;
        }
    }
    return DefWindowProcW(window, message, w, l);
}

void Surface::Resize(Layer& layer) {
    if (!layer.visual)
        return;
    if (!layer.surface)
        MakeLayer(layer);
    auto interop = Com<IUnknown>();
    Com<wc::ICompositionDrawingSurfaceInterop> drawing;
    if (SUCCEEDED(layer.surface->QueryInterface(wc::IID_DrawingSurfaceInterop, drawing.PutVoid())))
        drawing->Resize(SIZE{pixelWidth, pixelHeight});
}

// The glass clip and the input region are cut in pixels: both are made again at the next call.
void Surface::Rescale(float next) {
    if (std::abs(next - scale) < .001f) return;
    scale = next;
    glassRadius = -1;
    input = RECT{};
}

void Surface::SetZoom(float factor) {
    if (factor <= 0 || factor == zoom) return;
    zoom = factor;
    Rescale(GetDpiForWindow(window) / 96.f * zoom);
}

void Surface::UseMonitorDpi(HMONITOR monitor) {
    UINT x = 96, y = 96;
    if (!monitor || FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y))) return;
    Rescale(x / 96.f * zoom);
}

void Surface::Resample() {
    if (!shown || !backdrop) return;
    nudged = false;
    SetTimer(window, kResampleTimer, 16, nullptr);
}

// One pixel to the side, and back a few frames later: only a window that moved has its backdrop read anew.
void Surface::StepResample() {
    RECT at{};
    GetWindowRect(window, &at);
    SetWindowPos(window, nullptr, at.left + (nudged ? -1 : 1), at.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    nudged = !nudged;
    if (nudged) SetTimer(window, kResampleTimer, 16, nullptr);
    else KillTimer(window, kResampleTimer);
}

void Surface::SetAnchor(float x, float y) {
    if (elasticActive) x = y = 0;
    if (std::abs(x - anchorX) < .0005f && std::abs(y - anchorY) < .0005f) return;
    anchorX = x;
    anchorY = y;
    HoldAnchor();
}

void Surface::HoldAnchor() {
    auto visual = AsVisual(root);
    auto relative = anchor::Of(root.Get());
    if (!visual || !relative) return;
    relative->put_RelativeOffsetAdjustment(wc::N::Vector3{anchorX, anchorY, 0});
    visual->put_Offset(wc::N::Vector3{-anchorX * pixelWidth, -anchorY * pixelHeight, 0});
}

void Surface::Place(int x, int y, int width, int height) {
    // A new place replaces a resample under way.
    KillTimer(window, kResampleTimer);
    nudged = false;
    placing = true;
    const bool held = anchorX > 0 || anchorY > 0;
    if (held && shown && (width != pixelWidth || height != pixelHeight)) {
        // The old region would cut the picture at its new place until the owner sets the next one.
        HRGN whole = CreateRectRgn(0, 0, std::max(width, pixelWidth), std::max(height, pixelHeight));
        if (whole && !SetWindowRgn(window, whole, FALSE)) DeleteObject(whole);
        input = {-1, -1, -1, -1};
    }
    SetWindowPos(window, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
    placing = false;
    if (raised) raised(window);
    if (width == pixelWidth && height == pixelHeight) return;
    pixelWidth = width;
    pixelHeight = height;
    if (held) HoldAnchor();
    Resize(content);
    Resize(plate);
    wc::N::Vector2 size{float(width), float(height)};
    if (content.visual) AsVisual(content.visual)->put_Size(size);
    if (plate.visual) AsVisual(plate.visual)->put_Size(size);
    if (backdrop) AsVisual(backdrop)->put_Size(size);
}

void Surface::SetContentMotion(float opacity, float value, float originX, float originY, float shiftY) {
    if (!content.visual) return;
    auto visual = AsVisual(content.visual);
    visual->put_Opacity(opacity);
    visual->put_CenterPoint(wc::N::Vector3{pixelWidth * originX, pixelHeight * originY, 0});
    visual->put_Scale(wc::N::Vector3{value, value, 1});
    visual->put_Offset(wc::N::Vector3{0, shiftY * scale, 0});
}

bool Surface::SlideContent(float from, float to, double seconds, int steps) {
    if (!content.visual) return false;
    auto visual = AsVisual(content.visual);
    if (seconds <= 0) {
        wc::StopSlide(visual.Get());
        return true;
    }
    return wc::Slide(visual.Get(), {from * scale, 0, 0}, {to * scale, 0, 0}, seconds, steps);
}

void Surface::SetContentClip(ID2D1Geometry* outline) {
    if (!content.visual) return;
    if (!outline) {
        AsVisual(content.visual)->put_Clip(nullptr);
        return;
    }
    Com<ID2D1TransformedGeometry> pixels;
    Graphics::Instance().D2DFactory()->CreateTransformedGeometry(outline, D2D1::Matrix3x2F::Scale(scale, scale), pixels.Put());
    if (!pixels) return;
    auto clip = wc::Compositor::Instance().GeometryClip(pixels.As<ID2D1Geometry>().Get());
    if (clip) AsVisual(content.visual)->put_Clip(clip.Get());
}

void Surface::Show() {
    if (shown) return;
    shown = true;
    ApplyRootOpacity();
    ShowWindow(window, SW_SHOWNOACTIVATE);
    if (raised) raised(window);
}

void Surface::Hide() {
    if (!shown) return;
    touch.Cancel();
    if (elasticActive) {
        // Win32 window placement and the composition transform reach DWM separately.
        // Empty the native viewport before hiding, so the compositor cannot show a
        // stale glass backing (or its padded HWND) between those updates.
        if (HRGN empty = CreateRectRgn(0, 0, 0, 0)) {
            if (!SetWindowRgn(window, empty, FALSE)) DeleteObject(empty);
        }
        // Reapply the region on the next pose, even if its geometry has not changed.
        input = RECT{};
    }
    ShowWindow(window, SW_HIDE);
    shown = false;
    ApplyRootOpacity();
    Graphics::Instance().RestSoon();
}

bool Surface::ReleaseHiddenDrawing() {
    if (shown)
        return false;
    if (pixelWidth == 0 && pixelHeight == 0)
        return true;
    bool released = true;
    for (auto* layer : {&content, &plate}) {
        if (!layer->surface)
            continue;
        layer->visual->put_Brush(nullptr);
        layer->brush.Reset();
        if (auto closable = layer->surface.As<ABI::Windows::Foundation::IClosable>()) {
            if (FAILED(closable->Close()))
                released = false;
        }
        layer->surface.Reset();
    }
    // Keep the window, visuals and geometry. Place recreates backing even at the same screen rectangle.
    pixelWidth = 0;
    pixelHeight = 0;
    return released;
}

void Surface::Paint(Layer& layer, const DrawFn& draw, const RECT* part) {
    if (!layer.surface || pixelWidth <= 0) return;
    ++drawings;
    Com<wc::ICompositionDrawingSurfaceInterop> drawing;
    if (FAILED(layer.surface->QueryInterface(wc::IID_DrawingSurfaceInterop, drawing.PutVoid()))) return;
    Com<ID2D1DeviceContext> context;
    POINT offset{};
    HRESULT hr = drawing->BeginDraw(part, __uuidof(ID2D1DeviceContext), context.PutVoid(), &offset);
    if (FAILED(hr)) {
        Failed("BeginDraw", hr);
        return;
    }
    // BeginDraw can return a reused atlas context: establish raster state before every owner paints.
    context->SetDpi(96, 96);
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (part) {
        // The offset is where the part begins.
        offset.x -= part->left;
        offset.y -= part->top;
        context->SetTransform(D2D1::Matrix3x2F::Translation(float(offset.x), float(offset.y)));
        context->PushAxisAlignedClip(D2D1::RectF(float(part->left), float(part->top), float(part->right), float(part->bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    // The premultiplied compositor target uses default grayscale text antialiasing.
    // The surface may be part of an atlas, hence the offset; the drawing itself works in DIPs.
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(float(offset.x), float(offset.y)));
    context->Clear(D2D1::ColorF(colour::kBlack, 0));
    if (&layer == &content) {
        painting = context.Get();
        context->GetTransform(&paintBase);
    }
    draw(context.Get());
    painting = nullptr;
    if (part) context->PopAxisAlignedClip();
    // A drawing error loses the whole picture: say so.
    hr = drawing->EndDraw();
    if (FAILED(hr)) Failed("EndDraw", hr);
}

void Surface::Failed(const char* step, HRESULT hr) {
    Log("surface", std::string(step) + " failed " + std::to_string(long(hr)));
    if (recovery::DeviceGone(hr) || Graphics::Instance().Lost()) recovery::DeviceLost(hr);
}

void Surface::Draw(const DrawFn& draw) {
    for (auto& claim : claims) claim.again = false;
    Paint(content, draw);
    std::vector<std::shared_ptr<std::function<void()>>> left;
    for (const auto& claim : claims)
        if (auto gone = claim.gone.lock(); gone && !claim.again) left.push_back(std::move(gone));
    std::erase_if(claims, [](const Claimed& claim) { return !claim.again || claim.gone.expired(); });
    for (const auto& gone : left) (*gone)();
}

void Surface::Claim(const std::shared_ptr<std::function<void()>>& gone) {
    for (auto& claim : claims)
        if (claim.gone.lock() == gone) {
            claim.again = true;
            return;
        }
    claims.push_back({gone, true});
}

bool Surface::Where(ID2D1DeviceContext* context, Spot& spot) const {
    if (!painting || context != painting) return false;
    D2D1_MATRIX_3X2_F now{};
    context->GetTransform(&now);
    if (now._12 != 0 || now._21 != 0 || now._11 != now._22 || now._11 <= 0) return false;
    spot = {now._11 / paintBase._11, (now._31 - paintBase._31) / paintBase._11, (now._32 - paintBase._32) / paintBase._22};
    return true;
}

void Surface::DrawPart(const D2D1_RECT_F& part, const DrawFn& draw) {
    const RECT pixels{std::max(0L, LONG(std::floor(part.left * scale))), std::max(0L, LONG(std::floor(part.top * scale))),
                      std::min(LONG(pixelWidth), LONG(std::ceil(part.right * scale))), std::min(LONG(pixelHeight), LONG(std::ceil(part.bottom * scale)))};
    if (pixels.right > pixels.left && pixels.bottom > pixels.top) Paint(content, draw, &pixels);
}

void Surface::DrawPlate(const DrawFn& draw) {
    UpdateBackdrop();
    Paint(plate, draw);
}

// The live backdrop as it is, or through the liquid glass's blur and saturation lift; changed only with the style.
void Surface::UpdateBackdrop() {
    if (!backdrop) return;
    float blur = 0, saturation = 1;
    bool vivid = style::LiquidBackdrop(dockGlass, blur, saturation);
    bool custom = customBlur >= 0;
    if (custom) {
        blur = std::clamp(customBlur, 0.f, 40.f);
        saturation = 1;
        vivid = blur > 0;
    }
    int key = (custom ? 100000 : 0) + (vivid ? int(blur) * 1000 + int(saturation * 100) : 0);
    if (key == backdropKey) return;
    backdropKey = key;
    auto live = wc::Compositor::Instance().HostBackdrop();
    if (!live) return;
    Com<wc::C::ICompositionBrush> brush;
    if (vivid) brush = wc::VividBackdrop(live.Get(), blur, saturation);
    backdrop->put_Brush(brush ? brush.Get() : live.Get());
}

void Surface::SetPlateOpacity(float opacity) {
    if (plate.visual) AsVisual(plate.visual)->put_Opacity(opacity);
}

void Surface::SetBackdropOpacity(float opacity) {
    backdropOpacity = opacity;
    if (backdrop) AsVisual(backdrop)->put_Opacity(backdropHidden ? 0 : opacity);
}

void Surface::SetBackdropHidden(bool hidden) {
    if (hidden == backdropHidden) return;
    backdropHidden = hidden;
    SetBackdropOpacity(backdropOpacity);
}

void Surface::SetSmoothViewport(bool enabled) {
    if (smoothViewport == enabled) return;
    smoothViewport = enabled;
    multiInputOutline.Reset();
    glassRadius = -1;
    input = {};
    if (!glass) return;
    // The host backdrop sprite must keep a direct clip: putting a geometric clip
    // on its parent can turn real background sampling into a flat material.
    // Reuse the same contour on a separate tint/foreground container instead.
    const auto tint = AsVisual(plate.visual), foreground = AsVisual(content.visual);
    if (enabled) {
        Check(wc::Compositor::Instance().Get()->CreateContainerVisual(inkViewport.Put()), "create upper ink viewport");
        RemoveChild(root.Get(), tint.Get());
        RemoveChild(root.Get(), foreground.Get());
        AddChild(inkViewport.Get(), tint.Get());
        AddChild(inkViewport.Get(), foreground.Get());
        AddChild(root.Get(), AsVisual(inkViewport).Get());
    } else if (inkViewport) {
        RemoveChild(inkViewport.Get(), tint.Get());
        RemoveChild(inkViewport.Get(), foreground.Get());
        RemoveChild(root.Get(), AsVisual(inkViewport).Get());
        inkViewport.Reset();
        AddChild(root.Get(), tint.Get());
        AddChild(root.Get(), foreground.Get());
    }
}

void Surface::ApplyGlassClip(ID2D1Geometry* pixels) {
    if (!pixels) return;
    auto clip = wc::Compositor::Instance().GeometryClip(pixels);
    if (!clip) return;
    if (auto visual = AsVisual(backdrop)) visual->put_Clip(clip.Get());
    if (auto visual = AsVisual(inkViewport)) visual->put_Clip(clip.Get());
}

void Surface::SetGlassShape(const D2D1_RECT_F& shape, float radius, bool squircle) {
    if (!glass || !backdrop) return;
    if (radius == glassRadius && squircle == glassSquircle && shape.left == glassShape.left && shape.top == glassShape.top && shape.right == glassShape.right &&
        shape.bottom == glassShape.bottom)
        return;
    multiInputOutline.Reset();
    glassShape = shape;
    glassRadius = radius;
    glassSquircle = squircle;
    // The clip lives in the visual's pixels.
    D2D1_RECT_F pixels = D2D1::RectF(shape.left * scale, shape.top * scale, shape.right * scale, shape.bottom * scale);
    Com<ID2D1Geometry> outline;
    if (squircle) {
        auto path = Squircle(pixels, radius * scale);
        if (path) outline = path.As<ID2D1Geometry>();
    } else {
        float r = std::min(radius * scale, std::min(pixels.right - pixels.left, pixels.bottom - pixels.top) / 2);
        Com<ID2D1RoundedRectangleGeometry> rounded;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(pixels, r, r), rounded.Put());
        if (rounded) outline = rounded.As<ID2D1Geometry>();
    }
    ApplyGlassClip(outline.Get());
}

void Surface::SetGlassOutline(ID2D1Geometry* outline) {
    if (!glass || !backdrop || !outline) return;
    // The next rounded shape is applied again.
    glassRadius = -1;
    if (smoothViewport) outline->QueryInterface(__uuidof(ID2D1Geometry), multiInputOutline.PutVoid());
    Com<ID2D1TransformedGeometry> pixels;
    Graphics::Instance().D2DFactory()->CreateTransformedGeometry(outline, D2D1::Matrix3x2F::Scale(scale, scale), pixels.Put());
    ApplyGlassClip(pixels.Get());
}

void Surface::SetInputArea(const D2D1_RECT_F& area,float corner) {
    RECT next{LONG(area.left * scale), LONG(area.top * scale), LONG(area.right * scale + 1), LONG(area.bottom * scale + 1)};
    const int diameter=std::max(0,int(std::lround(2*corner*scale)));
    if (EqualRect(&next, &input) && inputCorner==diameter) return;
    input = next;inputCorner=diameter;
    ApplyInputRegion();
}

void Surface::ApplyInputRegion() {
    const int fringe = ViewportFringe();
    HRGN region = nullptr;
    if (!acceptsInput && presentationOpacity <= .01f) region = CreateRectRgn(0, 0, 0, 0);
    else if (elasticActive || inputCorner) {
        const int x = elasticActive ? elasticCornerX : inputCorner;
        const int y = elasticActive ? elasticCornerY : inputCorner;
        const int end = elasticActive ? 1 : 0;
        // Grow only the native silhouette around the same curve center; the
        // visual owns coverage and the analytic hit still owns the original edge.
        region = CreateRoundRectRgn(input.left - fringe, input.top - fringe, input.right + end + fringe,
                                    input.bottom + end + fringe, x + 2 * fringe, y + 2 * fringe);
    } else region = CreateRectRgn(input.left, input.top, input.right, input.bottom);
    if (region && !SetWindowRgn(window, region, FALSE)) DeleteObject(region);
}

void Surface::ElasticPose(float x,float y,float w,float h,float designW,float designH,float corner) {
    if(designW<=0 || designH<=0 || w<=0 || h<=0)return;
    float sx=w/designW,sy=h/designH;
    if(elasticActive && !IsRectEmpty(&input) && x==elasticX && y==elasticY && sx==elasticSX && sy==elasticSY)return;
    SetAnchor(0,0);
    elasticActive=true;elasticX=x;elasticY=y;elasticSX=sx;elasticSY=sy;
    if(auto visual=AsVisual(root)){
        visual->put_CenterPoint(wc::N::Vector3{0,0,0});
        visual->put_Scale(wc::N::Vector3{sx,sy,1});visual->put_Offset(wc::N::Vector3{x*scale,y*scale,0});
    }
    RECT next{LONG(std::floor(x*scale)),LONG(std::floor(y*scale)),LONG(std::ceil((x+w)*scale)),LONG(std::ceil((y+h)*scale))};
    int cx=std::max(1,int(2*corner*sx*scale)),cy=std::max(1,int(2*corner*sy*scale));
    if(!EqualRect(&next,&input)||cx!=elasticCornerX||cy!=elasticCornerY){
        input=next;inputCorner=0;elasticCornerX=cx;elasticCornerY=cy;
        ApplyInputRegion();
    }
}
void Surface::ResetElasticPose(){
    if(!elasticActive)return;
    if(auto visual=AsVisual(root)){visual->put_Scale(wc::N::Vector3{1,1,1});visual->put_Offset(wc::N::Vector3{0,0,0});}
    elasticActive=false;elasticSX=elasticSY=1;elasticX=elasticY=0;elasticCornerX=elasticCornerY=0;
    input={-1,-1,-1,-1};
    if(scale>0)SetInputArea(D2D1::RectF(0,0,pixelWidth/scale,pixelHeight/scale));
}
bool Surface::VisibleFootprint(RECT& screen)const{
    if(!shown || !GetWindowRect(window,&screen))return false;
    if(elasticActive){const LONG x=screen.left,y=screen.top;screen=input;OffsetRect(&screen,x,y);}
    return true;
}
bool Surface::ElasticContains(POINT p)const{
    if(!shown || !ScreenToClient(window,&p))return false;
    if (multiInputOutline) {
        BOOL hit = FALSE;
        return SUCCEEDED(multiInputOutline->FillContainsPoint({p.x / scale, p.y / scale}, nullptr, .1f, &hit)) && hit;
    }
    if(!elasticActive && !inputCorner){RECT r{};GetClientRect(window,&r);return PtInRect(&r,p);}
    if(!PtInRect(&input,p))return false;
    float rx=std::min((input.right-input.left)*.5f,(elasticActive?elasticCornerX:inputCorner)*.5f),ry=std::min((input.bottom-input.top)*.5f,(elasticActive?elasticCornerY:inputCorner)*.5f);
    if(rx<1||ry<1)return true;
    float dx=(p.x-std::clamp(float(p.x),input.left+rx,input.right-rx))/rx,dy=(p.y-std::clamp(float(p.y),input.top+ry,input.bottom-ry))/ry;
    return dx*dx+dy*dy<=1;
}
// Showing a window and committing its visuals reach DWM separately: a window that comes back would show
// the picture it was hidden with for one frame. While hidden the tree therefore stays empty.
void Surface::ApplyRootOpacity() {
    if (auto visual = AsVisual(root)) visual->put_Opacity(shown ? presentationOpacity * sceneOpacity : 0.f);
    // The pictures over the window go with it.
    auto* device = Graphics::Instance().Composition();
    Com<IDCompositionEffectGroup> group;
    if (!over || !device || FAILED(device->CreateEffectGroup(group.Put()))) return;
    group->SetOpacity(shown ? presentationOpacity * sceneOpacity : 0.f);
    over->SetEffect(group.Get());
    device->Commit();
}

void Surface::SetScenePresentation(float opacity, bool receive) {
    const float alpha = std::clamp(opacity, 0.f, 1.f);
    if (sceneOpacity == alpha && sceneInput == receive) return;
    const bool releaseInput = sceneInput && !receive;
    sceneOpacity = alpha;
    sceneInput = receive;
    if (releaseInput) {
        touch.Cancel();
        if (GetCapture() == window) ReleaseCapture();
    }
    ApplyRootOpacity();
}

void Surface::SetPresentation(float opacity, bool receive) {
    const bool wasDrawn = presentationOpacity > .01f;
    presentationOpacity = std::clamp(opacity, 0.f, 1.f);
    ApplyRootOpacity();
    if (acceptsInput == receive && wasDrawn == (presentationOpacity > .01f)) return;
    acceptsInput = receive;
    if (smoothViewport) {
        ApplyInputRegion();
        return;
    }
    HRGN region = !receive && presentationOpacity <= .01f ? CreateRectRgn(0,0,0,0) :
        inputCorner ? CreateRoundRectRgn(input.left,input.top,input.right,input.bottom,inputCorner,inputCorner) :
        CreateRectRgn(input.left,input.top,input.right,input.bottom);
    if (!SetWindowRgn(window, region, FALSE)) DeleteObject(region);
}

}  // namespace otb
