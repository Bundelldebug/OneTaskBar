#include "ui/IconShape.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>
#include <optional>
#include <vector>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"

namespace otb {

namespace {

constexpr double kExponent = 2.8;

D2D1_POINT_2F At(int index, int count) {
    double angle = index * 3.14159265358979323846 * 2 / count;
    double x = std::sin(angle), y = -std::cos(angle), power = 2 / kExponent;
    auto signedPower = [](double value, double p) { return std::abs(value) < 1e-12 ? 0.0 : (value < 0 ? -1 : 1) * std::pow(std::abs(value), p); };
    return D2D1::Point2F(float(50 + 50 * signedPower(x, power)), float(50 + 50 * signedPower(y, power)));
}

struct Analysis {
    bool squircle = false, fullArtwork = false;
    std::optional<D2D1_COLOR_F> edge;
    std::optional<D2D1_RECT_F> box;  // in 64-px sample coordinates
};

// Raster(source, 64) + Pixels: the icon scaled to fit 64x64, centred, as straight BGRA.
std::vector<BYTE> Sample(IWICBitmapSource* source) {
    std::vector<BYTE> data(64 * 64 * 4, 0);
    auto* wic = Graphics::Instance().Wic();
    UINT w = 0, h = 0;
    if (FAILED(source->GetSize(&w, &h)) || !w || !h) return data;
    // WPF's high-quality downscale is a box (Fant) filter; a linear one aliases a 256 px logo and counts more pixels
    // as opaque, which changes what the theme decides.
    double scale = 64.0 / std::max(w, h);
    UINT sw = std::max(1u, UINT(std::lround(w * scale))), sh = std::max(1u, UINT(std::lround(h * scale)));
    Com<IWICFormatConverter> converter;
    Com<IWICBitmapScaler> scaler;
    if (FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(wic->CreateBitmapScaler(scaler.Put())) || FAILED(scaler->Initialize(converter.Get(), sw, sh, WICBitmapInterpolationModeFant)))
        return data;
    std::vector<BYTE> scaled(size_t(sw) * sh * 4);
    if (FAILED(scaler->CopyPixels(nullptr, sw * 4, UINT(scaled.size()), scaled.data()))) return data;
    UINT left = (64 - sw) / 2, top = (64 - sh) / 2;
    for (UINT y = 0; y < sh && top + y < 64; ++y)
        std::copy(scaled.begin() + size_t(y) * sw * 4, scaled.begin() + size_t(y + 1) * sw * 4, data.begin() + (size_t(top + y) * 64 + left) * 4);
    // Straight alpha, as the C# Bgra32 conversion.
    for (size_t i = 0; i < data.size(); i += 4) {
        BYTE a = data[i + 3];
        if (a == 0 || a == 255) continue;
        for (int c = 0; c < 3; ++c) data[i + c] = BYTE(std::min(255, data[i + c] * 255 / a));
    }
    return data;
}

int Alpha(const std::vector<BYTE>& data, int x, int y) { return data[(y * 64 + x) * 4 + 3]; }

std::optional<D2D1_RECT_F> FindFilledBox(const std::vector<BYTE>& data) {
    int left = 64, top = 64, right = -1, bottom = -1, solid = 0;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            if (Alpha(data, x, y) < 112) continue;
            ++solid;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    int w = right - left + 1, h = bottom - top + 1;
    if (w < 16 || h < 16 || std::abs(w - h) > std::max(w, h) * .12) return std::nullopt;
    if (solid / double(w * h) < .86) return std::nullopt;
    return D2D1::RectF(float(left), float(top), float(left + w), float(top + h));
}

// How far the outline stays inside its bounds along the four diagonals, as a share of the width; antialiased pixels
// count by their coverage. Ours is about .11. A rounded square with tighter corners (Antigravity, Google Play: .07-.09)
// passes the other tests but looks squarer than its neighbours, so it is shaped like any other tile.
constexpr double kCornerDepth = .097;

double CornerDepth(const std::vector<BYTE>& data, int left, int top, int w, int h) {
    double total = 0;
    for (int dx : {1, -1})
        for (int dy : {1, -1}) {
            int x = dx > 0 ? left : left + w - 1, y = dy > 0 ? top : top + h - 1;
            for (int k = 0; k < std::min(w, h) / 2; ++k) {
                int alpha = Alpha(data, x + dx * k, y + dy * k);
                total += 1 - alpha / 255.0;
                if (alpha >= 250) break;
            }
        }
    return total / 4 / w;
}

bool DetectSquircle(const std::vector<BYTE>& data) {
    int left = 64, top = 64, right = -1, bottom = -1;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            if (Alpha(data, x, y) < 112) continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    int w = right - left + 1, h = bottom - top + 1;
    if (w < 16 || h < 16 || std::abs(w - h) > std::max(w, h) * .12) return false;
    int solid = 0;
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
            if (Alpha(data, x, y) > 112) ++solid;
    // A circle occupies about 79 % of its bounds; a continuous-corner tile occupies more.
    if (solid / double(w * h) < .855) return false;
    int corners = 0;
    for (int x : {left + 1, right - 1})
        for (int y : {top + 1, bottom - 1})
            if (Alpha(data, x, y) > 112) ++corners;
    if (corners > 1) return false;
    // The bowed sides of the reference: the boundary is about 9 % inset at 1/8 height.
    int probeY = top + std::max(1, int(std::lround((h - 1) * .125)));
    int edge = left;
    while (edge <= right && Alpha(data, edge, probeY) < 112) ++edge;
    double edgeInset = (edge - left) / double(w);
    if (edgeInset < .045 || edgeInset > .135) return false;
    int inset = std::max(1, int(std::lround(w * .13)));
    for (int y : {top + int(h * .12), bottom - int(h * .12)})
        if (Alpha(data, left + inset, y) < 112 || Alpha(data, right - inset, y) < 112) return false;
    for (int x : {left + int(w * .12), right - int(w * .12)})
        if (Alpha(data, x, top + inset) < 112 || Alpha(data, x, bottom - inset) < 112) return false;
    return CornerDepth(data, left, top, w, h) >= kCornerDepth;
}

Analysis Analyze(const std::vector<BYTE>& data) {
    Analysis value;
    value.squircle = DetectSquircle(data);
    int opaque = 0, edgeCount = 0, best = 0;
    std::vector<int> count(512), red(512), green(512), blue(512);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            int offset = (y * 64 + x) * 4;
            if (data[offset + 3] < 224) continue;
            ++opaque;
            bool boundary = x < 2 || y < 2 || x > 61 || y > 61;
            if (!boundary)
                boundary = Alpha(data, x - 2, y) < 224 || Alpha(data, x + 2, y) < 224 || Alpha(data, x, y - 2) < 224 || Alpha(data, x, y + 2) < 224;
            if (!boundary) continue;
            int bucket = (data[offset + 2] >> 5) * 64 + (data[offset + 1] >> 5) * 8 + (data[offset] >> 5);
            ++count[bucket];
            red[bucket] += data[offset + 2];
            green[bucket] += data[offset + 1];
            blue[bucket] += data[offset];
            ++edgeCount;
            if (count[bucket] > count[best]) best = bucket;
        }
    value.box = FindFilledBox(data);
    if ((opaque > 4096 * .68 || value.box) && edgeCount > 0 && count[best] > edgeCount * .35)
        value.edge = D2D1::ColorF(red[best] / count[best] / 255.f, green[best] / count[best] / 255.f, blue[best] / count[best] / 255.f);
    value.fullArtwork = opaque > 4096 * .96;
    return value;
}

// Artwork that is not a filled shape sits on white; a mark that is nearly all white gets black (ReadBackground).
D2D1_COLOR_F Background(const std::vector<BYTE>& data) {
    int visible = 0, contrasting = 0;
    for (size_t i = 0; i < data.size(); i += 4) {
        if (data[i + 3] < 112) continue;
        ++visible;
        double light = (data[i + 2] * .213 + data[i + 1] * .715 + data[i] * .072) / 255;
        if (light < .8) ++contrasting;
    }
    bool invisibleOnWhite = visible > 0 && contrasting < visible * .06;
    return invisibleOnWhite ? D2D1::ColorF(0, 0, 0) : D2D1::ColorF(1, 1, 1);
}

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

// CompactArtwork: Microsoft's own apps and a few system tools keep the larger artwork.
bool Compact(const std::wstring& identity) {
    std::wstring id = Lower(identity);
    if (id.rfind(L"microsoft.", 0) == 0 || id.rfind(L"microsoftcorporationii.", 0) == 0) return false;
    std::wstring file = id.substr(id.find_last_of(L"\\/") == std::wstring::npos ? 0 : id.find_last_of(L"\\/") + 1);
    for (const wchar_t* name : {L"explorer.exe", L"notepad.exe", L"mspaint.exe", L"calc.exe", L"control.exe", L"taskmgr.exe", L"powershell.exe", L"cmd.exe"})
        if (file == name) return false;
    return true;
}

bool Spotify(const std::wstring& identity) {
    std::wstring id = Lower(identity);
    if (id.rfind(L"spotifyab.spotifymusic_", 0) == 0 || id == L"spotify") return true;
    std::wstring file = id.substr(id.find_last_of(L"\\/") == std::wstring::npos ? 0 : id.find_last_of(L"\\/") + 1);
    return file == L"spotify.exe";
}

Com<ID2D1DeviceContext>& OffscreenContext() {
    static Com<ID2D1DeviceContext> context;
    return context;
}
Com<ID2D1PathGeometry>& UnitOutline() {
    static Com<ID2D1PathGeometry> outline;
    return outline;
}
ID2D1Device*& OffscreenOwner() {
    static ID2D1Device* owner = nullptr;
    return owner;
}

ID2D1DeviceContext* Offscreen() {
    auto& context = OffscreenContext();
    auto& owner = OffscreenOwner();
    auto* device = Graphics::Instance().D2D();
    if (!context || owner != device) {
        context = {};
        owner = device;
        if (device) device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, context.Put());
    }
    return context.Get();
}

}  // namespace

