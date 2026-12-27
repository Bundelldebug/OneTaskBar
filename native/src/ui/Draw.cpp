#include "ui/Draw.h"
#include "ui/Access.h"

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "core/Background.h"
#include "ui/Loc.h"

#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <thread>
#include <unordered_map>

namespace otb {

namespace {
// Laying a text out (font fallback for Hangul above all) costs far more than drawing it, and a moving panel shows the same
// words every frame. Only the UI thread draws; any other one lays its text out for itself.
struct TextKey {
    std::wstring text;
    int size, weight, align, width, height;
    bool top, wrap, trim;
    bool operator==(const TextKey&) const = default;
};
struct TextHash {
    size_t operator()(const TextKey& key) const {
        size_t hash = std::hash<std::wstring>()(key.text);
        for (int part : {key.size, key.weight, key.align, key.width, key.height, int(key.top) | int(key.wrap) << 1 | int(key.trim) << 2})
            hash = hash * 1000003u ^ size_t(part);
        return hash;
    }
};
struct KeptText {
    Com<IDWriteTextLayout> layout;
    unsigned long long used = 0;
};
constexpr size_t kMostTexts = 512;
std::unordered_map<TextKey, KeptText, TextHash> texts;
unsigned long long textUses = 0;

Com<IDWriteTextLayout> MakeLayout(const TextKey& key, float size, float width, float height) {
    Com<IDWriteTextLayout> layout;
    auto* format = Text::Message(size, DWRITE_FONT_WEIGHT(key.weight), Align(key.align), key.top);
    auto* write = Graphics::Instance().Write();
    if (!format || FAILED(write->CreateTextLayout(key.text.c_str(), UINT32(key.text.size()), format, width, height, layout.Put()))) return {};
    layout->SetWordWrapping(key.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (key.trim) {
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        Com<IDWriteInlineObject> ellipsis;
        write->CreateEllipsisTrimmingSign(format, ellipsis.Put());
        layout->SetTrimming(&trimming, ellipsis.Get());
    }
    return layout;
}

Com<IDWriteTextLayout> LayoutOf(const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align, float width, float height, bool top,
                                bool wrap, bool trim, bool keep) {
    // A box that moves is not quite the same width in every frame: 1/32 DIP steps, rounded up so that nothing is cut.
    auto steps = [](float value) { return int(std::ceil(std::max(0.f, value) * 32 - .02f)); };
    TextKey key{text, int(std::lround(size * 100)), int(weight), int(align), steps(width), steps(height), top, wrap, trim};
    width = key.width / 32.f;
    height = key.height / 32.f;
    static const DWORD owner = GetCurrentThreadId();
    if (!keep || owner != GetCurrentThreadId()) return MakeLayout(key, size, width, height);
    auto found = texts.find(key);
    if (found == texts.end()) {
        auto layout = MakeLayout(key, size, width, height);
        if (!layout) return {};
        if (texts.size() >= kMostTexts)
            std::erase_if(texts, [](const auto& each) { return each.second.used + kMostTexts / 2 < textUses; });
        if (texts.size() >= kMostTexts) texts.clear();
        found = texts.emplace(std::move(key), KeptText{std::move(layout)}).first;
    }
    found->second.used = ++textUses;
    return found->second.layout;
}
}  // namespace

void draw::ForgetText() { texts.clear(); }
size_t draw::KeptTexts() { return texts.size(); }

static void PaintLabel(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align,
                 const D2D1_RECT_F& box, D2D1_COLOR_F color, bool wrap, bool top, bool keep) {
    if (text.empty()) return;
    access::Said(text);
    auto layout = LayoutOf(text, size, weight, align, box.right - box.left, box.bottom - box.top, top, wrap, true, keep);
    if (!layout) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
    context->DrawTextLayout(D2D1::Point2F(box.left, box.top), layout.Get(), brush.Get());
    context->PopAxisAlignedClip();
}

void draw::Label(ID2D1DeviceContext* context,const std::wstring& source,float size,DWRITE_FONT_WEIGHT weight,Align align,
                 const D2D1_RECT_F& box,D2D1_COLOR_F color,bool wrap,bool top) {
    PaintLabel(context,loc::T(source),size,weight,align,box,color,wrap,top,true);
}
void draw::VerbatimLabel(ID2D1DeviceContext* context,const std::wstring& text,float size,DWRITE_FONT_WEIGHT weight,Align align,
                         const D2D1_RECT_F& box,D2D1_COLOR_F color,bool wrap) {
    PaintLabel(context,text,size,weight,align,box,color,wrap,false,false);
}

float draw::TextWidth(const std::wstring& source, float size, DWRITE_FONT_WEIGHT weight) {
    const std::wstring& text = loc::T(source);
    if (text.empty()) return 0;
    auto layout = LayoutOf(text, size, weight, Align::Leading, 4000, 200, false, false, false, true);
    if (!layout) return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

float draw::TextHeight(const std::wstring& source, float size, DWRITE_FONT_WEIGHT weight, float width, float maxHeight) {
    const std::wstring& text = loc::T(source);
    if (text.empty()) return 0;
    auto layout = LayoutOf(text, size, weight, Align::Center, width, maxHeight, true, true, false, true);
    if (!layout) return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return std::min(maxHeight, metrics.height);
}

D2D1_RECT_F draw::Inset(const D2D1_RECT_F& r, float x, float y) { return D2D1::RectF(r.left + x, r.top + y, r.right - x, r.bottom - y); }

void draw::Cover(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius) {
    if (!bitmap) return;
    auto size = bitmap->GetSize();
    float w = box.right - box.left, h = box.bottom - box.top;
    float fill = std::max(w / size.width, h / size.height);
    float iw = size.width * fill, ih = size.height * fill;
    float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
    Com<ID2D1RoundedRectangleGeometry> clip;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(box, radius, radius), clip.Put());
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
    context->DrawBitmap(bitmap, D2D1::RectF(cx - iw / 2, cy - ih / 2, cx + iw / 2, cy + ih / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    context->PopLayer();
}

void shell::Open(const std::wstring& file) {
    if (file.empty()) return;
    // on a thread of its own, as LaunchApp: opening a file, a page or a settings page held the panel
    // (and its close) for up to half a second.
    background::Run("Draw.Open", [file] {
        HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(com)) CoUninitialize();
    });
}

std::wstring shell::KnownFolder(REFKNOWNFOLDERID id) {
    wchar_t* path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) && path) result = path;
    CoTaskMemFree(path);
    return result;
}

void shell::WindowsKey(WORD key) {
    INPUT keys[4]{};
    int count = 0;
    keys[count].type = INPUT_KEYBOARD;
    keys[count++].ki.wVk = VK_LWIN;
    if (key) {
        keys[count].type = INPUT_KEYBOARD;
        keys[count++].ki.wVk = key;
        keys[count].type = INPUT_KEYBOARD;
        keys[count].ki.wVk = key;
        keys[count++].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    keys[count].type = INPUT_KEYBOARD;
    keys[count].ki.wVk = VK_LWIN;
    keys[count++].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(count, keys, sizeof(INPUT));
}

void shell::CopyText(const std::wstring& text, bool secret) {
    if (!otb_copy_text(text.data(), text.size(), secret)) Log("clipboard", "the text was not copied");
}

void shell::ShowInFolder(const std::wstring& path) { otb_show_in_folder(path.data(), path.size()); }

}  // namespace otb
