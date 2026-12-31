#include "launcher/FolderPanel.h"

#include <algorithm>
#include <cmath>

#include "core/Background.h"
#include "core/Json.h"
#include "core/RustFeatures.h"
#include "gfx/FrameClock.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/FileDrop.h"
#include "ui/GlassMenu.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr float kPad = 14, kHeader = 54, kCellWidth = 96, kCellHeight = 96, kIconSize = 44, kFoot = 12;
constexpr int kColumns = 5;
constexpr float kRowsShown = 4.4f;  // the cut row says that there is more
constexpr int kQuickRead = 60;      // milliseconds

std::wstring Leaf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos || slash + 1 == path.size() ? path : path.substr(slash + 1);
}

std::wstring Above(const std::wstring& path) {
    const size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring::npos) return path;
    return slash == 2 ? path.substr(0, 3) : path.substr(0, slash);
}
}  // namespace

FolderPanel::FolderPanel() : LauncherPanel(L"One TaskBar · folder", 24, Style::Rise) {
    SetOwnedArea([this](POINT at) { return PtInRect(&anchor, at) != 0; });
}

void FolderPanel::Toggle(const std::wstring& folder, const RECT& button) {
    if (Visible() && root == folder) {
        Close();
        return;
    }
    if (surface.Visible()) HideNow();
    root = path = folder;
    anchor = button;
    Open();
}

void FolderPanel::Load() {
    chosen = held = -1;
    // What was just downloaded is what is looked for there; elsewhere names help more. The key by the title changes it.
    static const std::wstring downloads = shell::KnownFolder(FOLDERID_Downloads);
    newest = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DockFolderNewest"].Bool(_wcsicmp(root.c_str(), downloads.c_str()) == 0);
    Read();
}

void FolderPanel::Read() {
    offset.value = offset.from = offset.to = scrollTarget = 0;
    entries.clear();
    typed.clear();
    gone = false;
    reading = true;
    auto promise = std::make_shared<std::promise<std::vector<std::wstring>>>();
    found = promise->get_future();
    const HWND window = surface.Handle();
    const unsigned mine = ++turn;
    background::Run("folder", [promise, folder = path, newest = newest, window, mine] {
        promise->set_value(rust::Parted(otb_folder_list(folder.data(), folder.size(), newest)));
        PostMessageW(window, kRead, mine, 0);
    });
    if (found.wait_for(std::chrono::milliseconds(kQuickRead)) == std::future_status::ready) Taken(found.get());
}

FolderPanel::~FolderPanel() {
    FrameClock::Instance().Stop(&offset);
}

void FolderPanel::Taken(const std::vector<std::wstring>& texts) {
    reading = false;
    gone = texts.empty() || texts.front() != L"ok";
    for (size_t i = 1; i < texts.size(); ++i) {
        if (texts[i].empty()) continue;
        entries.push_back({texts[i].substr(1), texts[i][0] == L'd'});
    }
}

void FolderPanel::Go(const std::wstring& folder) {
    path = folder;
    chosen = -1;
    ResetPresses();
    Read();
    Replace();
}

std::wstring FolderPanel::PathOf(size_t index) const {
    if (path.empty()) return entries[index].name;
    return (path.back() == L'\\' ? path : path + L"\\") + entries[index].name;
}

D2D1_SIZE_F FolderPanel::Preferred() {
    const int count = int(entries.size()), columns = std::clamp(count, 3, kColumns), rows = std::max(1, (count + columns - 1) / columns);
    return D2D1::SizeF(kPad * 2 + kCellWidth * float(columns), kHeader + kCellHeight * std::min(kRowsShown, float(rows)) + kFoot);
}

D2D1_POINT_2F FolderPanel::Position(float w, float h, float, float, const D2D1_RECT_F& work) {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(PlacementMonitor(), &info);
    const float scale = surface.Scale();
    const float x = (float(anchor.left + anchor.right) / 2 - float(info.rcMonitor.left)) / scale, y = (float(anchor.top + anchor.bottom) / 2 - float(info.rcMonitor.top)) / scale;
    const float left = std::clamp(x - w / 2, work.left, std::max(work.left, work.right - w)), top = std::clamp(y - h / 2, work.top, std::max(work.top, work.bottom - h));
    if (style::dockEdge == 0) return D2D1::Point2F(work.left, top);
    if (style::dockEdge == 2) return D2D1::Point2F(work.right - w, top);
    return D2D1::Point2F(left, style::dockEdge == 1 ? work.top : work.bottom - h);
}

