#include "settings/IconStudio.h"

#include <commdlg.h>
#include <wincrypt.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <set>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/Graphics.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "shell/Pins.h"

namespace otb {
using namespace settings;
namespace {

constexpr float kWidth = 800, kHeight = 630, kMargin = 24, kList = 215, kRow = 34;
constexpr float kRight = kMargin + kList + 20;
const D2D1_RECT_F kSearchBox{kMargin, 70, kMargin + kList, 106};
const D2D1_RECT_F kListBox{kMargin, 114, kMargin + kList, kHeight - 118};

std::wstring Lowered(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}

bool Inside(const D2D1_RECT_F& box, float x, float y) { return x >= box.left && x < box.right && y >= box.top && y < box.bottom; }

std::wstring Folder() { return LegacyDataFolder() + L"\\icon-overrides"; }

std::optional<D2D1_COLOR_F> Colour(const std::wstring& text) {
    if (text.size() != 7 || text[0] != L'#') return std::nullopt;
    return D2D1::ColorF(UINT32(wcstoul(text.c_str() + 1, nullptr, 16)));
}

std::wstring Hex(const D2D1_COLOR_F& colour) {
    wchar_t text[8];
    swprintf(text, 8, L"#%02X%02X%02X", int(colour.r * 255 + .5f), int(colour.g * 255 + .5f), int(colour.b * 255 + .5f));
    return text;
}

// AppIconOverrides: the image's file is the SHA-256 of the identity.
std::wstring ImageFile(const std::wstring& identity) {
    int length = WideCharToMultiByte(CP_UTF8, 0, identity.c_str(), int(identity.size()), nullptr, 0, nullptr, nullptr);
    std::string bytes(size_t(length), 0);
    WideCharToMultiByte(CP_UTF8, 0, identity.c_str(), int(identity.size()), bytes.data(), length, nullptr, nullptr);
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    BYTE digest[32];
    DWORD size = sizeof(digest);
    std::wstring name;
    if (CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) && CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) &&
        CryptHashData(hash, reinterpret_cast<const BYTE*>(bytes.data()), DWORD(bytes.size()), 0) && CryptGetHashParam(hash, HP_HASHVAL, digest, &size, 0)) {
        wchar_t two[3];
        for (BYTE value : digest) {
            swprintf(two, 3, L"%02x", value);
            name += two;
        }
        name += L".png";
    }
    if (hash) CryptDestroyHash(hash);
    if (provider) CryptReleaseContext(provider, 0);
    return name;
}

std::vector<BYTE> Png(IWICBitmapSource* picture) {
    std::vector<BYTE> out;
    auto* wic = Graphics::Instance().Wic();
    Com<IStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    if (!picture || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.Put())) ||
        FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(frame.Put(), nullptr)) || FAILED(frame->Initialize(nullptr)) || FAILED(frame->WriteSource(picture, nullptr)) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit()))
        return out;
    STATSTG stat{};
    stream->Stat(&stat, STATFLAG_NONAME);
    HGLOBAL memory = nullptr;
    if (FAILED(GetHGlobalFromStream(stream.Get(), &memory))) return out;
    const BYTE* data = static_cast<const BYTE*>(GlobalLock(memory));
    if (data) out.assign(data, data + stat.cbSize.QuadPart);
    GlobalUnlock(memory);
    return out;
}

bool WriteBytes(const std::wstring& file, const std::vector<BYTE>& bytes) {
    std::wstring temporary = file + L".tmp";
    HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool whole = WriteFile(handle, bytes.data(), DWORD(bytes.size()), &written, nullptr) && written == bytes.size();
    CloseHandle(handle);
    if (whole && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(temporary.c_str());
    return false;
}

bool Pick(HWND owner, const wchar_t* title, const wchar_t* filter, wchar_t* file, DWORD length, bool save, const wchar_t* extension = nullptr) {
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = title;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = file;
    dialog.nMaxFile = length;
    dialog.lpstrDefExt = extension;
    dialog.Flags = OFN_NOCHANGEDIR | OFN_HIDEREADONLY | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameW(&dialog) != FALSE : GetOpenFileNameW(&dialog) != FALSE;
}

const wchar_t* const kModes[] = {L"자동", L"원본 유지", L"원본 그림으로", L"사용자 이미지", L"이미지 그대로"};

}  // namespace