void iconshape::Release() {
    UnitOutline().Reset();
    OffscreenContext() = {};
    OffscreenOwner() = nullptr;
}

Com<ID2D1PathGeometry> iconshape::Squircle(const D2D1_RECT_F& box) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return {};
    float sx = (box.right - box.left) / 100, sy = (box.bottom - box.top) / 100;
    auto map = [&](D2D1_POINT_2F p) { return D2D1::Point2F(box.left + p.x * sx, box.top + p.y * sy); };
    const int count = 96;
    sink->BeginFigure(map(At(0, count)), D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 0; i < count; ++i) {
        D2D1_POINT_2F previous = At(i - 1, count), start = At(i, count), end = At(i + 1, count), next = At(i + 2, count);
        D2D1_POINT_2F first = D2D1::Point2F(start.x + (end.x - previous.x) / 6, start.y + (end.y - previous.y) / 6);
        D2D1_POINT_2F second = D2D1::Point2F(end.x - (next.x - start.x) / 6, end.y - (next.y - start.y) / 6);
        sink->AddBezier(D2D1::BezierSegment(map(first), map(second), map(end)));
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return path;
}

void iconshape::FillSquircle(ID2D1DeviceContext* context, const D2D1_RECT_F& box, ID2D1Brush* brush) {
    auto& outline = UnitOutline();
    if (!outline)
        outline = Squircle(D2D1::RectF(0, 0, 100, 100));
    if (!outline || !brush)
        return;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale((box.right - box.left) / 100, (box.bottom - box.top) / 100) *
                          D2D1::Matrix3x2F::Translation(box.left, box.top) * before);
    context->FillGeometry(outline.Get(), brush);
    context->SetTransform(before);
}