void FolderPanel::DrawHeader(ID2D1DeviceContext* context) {
    const float middle = 14 + 16;
    float left = kPad + 8;
    if (path != root) {
        const D2D1_RECT_F back = D2D1::RectF(kPad - 2, middle - 16, kPad + 30, middle + 16);
        Press(context, kUp, back, [&] { glyphs::Draw(context, "back", material::Text(), D2D1::Point2F(kPad + 14, middle), 16); });
        left = kPad + 36;
    }
    const D2D1_RECT_F explorer = D2D1::RectF(width - kPad - 32, middle - 16, width - kPad, middle + 16);
    Press(context, kExplorer, explorer, [&] {
        material::Card(context, explorer, 16);
        glyphs::Draw(context, "folder", material::Text(), D2D1::Point2F((explorer.left + explorer.right) / 2, middle), 15);
    }, 16);
    const std::wstring order = loc::T(newest ? L"최신순" : L"이름순");
    const float pill = draw::TextWidth(order, 12, DWRITE_FONT_WEIGHT_NORMAL) + 24;
    const D2D1_RECT_F sort = D2D1::RectF(explorer.left - 6 - pill, middle - 16, explorer.left - 6, middle + 16);
    Press(context, kOrder, sort, [&] {
        material::Card(context, sort, 16);
        draw::Label(context, order, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, sort, material::Text(), false);
    }, 16);
    draw::VerbatimLabel(context, Leaf(path), 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, middle - 16, sort.left - 8, middle + 16), material::Text());
}