IconStudio::IconStudio() : surface(L"One TaskBar · 아이콘 편집기", false, false) {
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    search.changed = [this] {
        Filter();
        Render();
    };
    search.redraw = [this] { Render(); };
}

IconStudio::~IconStudio() = default;

void IconStudio::Open(bool dark) {
    palette = PaletteFor(dark);
    squircle = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["SquircleIcons"].Bool(false);
    if (!surface.Visible()) {
        apps.clear();
        std::set<std::wstring> seen;
        Json catalog = Json::ReadFile(LegacyDataFolder() + L"\\apps.json");
        for (const auto& row : catalog.Items()) {
            std::wstring name = row["Name"].String(), id = row["AppID"].String();
            if (name.empty() || id.empty() || !seen.insert(Lowered(id)).second) continue;
            apps.push_back({name, id, id.find(L'\\') == std::wstring::npos ? L"shell:AppsFolder\\" + id : id});
        }
        std::sort(apps.begin(), apps.end(), [](const App& a, const App& b) {
            return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1) == CSTR_LESS_THAN;
        });
        search.Clear();
        status.clear();
        selected = -1;
        Filter();
        HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor, &info);
        surface.UseMonitorDpi(monitor);
        float scale = surface.Scale();
        int width = int(kWidth * scale + .5f), height = int(kHeight * scale + .5f);
        surface.Place((info.rcWork.left + info.rcWork.right - width) / 2, (info.rcWork.top + info.rcWork.bottom - height) / 2, width, height);
        surface.SetInputArea(D2D1::RectF(0, 0, kWidth, kHeight));
        if (!shown.empty()) Choose(shown.front());
    }
    Render();
    surface.Show();
    SetForegroundWindow(surface.Handle());
}

void IconStudio::Filter() {
    shown.clear();
    std::wstring query = Lowered(search.Shown());
    for (size_t i = 0; i < apps.size(); ++i)
        if (query.empty() || Lowered(apps[i].name).find(query) != std::wstring::npos) shown.push_back(int(i));
    scroll = 0;
}

void IconStudio::Choose(int index) {
    selected = index;
    const App& app = apps[size_t(index)];
    original = Icons::Original(app.source, 256);
    draft = iconshape::Choice{};
    imported = {};
    importedNew = false;
    imageName.clear();
    status.clear();
    Json rules = Json::ReadFile(Folder() + L"\\icons.json");
    for (const auto& row : rules.Items()) {
        if (Lowered(row["Identity"].String()) != Lowered(app.identity)) continue;
        draft.mode = std::clamp(int(row["Mode"].Number()), 0, 4);
        draft.percent = std::clamp(int(row["ArtworkPercent"].Number(72)), 40, 100);
        draft.colour = Colour(row["Color"].String());
        imageName = row["ImageName"].String();
    }
    if (draft.mode >= 3 && imageName.size() == 68) imported = iconshape::LoadImage(Folder() + L"\\" + imageName);
    Preview();
}

void IconStudio::Preview() {
    before = {};
    after = {};
    description.clear();
    if (selected < 0) return;
    if (!original && !(draft.mode >= 3 && imported)) {
        description = L"이 앱의 원본 아이콘을 읽지 못했습니다. 이미지를 직접 선택할 수 있습니다.";
        return;
    }
    switch (draft.mode) {
    case 1: description = L"원본 아이콘을 그대로 사용합니다."; break;
    case 2: description = L"원본 그림을 스퀘어클 바탕 위에 놓습니다."; break;
    case 3: description = L"고른 이미지로 스퀘어클 아이콘을 만듭니다."; break;
    case 4: description = L"고른 이미지를 손대지 않고 그대로 사용합니다."; break;
    default: description = L"자동 모드는 이미 스퀘어클인 아이콘을 그대로 유지합니다."; break;
    }
}

