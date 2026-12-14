#include "ui/MediaLogo.h"
#include "shell/Icons.h"
#include "shell/AppWindows.h"
#include "search/SearchData.h"
#include <algorithm>
#include <cmath>
#include <cwctype>

namespace otb {
namespace {
std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}
std::wstring FileName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return Lower(slash == std::wstring::npos ? path : path.substr(slash + 1));
}
std::wstring Source(const std::wstring& id) {
    std::wstring name = Lower(id);
    bool executable = name.size() >= 4 && name.compare(name.size() - 4, 4, L".exe") == 0;
    if (!executable) return L"shell:AppsFolder\\" + id;
    // Read local file icons only; never launch a path or probe a remote endpoint.
    if (id.size() > 3 && id[1] == L':' && GetFileAttributesW(id.c_str()) != INVALID_FILE_ATTRIBUTES) return id;
    name = FileName(id);
    for (const auto& window : ListAppWindows(true)) {
        if (!window.executable.empty() && FileName(window.executable) == name) return window.executable;
    }
    for (const auto& app : LoadCatalog()) {
        if (FileName(app.appId) == name) return app.Source();
    }
    return L"shell:AppsFolder\\" + id;
}
}

int MediaLogo::PixelSize(ID2D1DeviceContext* context, float edge) {
    D2D1_MATRIX_3X2_F transform;
    context->GetTransform(&transform);
    float dx = 96, dy = 96;
    context->GetDpi(&dx, &dy);
    // Largest singular value: handles rotation, unequal scale and skew, as well as fullscreen zoom.
    float a = transform._11 * dx / 96, b = transform._12 * dy / 96;
    float c = transform._21 * dx / 96, d = transform._22 * dy / 96;
    float sum = a*a + b*b + c*c + d*d, determinant = a*d - b*c;
    float scale = std::sqrt((sum + std::sqrt(std::max(0.f, sum*sum - 4*determinant*determinant))) / 2);
    if (!std::isfinite(scale) || scale <= 0) scale = 1;
    // Eight-pixel buckets prevent small animation scales from generating an entry on every frame.
    return std::clamp(int(std::ceil(std::max(1.f, edge) * scale / 8)) * 8, 32, 256);
}

ID2D1Bitmap* MediaLogo::Get(ID2D1DeviceContext* context, const std::wstring& appId, float edge) {
    if (appId.empty()) return nullptr;
    ULONGLONG now = GetTickCount64();
    if (wanted != appId || source.empty() || (retry && now >= retry)) {
        wanted = appId;
        source = Source(appId);
        retry = 0;
    }
    auto* bitmap = Icons::Get(context, source, PixelSize(context, edge), appId);
    if (!bitmap && !retry) retry = now + 5000;
    return bitmap;
}
}  // namespace otb