void FolderPanel::DrawEntry(ID2D1DeviceContext* context, size_t index, const D2D1_RECT_F& cell) {
    const Entry& entry = entries[index];
    if (int(index) == chosen || Hovered() == kItems + int(index)) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(material::Wash(int(index) == chosen ? .16f : .08f), brush.Put());
        if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(cell, 16, 16), brush.Get());
    }
    const float centre = (cell.left + cell.right) / 2, top = cell.top + 8;
    const D2D1_RECT_F box = D2D1::RectF(centre - kIconSize / 2, top, centre + kIconSize / 2, top + kIconSize);
    const std::wstring file = PathOf(index);
    const int pixels = int(kIconSize * surface.Scale() + .5f);
    // A picture shows itself, everything else the icon Explorer has for it.
    ID2D1Bitmap* picture = entry.folder ? nullptr : Icons::Thumbnail(context, file, pixels, surface.Handle());
    if (picture) {
        const D2D1_SIZE_F size = picture->GetSize();
        const float fit = kIconSize / std::max(1.f, std::max(size.width, size.height)), w = size.width * fit / 2, h = size.height * fit / 2, y = top + kIconSize / 2;
        draw::Cover(context, picture, D2D1::RectF(centre - w, y - h, centre + w, y + h), 6);
    } else if (auto* icon = Icons::Get(context, file, pixels, file, false, surface.Handle())) {
        context->DrawBitmap(icon, box, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    } else if (auto* stock = Icons::Stock(context, true)) {
        context->DrawBitmap(stock, box, .5f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    draw::VerbatimLabel(context, entry.name, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(cell.left + 5, top + kIconSize + 3, cell.right - 5, cell.bottom - 3),
                        material::Text(), true);
}

void FolderPanel::Content(ID2D1DeviceContext* context) {
    DrawHeader(context);
    const D2D1_RECT_F view = D2D1::RectF(0, kHeader, width, height - (scrollMax > 0 ? 0 : kFoot));
    if (entries.empty()) {
        draw::Label(context, reading ? L"읽는 중…" : gone ? L"폴더를 열 수 없습니다" : L"빈 폴더입니다", 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, view,
                    material::Text(.6f), false);
        return;
    }
    const int columns = std::max(1, int((width - kPad * 2 + 1) / kCellWidth)), rows = (int(entries.size()) + columns - 1) / columns;
    const float tall = kCellHeight * float(rows) + kFoot;
    scrollMax = std::max(0.f, tall - (height - kHeader));
    if (scrollMax <= 1) scrollMax = 0;
    const float scroll = std::clamp(offset.value, 0.f, scrollMax);
    const size_t before = SpotCount();
    viewer.Begin(context, D2D1::RectF(0, kHeader, width, height), scroll, tall);
    for (size_t i = 0; i < entries.size(); ++i) {
        const float x = kPad + float(int(i) % columns) * kCellWidth, y = kHeader + float(int(i) / columns) * kCellHeight - scroll;
        if (y + kCellHeight < kHeader || y > height) continue;
        const D2D1_RECT_F cell = D2D1::RectF(x + 2, y, x + kCellWidth - 2, y + kCellHeight - 2);
        Press(context, kItems + int(i), cell, [&] { DrawEntry(context, i, cell); });
    }
    viewer.End(context);
    ClipSpots(before, D2D1::RectF(0, kHeader, width, height));
}

void FolderPanel::Pressed(int id) {
    if (id == kUp) {
        Back();
    } else if (id == kOrder) {
        newest = !newest;
        data::SetPreference("DockFolderNewest", newest);
        Go(path);
    } else if (id == kExplorer) {
        const std::wstring folder = path;
        Close();
        shell::Open(folder);
    } else if (id >= kItems && size_t(id - kItems) < entries.size()) {
        const size_t index = size_t(id - kItems);
        const std::wstring file = PathOf(index);
        if (entries[index].folder) return Go(file);
        Close();
        shell::Open(file);
    }
}

bool FolderPanel::Back() {
    if (path == root) return false;
    const std::wstring from = Leaf(path);
    Go(Above(path));
    for (size_t i = 0; i < entries.size(); ++i)
        if (entries[i].name == from) Choose(int(i));
    return true;
}

void FolderPanel::Context(int id) {
    if (id < kItems || size_t(id - kItems) >= entries.size()) return;
    const std::wstring file = PathOf(size_t(id - kItems));
    POINT at;
    input::PointerPosition(&at);
    const int choice = glass_menu::Run({{1, L"열기", "window"}, {2, L"파일 위치 열기", "folder"}, {3, L"파일 복사", "clipboard"}, {4, L"경로 복사", "clipboard"}}, at);
    if (!choice) return;
    Close();
    if (choice == 1) shell::Open(file);
    else if (choice == 2) shell::ShowInFolder(file);
    else if (choice == 3) file_drop::CopyFiles({file});
    else shell::CopyText(file);
}

void FolderPanel::ScrollTo(float target) {
    scrollTarget = std::clamp(target, 0.f, scrollMax);
    offset.Start(scrollTarget, .135, 1);
    FrameClock::Instance().Run(&offset, [this](double seconds) {
        if (!surface.Visible()) return false;
        offset.Step(seconds);
        Render();
        return offset.Moving();
    });
}

void FolderPanel::Wheel(int delta) {
    const float step = -float(delta) / 120 * 48;
    ScrollTo((offset.Moving() && (step > 0) == (scrollTarget > offset.value) ? scrollTarget : offset.value) + step);
}

void FolderPanel::Choose(int index) {
    if (entries.empty()) return;
    chosen = std::clamp(index, 0, int(entries.size()) - 1);
    const int columns = std::max(1, int((width - kPad * 2 + 1) / kCellWidth));
    const float top = float(chosen / columns) * kCellHeight, seen = height - kHeader;
    if (top < scrollTarget) ScrollTo(top);
    else if (top + kCellHeight + kFoot > scrollTarget + seen) ScrollTo(top + kCellHeight + kFoot - seen);
    else Render();
}

bool FolderPanel::Key(WPARAM key) {
    const int columns = std::max(1, int((width - kPad * 2 + 1) / kCellWidth));
    if (key == VK_BACK) return Back();
    if (key == VK_RETURN) {
        if (chosen >= 0) Pressed(kItems + chosen);
        return true;
    }
    const int step = key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : key == VK_UP ? -columns : key == VK_DOWN ? columns : 0;
    if (step) {
        const int to = chosen < 0 ? 0 : chosen + step;
        // Past the last row the last one, but up from the first row stays.
        if (to >= 0) Choose(to);
        return true;
    }
    if (key == VK_HOME || key == VK_END) Choose(key == VK_HOME ? 0 : int(entries.size()) - 1);
    return key == VK_HOME || key == VK_END;
}

void FolderPanel::Find(wchar_t letter) {
    const ULONGLONG now = GetTickCount64();
    if (now - typedAt > 900) typed.clear();
    typedAt = now;
    typed += letter;
    for (size_t i = 0; i < entries.size(); ++i)
        if (_wcsnicmp(entries[i].name.c_str(), typed.c_str(), typed.size()) == 0) return Choose(int(i));
}

bool FolderPanel::Extra(UINT message, WPARAM w, LPARAM, LRESULT& result) {
    if (message == WM_SHOWWINDOW && !w) {
        FrameClock::Instance().Stop(&offset);
        return false;
    }
    if (message == kRead) {
        if (w == turn && reading && found.valid()) {
            Taken(found.get());
            if (Visible()) Replace();
        }
        return true;
    }
    if (message == WM_CHAR && w > L' ') {
        Find(wchar_t(w));
        return true;
    }
    if (message != WM_KEYDOWN || !Key(w)) return false;
    result = 0;
    return true;
}

bool FolderPanel::Pointer(UINT message, float x, float y) {
    if (message == WM_LBUTTONDOWN) {
        held = Hovered() >= kItems ? Hovered() - kItems : -1;
        heldAt = D2D1::Point2F(x, y);
    } else if (message == WM_LBUTTONUP) {
        held = -1;
    } else if (message == WM_MOUSEMOVE && held >= 0 && size_t(held) < entries.size() && GetKeyState(VK_LBUTTON) < 0 &&
               std::hypot(x - heldAt.x, y - heldAt.y) > 7) {
        const std::wstring file = PathOf(size_t(held));
        held = -1;
        ResetPresses();
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        bool moved = false;
        file_drop::DragOut({file}, moved);
        // What was moved away is no longer here.
        if (Visible()) Go(path);
        return true;
    }
    return false;
}

}  // namespace otb