void IconStudio::DrawIconTrack(ID2D1DeviceContext*& context, auto& button, float& right) {
    button(D2D1::RectF(kRight + 216, 350, kRight + 332, 384), L"자동 바탕색", false, [this] {
        draft.colour.reset();
        Preview();
    });
    if (draft.colour) {
        Disc(context, kRight + 356, 367, 11, *draft.colour);
        Stroke(context, D2D1::RectF(kRight + 345, 356, kRight + 367, 378), 11, palette.stroke, 1);
    }

    // The artwork's size, for the two ways that make a tile.
    bool sized = draft.mode == 2 || draft.mode == 3;
    float fade = sized ? 1.f : .45f;
    D2D1_COLOR_F ink = palette.muted;
    ink.a *= fade;
    Words(context, L"그림 크기 " + std::to_wstring(draft.percent) + L"%", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(kRight, 398, right, 420), ink);
    D2D1_RECT_F track = D2D1::RectF(kRight + 8, 432, right - 8, 438);
    Fill(context, track, 3, palette.off);
    float knob = track.left + (track.right - track.left) * float(draft.percent - 40) / 60.f;
    D2D1_COLOR_F accent = palette.accent;
    accent.a *= fade;
    Fill(context, D2D1::RectF(track.left, track.top, knob, track.bottom), 3, accent);
    Disc(context, knob, 435, 9, accent);
    if (sized) {
        float from = track.left, span = track.right - track.left;
        Spot slider{D2D1::RectF(track.left - 10, 422, track.right + 10, 448), [this, from, span](float x) {
                        draft.percent = 40 + int(std::lround(std::clamp((x - from) / span, 0.f, 1.f) * 60));
                        Preview();
                    }};
        slider.drags = true;
        spots.push_back(slider);
    }
    button(D2D1::RectF(kRight, 458, kRight + 160, 492), L"PNG / ICO로 내보내기", false, [this] { Export(); });

    Words(context, status, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kMargin, kHeight - 58, right - 130, kHeight - 22), palette.muted);
    button(D2D1::RectF(right - 116, kHeight - 58, right, kHeight - 22), L"이 앱에 적용", true, [this] { Save(); });
}

void IconStudio::DrawIconEditor(ID2D1DeviceContext*& context, float& right) {
    D2D1_RECT_F toggle = D2D1::RectF(kRight, 70, kRight + 40, 92);
    Fill(context, toggle, 11, squircle ? palette.accent : palette.off);
    Disc(context, squircle ? toggle.right - 11 : toggle.left + 11, 81, 8, palette.white);
    Words(context, L"스퀘어클 앱 아이콘 사용", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kRight + 52, 68, right, 94), palette.text);
    spots.push_back({D2D1::RectF(kRight, 68, kRight + 260, 94), [this](float) { Squircle(!squircle); }});

    // The pictures.
    float half = (right - kRight - 10) / 2;
    const wchar_t* names[] = {L"원본", L"적용 미리보기"};
    int pixels = int(96 * surface.Scale() + .5f);
    if (selected >= 0) {
        const App& app = apps[size_t(selected)];
        if (original) iconshape::Draw(context, before, original.Get(), pixels, app.identity, iconshape::Choice{1}, nullptr, false);
        iconshape::Draw(context, after, original.Get(), pixels, app.identity, draft, imported.Get(), squircle);
    }
    for (int i = 0; i < 2; ++i) {
        float x = kRight + float(i) * (half + 10);
        D2D1_RECT_F box = D2D1::RectF(x, 106, x + half, 258);
        Fill(context, box, 18, palette.card);
        ID2D1Bitmap* picture = i == 0 ? before.Get() : after.Get();
        float cx = x + half / 2;
        if (picture) {
            D2D1_SIZE_F size = picture->GetSize();
            float fit = 96 / std::max(size.width, size.height), w = size.width * fit, h = size.height * fit;
            context->DrawBitmap(picture, D2D1::RectF(cx - w / 2, 169 - h / 2, cx + w / 2, 169 + h / 2), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        }
        Words(context, names[i], 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(x, 228, x + half, 248), palette.muted);
    }
    Words(context, description, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kRight, 268, right, 292), palette.muted);
}