namespace {

std::wstring LowerText(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

// The per-app rules of the C# icon editor (Data\icon-overrides\icons.json), by identity, ignoring case.
struct Rule {
    int mode = 0;  // 1 original, 2 tile of the original, 3 tile of a custom image, 4 custom image as it is
    std::optional<D2D1_COLOR_F> color;
    int percent = 100;
    std::wstring image;  // a file in the icon-overrides folder
};

std::optional<D2D1_COLOR_F> ParseColor(const std::wstring& text) {
    if (text.size() != 7 && text.size() != 9) return std::nullopt;
    if (text[0] != L'#') return std::nullopt;
    unsigned long value = std::wcstoul(text.c_str() + 1, nullptr, 16);
    float a = 1;
    if (text.size() == 9) {
        a = ((value >> 24) & 255) / 255.f;
        value &= 0xFFFFFF;
    }
    return D2D1::ColorF(((value >> 16) & 255) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f, a);
}

std::optional<std::map<std::wstring, Rule>> loadedRules;

const std::map<std::wstring, Rule>& Rules() {
    if (!loadedRules) loadedRules = [] {
        std::map<std::wstring, Rule> result;
        Json document = Json::ReadFile(LegacyDataFolder() + L"\\icon-overrides\\icons.json");
        for (const auto& row : document.Items()) {
            std::wstring identity = row["Identity"].String();
            if (identity.empty()) continue;
            Rule rule;
            rule.mode = std::clamp(int(row["Mode"].Number()), 0, 4);
            rule.color = ParseColor(row["Color"].String());
            rule.percent = std::clamp(int(row["ArtworkPercent"].Number(100)), 40, 100);
            std::wstring name = row["ImageName"].String();
            // Only the editor's own files (64 hex digits + .png), as AppIconOverrides.Image checks.
            bool valid = name.size() == 68 && LowerText(name.substr(64)) == L".png" &&
                         std::all_of(name.begin(), name.begin() + 64, [](wchar_t c) { return iswxdigit(c) && !iswupper(c); });
            if (valid) rule.image = LegacyDataFolder() + L"\\icon-overrides\\" + name;
            result[LowerText(identity)] = rule;
        }
        return result;
    }();
    return *loadedRules;
}

Com<IWICBitmapSource> LoadImageFile(const std::wstring& path) {
    Com<IWICBitmapSource> result;
    if (path.empty()) return result;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmap> copy;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.Put())) &&
        SUCCEEDED(decoder->GetFrame(0, frame.Put())) && SUCCEEDED(wic->CreateBitmapFromSource(frame.Get(), WICBitmapCacheOnLoad, copy.Put())))
        result = copy.template As<IWICBitmapSource>();
    return result;
}

