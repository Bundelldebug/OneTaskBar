#include "ui/Draw.h"
#include "ui/Loc.h"

#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <thread>

namespace otb {

static void PaintLabel(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align,
                 const D2D1_RECT_F& box, D2D1_COLOR_F color, bool wrap, bool top) {
    if (text.empty()) return;
    auto* format = Text::Message(size, weight, align, top);
    Com<IDWriteTextLayout> layout;
    if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, box.right - box.left,
                                                                         box.bottom - box.top, layout.Put())))
        return;
    layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> ellipsis;
    Graphics::Instance().Write()->CreateEllipsisTrimmingSign(format, ellipsis.Put());
    layout->SetTrimming(&trimming, ellipsis.Get());
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
    context->DrawTextLayout(D2D1::Point2F(box.left, box.top), layout.Get(), brush.Get());
    context->PopAxisAlignedClip();
}

void draw::Label(ID2D1DeviceContext* context,const std::wstring& source,float size,DWRITE_FONT_WEIGHT weight,Align align,
                 const D2D1_RECT_F& box,D2D1_COLOR_F color,bool wrap,bool top) {
    PaintLabel(context,loc::T(source),size,weight,align,box,color,wrap,top);
}
void draw::VerbatimLabel(ID2D1DeviceContext* context,const std::wstring& text,float size,DWRITE_FONT_WEIGHT weight,Align align,
                         const D2D1_RECT_F& box,D2D1_COLOR_F color) {
    PaintLabel(context,text,size,weight,align,box,color,false,false);
}

float draw::TextWidth(const std::wstring& source, float size, DWRITE_FONT_WEIGHT weight) {
    const std::wstring& text = loc::T(source);
    Com<IDWriteTextLayout> layout;
    auto* format = Text::Message(size, weight, Align::Leading);
    if (text.empty() || !format ||
        FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, 4000, 200, layout.Put())))
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

float draw::TextHeight(const std::wstring& source, float size, DWRITE_FONT_WEIGHT weight, float width, float maxHeight) {
    const std::wstring& text = loc::T(source);
    Com<IDWriteTextLayout> layout;
    auto* format = Text::Message(size, weight, Align::Center, true);
    if (text.empty() || !format ||
        FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, width, maxHeight, layout.Put())))
        return 0;
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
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
    std::thread([file] {
        HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(com)) CoUninitialize();
    }).detach();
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

}  // namespace otb