void IconStudio::DrawIconList(ID2D1DeviceContext*& context, auto& button) {
    // The apps.
    Fill(context, kSearchBox, 12, palette.card);
    search.Draw(context, D2D1::RectF(kSearchBox.left + 12, kSearchBox.top + 8, kSearchBox.right - 10, kSearchBox.bottom - 8), 13, palette.text,
                L"앱 검색", palette.muted);
    Fill(context, kListBox, 14, palette.card);
    context->PushAxisAlignedClip(kListBox, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float extent = float(shown.size()) * kRow + 8, view = kListBox.bottom - kListBox.top;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, extent - view));
    for (size_t i = 0; i < shown.size(); ++i) {
        float y = kListBox.top + 4 + float(i) * kRow - scroll;
        if (y + kRow < kListBox.top || y > kListBox.bottom) continue;
        D2D1_RECT_F row = D2D1::RectF(kListBox.left + 4, y, kListBox.right - 4, y + kRow);
        bool on = shown[i] == selected;
        if (on) Fill(context, row, 10, palette.accent);
        Words(context, apps[size_t(shown[i])].name, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(row.left + 10, row.top, row.right - 6, row.bottom), on ? palette.white : palette.text);
        int index = shown[i];
        D2D1_RECT_F hit = D2D1::RectF(row.left, std::max(row.top, kListBox.top), row.right, std::min(row.bottom, kListBox.bottom));
        spots.push_back({hit, [this, index](float) { Choose(index); }});
    }
    context->PopAxisAlignedClip();
    button(D2D1::RectF(kMargin, kHeight - 108, kMargin + kList, kHeight - 74), L"목록에 없는 앱 선택", false, [this] { AddApp(); });
}

void IconStudio::Render() {
    spots.clear();
    surface.Draw([&](ID2D1DeviceContext* context) {
        D2D1_RECT_F all = D2D1::RectF(0, 0, kWidth, kHeight);
        Fill(context, all, 24, palette.surface);
        Stroke(context, D2D1::RectF(.5f, .5f, kWidth - .5f, kHeight - .5f), 24, palette.stroke, 1);
        auto button = [&](const D2D1_RECT_F& box, const std::wstring& text, bool on, std::function<void()> press) {
            Fill(context, box, 14, on ? palette.accent : palette.card);
            Words(context, text, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, box, on ? palette.white : palette.text);
            spots.push_back({box, [press](float) { press(); }});
        };
        Words(context, L"아이콘 편집기", 25, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kMargin, 18, 400, 56), palette.text);
        button(D2D1::RectF(kWidth - kMargin - 64, 22, kWidth - kMargin, 54), L"닫기", false, [this] { surface.Hide(); });

        DrawIconList(context, button);

        // The switch.
        float right = kWidth - kMargin;
        DrawIconEditor(context, right);

        // The five ways.
        float each = (right - kRight - 4 * 6) / 5;
        for (int i = 0; i < 5; ++i) {
            float x = kRight + float(i) * (each + 6);
            button(D2D1::RectF(x, 302, x + each, 338), kModes[i], draft.mode == i, [this, i] {
                if (i >= 3 && !imported) {
                    Import(i == 4);
                    return;
                }
                draft.mode = i;
                Preview();
            });
        }
        button(D2D1::RectF(kRight, 350, kRight + 110, 384), L"이미지 선택", false, [this] { Import(draft.mode == 4); });
        button(D2D1::RectF(kRight + 118, 350, kRight + 208, 384), L"바탕색", false, [this] { ChooseColour(); });
        DrawIconTrack(context, button, right);
    });
}

void IconStudio::Import(bool asIs) {
    wchar_t file[MAX_PATH] = L"";
    if (!Pick(surface.Handle(), L"아이콘 이미지 선택", L"이미지\0*.png;*.ico;*.jpg;*.jpeg;*.bmp\0", file, MAX_PATH, false)) return;
    auto picture = iconshape::LoadImage(file);
    UINT w = 0, h = 0;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    GetFileAttributesExW(file, GetFileExInfoStandard, &data);
    if (picture) picture->GetSize(&w, &h);
    if (!picture || !w || !h || w > 8192 || h > 8192 || data.nFileSizeHigh || data.nFileSizeLow > 16 * 1024 * 1024) {
        status = L"16MB 이하, 8192픽셀 이하의 PNG, ICO, JPG 또는 BMP 이미지를 선택해 주세요.";
        return;
    }
    imported = picture;
    importedNew = true;
    draft.mode = asIs ? 4 : 3;
    Preview();
}