Com<ID2D1Bitmap> Plain(ID2D1DeviceContext* context, IWICBitmapSource* source) {
    Com<ID2D1Bitmap> plain;
    Com<IWICFormatConverter> converter;
    auto* wic = Graphics::Instance().Wic();
    if (SUCCEEDED(wic->CreateFormatConverter(converter.Put())) &&
        SUCCEEDED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)))
        context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, plain.Put());
    return plain;
}

static Com<ID2D1Bitmap> RenderIconLight(ID2D1DeviceContext*& draw, auto& target, auto& shape) {
    // The bevel: three widening strokes, light along the top and shade along the bottom, inside the outline.
    const float widths[] = {11, 6.5f, 3}, light[] = {.10f, .16f, .26f}, shade[] = {.06f, .10f, .16f};
    for (int i = 0; i < 3; ++i) {
        D2D1_GRADIENT_STOP stops[] = {
            {0.f, D2D1::ColorF(1, 1, 1, std::min(1.f, light[i] * 2.2f))},
            {.35f, D2D1::ColorF(1, 1, 1, light[i] * .5f)},
            {.55f, D2D1::ColorF(0, 0, 0, 0)},
            {1.f, D2D1::ColorF(0, 0, 0, shade[i])},
        };
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> rim;
        if (FAILED(draw->CreateGradientStopCollection(stops, 4, collection.Put()))) continue;
        // Relative to the outline's bounds (2..98): (.3, 0) -> (.7, 1).
        draw->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(2 + 96 * .3f, 2), D2D1::Point2F(2 + 96 * .7f, 98)),
                                        collection.Get(), rim.Put());
        if (rim) draw->DrawGeometry(shape.Get(), rim.Get(), widths[i]);
    }
    draw->PopLayer();
    draw->SetTransform(D2D1::Matrix3x2F::Identity());
    HRESULT done = draw->EndDraw();
    draw->SetTarget(nullptr);
    if (FAILED(done)) return {};
    return Com<ID2D1Bitmap>(target.template As<ID2D1Bitmap>());
}