void IconStudio::ChooseColour() {
    static COLORREF custom[16]{};
    CHOOSECOLORW dialog{sizeof(dialog)};
    dialog.hwndOwner = surface.Handle();
    dialog.lpCustColors = custom;
    dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&dialog)) return;
    draft.colour = D2D1::ColorF(GetRValue(dialog.rgbResult) / 255.f, GetGValue(dialog.rgbResult) / 255.f, GetBValue(dialog.rgbResult) / 255.f);
    if (draft.mode < 2) draft.mode = 2;
    Preview();
}

void IconStudio::AddApp() {
    wchar_t file[MAX_PATH] = L"";
    if (!Pick(surface.Handle(), L"앱 또는 바로가기 선택", L"앱과 바로가기\0*.exe;*.lnk;*.url\0모든 파일\0*.*\0", file, MAX_PATH, false)) return;
    std::wstring path = file, name = path.substr(path.find_last_of(L'\\') + 1);
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos) name.resize(dot);
    auto found = std::find_if(apps.begin(), apps.end(), [&](const App& app) { return Lowered(app.identity) == Lowered(path); });
    int index = int(found - apps.begin());
    if (found == apps.end()) apps.push_back({name, path, path});
    search.Clear();
    Filter();
    Choose(index);
    scroll = std::max(0, index - 4) * kRow;
}

void IconStudio::SaveDraftIdentity(auto& app, std::wstring& name) {
    Json rules;
    if (!data::Load(L"icon-overrides\\icons.json", rules)) {
        status = L"저장하지 못했습니다: icons.json을 읽지 못했습니다.";
        return;
    }
    Json next = Json::Array();
    for (const auto& row : rules.Items())
        if (Lowered(row["Identity"].String()) != Lowered(app.identity)) next.Push(row);
    if (draft.mode != 0) {
        Json row = Json::Object();
        row.Set("Identity", Json::Of(app.identity));
        row.Set("ImageName", name.empty() ? Json() : Json::Of(name));
        row.Set("Color", draft.colour ? Json::Of(Hex(*draft.colour)) : Json());
        row.Set("Mode", Json::Of(double(draft.mode)));
        row.Set("ArtworkPercent", Json::Of(double(draft.percent)));
        next.Push(row);
    }
    if (!data::Save(L"icon-overrides\\icons.json", next)) {
        status = L"저장하지 못했습니다.";
        return;
    }
    imageName = name;
    importedNew = false;
    status = squircle || draft.mode >= 3 ? L"저장했습니다." : L"저장했습니다. 스퀘어클 앱 아이콘을 켜면 적용됩니다.";
    iconshape::ReloadRules();
    if (changed) changed();
}

void IconStudio::Save() {
    if (selected < 0) return;
    if (!data::Writable()) {
        status = L"C# One TaskBar가 실행 중이어서 저장하지 않았습니다.";
        return;
    }
    const App& app = apps[size_t(selected)];
    CreateDirectoryW(Folder().c_str(), nullptr);
    std::wstring name = imageName;
    if (draft.mode >= 3) {
        if (importedNew) {
            name = ImageFile(app.identity);
            auto picture = iconshape::Raster(imported.Get(), 512);
            if (name.empty() || !WriteBytes(Folder() + L"\\" + name, Png(picture.Get()))) {
                status = L"저장하지 못했습니다: 이미지를 쓰지 못했습니다.";
                return;
            }
        } else if (!imported) {
            status = L"사용할 이미지를 선택해 주세요.";
            return;
        }
    }
    return SaveDraftIdentity(app, name);
}

void IconStudio::ExportIconImages(auto& picture, auto& bytes) {
    const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    std::vector<std::vector<BYTE>> images;
    for (int size : sizes) images.push_back(picture(size));
    auto word = [&](WORD value) {
        bytes.push_back(BYTE(value));
        bytes.push_back(BYTE(value >> 8));
    };
    auto dword = [&](DWORD value) {
        word(WORD(value));
        word(WORD(value >> 16));
    };
    word(0);
    word(1);
    word(WORD(images.size()));
    DWORD offset = DWORD(6 + 16 * images.size());
    for (size_t i = 0; i < images.size(); ++i) {
        BYTE side = BYTE(sizes[i] == 256 ? 0 : sizes[i]);
        bytes.insert(bytes.end(), {side, side, 0, 0});
        word(1);
        word(32);
        dword(DWORD(images[i].size()));
        dword(offset);
        offset += DWORD(images[i].size());
    }
    for (const auto& image : images) bytes.insert(bytes.end(), image.begin(), image.end());
}

void IconStudio::Export() {
    if (selected < 0) return;
    wchar_t file[MAX_PATH] = L"app-icon";
    if (!Pick(surface.Handle(), L"아이콘 내보내기", L"PNG 이미지\0*.png\0Windows 아이콘\0*.ico\0", file, MAX_PATH, true, L"png")) return;
    std::wstring path = file;
    bool ico = path.size() > 4 && Lowered(path.substr(path.size() - 4)) == L".ico";
    const App& app = apps[size_t(selected)];
    auto picture = [&](int size) {
        Com<ID2D1Bitmap> drawn;
        // The result is drawn at the size asked for and read back.
        surface.Draw([&](ID2D1DeviceContext* context) { iconshape::Draw(context, drawn, original.Get(), size, app.identity, draft, imported.Get(), squircle); });
        return Png(iconshape::ReadBack(drawn.Get(), size).Get());
    };
    std::vector<BYTE> bytes;
    if (!ico) {
        bytes = picture(512);
    } else {
        ExportIconImages(picture, bytes);
    }
    status = !bytes.empty() && WriteBytes(path, bytes) ? L"내보냈습니다." : L"내보내지 못했습니다.";
}

void IconStudio::Squircle(bool on) {
    if (!data::SetPreference("SquircleIcons", on)) {
        status = L"C# One TaskBar가 실행 중이어서 저장하지 않았습니다.";
        return;
    }
    squircle = on;
    Preview();
    if (changed) changed();
}

bool IconStudio::HandleIconPress(float& x, float& y) {
    SetFocus(surface.Handle());
    search.Focus(surface.Handle(), Inside(kSearchBox, x, y));
    for (size_t i = spots.size(); i-- > 0;) {
        if (!Inside(spots[i].box, x, y)) continue;
        auto press = spots[i].press;
        dragging = spots[i].drags ? press : nullptr;
        if (dragging) SetCapture(surface.Handle());
        press(x);
        break;
    }
    Render();
    return true;
}

bool IconStudio::HandleScaleChange(LPARAM& lParam, LRESULT& result, float& scale) {
    // The title moves the window.
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(surface.Handle(), &point);
    result = point.y / scale < 60 && point.x / scale < kWidth - 110 ? HTCAPTION : HTCLIENT;
    return true;
}

bool IconStudio::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    if (search.Focused() && search.Message(surface.Handle(), message, w, l, result)) {
        Render();
        return true;
    }
    switch (message) {
    case WM_NCHITTEST: {
        return HandleScaleChange(l, result, scale);
    }
    case WM_LBUTTONDOWN: {
        return HandleIconPress(x, y);
    }
    case WM_MOUSEMOVE:
        if (!dragging) return false;
        dragging(x);
        Render();
        return true;
    case WM_LBUTTONUP:
        dragging = nullptr;
        ReleaseCapture();
        return true;
    case WM_MOUSEWHEEL:
        scroll -= GET_WHEEL_DELTA_WPARAM(w) / 120.f * kRow * 2;
        Render();
        return true;
    case WM_KEYDOWN:
        if (w != VK_ESCAPE) return false;
        surface.Hide();
        return true;
    case WM_TIMER:
        Render();
        return true;
    case WM_CLOSE:
        surface.Hide();
        return true;
    default:
        return false;
    }
}

}  // namespace otb