// Draws `source` into a squircle tile of `tint` at `pixels`. `image` is where the artwork goes in the 100-unit drawing.
Com<ID2D1Bitmap> RenderTile(IWICBitmapSource* source, int pixels, D2D1_COLOR_F tint, const D2D1_RECT_F& image) {
    auto* draw = Offscreen();
    if (!draw) return {};
    Com<ID2D1Bitmap1> target;
    auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(draw->CreateBitmap(D2D1::SizeU(pixels, pixels), nullptr, 0, properties, target.Put()))) return {};
    Com<ID2D1Bitmap> art = Plain(draw, source);
    auto shape = iconshape::Squircle(D2D1::RectF(2, 2, 98, 98));
    if (!art || !shape) return {};
    // The drawing lives in a 100-unit box with the squircle at (2, 2, 96, 96); the WPF Image stretches the drawn bounds
    // (the squircle) over the whole icon, so 2..98 maps to 0..pixels.
    float unit = pixels / 96.f;
    draw->SetTarget(target.Get());
    draw->SetDpi(96, 96);
    draw->BeginDraw();
    draw->Clear(D2D1::ColorF(0, 0, 0, 0));
    draw->SetTransform(D2D1::Matrix3x2F::Translation(-2, -2) * D2D1::Matrix3x2F::Scale(unit, unit));
    Com<ID2D1SolidColorBrush> fill;
    draw->CreateSolidColorBrush(tint, fill.Put());
    draw->FillGeometry(shape.Get(), fill.Get());
    draw->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), shape.Get()), nullptr);
    draw->DrawBitmap(art.Get(), image, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    return RenderIconLight(draw, target, shape);
}

D2D1_SIZE_F SizeOf(IWICBitmapSource* source) {
    UINT w = 0, h = 0;
    source->GetSize(&w, &h);
    return D2D1::SizeF(w ? float(w) : 100.f, h ? float(h) : 100.f);
}

// AppIconShape.Tile: the artwork at `percent` of the tile, centred, on `tint` (or the artwork's background colour).
Com<ID2D1Bitmap> Tile(IWICBitmapSource* source, int pixels, std::optional<D2D1_COLOR_F> tint, int percent) {
    D2D1_COLOR_F colour = tint ? *tint : Background(Sample(source));
    auto size = SizeOf(source);
    float amount = std::clamp(percent, 40, 100) / 100.f;
    float scale = 96 * amount / std::max(size.width, size.height);
    float w = size.width * scale, h = size.height * scale;
    return RenderTile(source, pixels, colour, D2D1::RectF(50 - w / 2, 50 - h / 2, 50 + w / 2, 50 + h / 2));
}

// AppIconShape.Automatic.
Com<ID2D1Bitmap> Automatic(IWICBitmapSource* source, int pixels, bool compact, const Analysis& analysis, const std::vector<BYTE>& data) {
    if (analysis.box) {
        // Filled: the square artwork becomes the tile and reaches 4 % past the outline.
        const float reach = 96 * 1.04f;
        D2D1_RECT_F box = *analysis.box;
        auto size = SizeOf(source);
        float bw = box.right - box.left, bh = box.bottom - box.top;
        float sample = 64 / std::max(size.width, size.height);
        float scale = reach / std::min(bw, bh);
        float drawnWidth = size.width * sample * scale, drawnHeight = size.height * sample * scale;
        float x = 50 + ((64 - size.width * sample) / 2 - (box.left + bw / 2)) * scale;
        float y = 50 + ((64 - size.height * sample) / 2 - (box.top + bh / 2)) * scale;
        return RenderTile(source, pixels, analysis.edge ? *analysis.edge : Background(data), D2D1::RectF(x, y, x + drawnWidth, y + drawnHeight));
    }
    if (analysis.edge) return Tile(source, pixels, analysis.edge, compact ? 92 : 100);
    return Tile(source, pixels, std::nullopt, analysis.fullArtwork ? (compact ? 92 : 100) : (compact ? 72 : 78));
}

}  // namespace

namespace {

// AppIconTheme.Preview for one rule.
Com<ID2D1Bitmap> Apply(ID2D1DeviceContext* context, IWICBitmapSource* original, int pixels, const std::wstring& identity, int mode,
                       std::optional<D2D1_COLOR_F> colour, int percent, IWICBitmapSource* custom, bool squircle) {
    Com<ID2D1Bitmap> result;
    if (mode >= 3 && custom) {
        if (mode == 4) return Plain(context, custom);
        result = Tile(custom, pixels, colour, percent);
        return result ? result : Plain(context, custom);
    }
    if (!original) return {};
    if (mode == 1 || !squircle) return Plain(context, original);
    if (mode == 2) {
        result = Tile(original, pixels, colour, percent);
        return result ? result : Plain(context, original);
    }
    auto data = Sample(original);
    Analysis analysis = Analyze(data);
    if (analysis.squircle) return Plain(context, original);
    if (Spotify(identity)) result = Tile(original, pixels, D2D1::ColorF(0, 0, 0), 72);
    else result = Automatic(original, pixels, Compact(identity), analysis, data);
    return result ? result : Plain(context, original);
}

}  // namespace

Com<ID2D1Bitmap> iconshape::Theme(ID2D1DeviceContext* context, IWICBitmapSource* original, int pixels, const std::wstring& identity,
                                  bool squircle) {
    if (!original) return {};
    // AppIconTheme.Resolve: the saved rule, if any.
    const Rule* rule = nullptr;
    auto found = Rules().find(LowerText(identity));
    if (found != Rules().end()) rule = &found->second;
    Com<IWICBitmapSource> custom;
    if (rule && rule->mode >= 3) custom = LoadImageFile(rule->image);
    return Apply(context, original, pixels, identity, rule ? rule->mode : 0, rule ? rule->color : std::nullopt, rule ? rule->percent : 100, custom.Get(),
                 squircle);
}

void iconshape::Draw(ID2D1DeviceContext* context, Com<ID2D1Bitmap>& result, IWICBitmapSource* original, int pixels, const std::wstring& identity,
                     const Choice& choice, IWICBitmapSource* custom, bool squircle) {
    result = Apply(context, original, pixels, identity, choice.mode, choice.colour, choice.percent, custom, squircle);
}

Com<IWICBitmapSource> iconshape::LoadImage(const std::wstring& path) { return LoadImageFile(path); }

Com<IWICBitmap> iconshape::Raster(IWICBitmapSource* source, int size) {
    Com<IWICBitmap> result;
    if (!source) return result;
    auto* wic = Graphics::Instance().Wic();
    D2D1_SIZE_F full = SizeOf(source);
    float fit = std::min(1.f, size / std::max(full.width, full.height));
    Com<IWICBitmapScaler> scaler;
    if (SUCCEEDED(wic->CreateBitmapScaler(scaler.Put())) &&
        SUCCEEDED(scaler->Initialize(source, std::max(1u, UINT(full.width * fit + .5f)), std::max(1u, UINT(full.height * fit + .5f)),
                                     WICBitmapInterpolationModeFant)))
        wic->CreateBitmapFromSource(scaler.Get(), WICBitmapCacheOnLoad, result.Put());
    return result;
}

Com<IWICBitmap> iconshape::ReadBack(ID2D1Bitmap* bitmap, int size) {
    Com<IWICBitmap> result;
    auto* draw = Offscreen();
    if (!draw || !bitmap || size < 1) return result;
    auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    Com<ID2D1Bitmap1> target, readable;
    D2D1_SIZE_U pixels = D2D1::SizeU(UINT32(size), UINT32(size));
    if (FAILED(draw->CreateBitmap(pixels, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, format), target.Put())) ||
        FAILED(draw->CreateBitmap(pixels, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, format),
                                  readable.Put())))
        return result;
    draw->SetTarget(target.Get());
    draw->SetDpi(96, 96);
    draw->BeginDraw();
    draw->Clear(D2D1::ColorF(0, 0, 0, 0));
    D2D1_SIZE_F full = bitmap->GetSize();
    float fit = size / std::max(full.width, full.height), w = full.width * fit, h = full.height * fit;
    draw->DrawBitmap(bitmap, D2D1::RectF((size - w) / 2, (size - h) / 2, (size + w) / 2, (size + h) / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    HRESULT done = draw->EndDraw();
    draw->SetTarget(nullptr);
    D2D1_MAPPED_RECT map{};
    if (FAILED(done) || FAILED(readable->CopyFromBitmap(nullptr, target.Get(), nullptr)) || FAILED(readable->Map(D2D1_MAP_OPTIONS_READ, &map))) return result;
    Graphics::Instance().Wic()->CreateBitmapFromMemory(UINT(size), UINT(size), GUID_WICPixelFormat32bppPBGRA, map.pitch, map.pitch * UINT(size), map.bits,
                                                       result.Put());
    readable->Unmap();
    return result;
}

void iconshape::ReloadRules() { loadedRules.reset(); }

}  // namespace otb
