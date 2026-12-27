// Dock: folders and files kept among the apps. A folder opens over its button (FolderPanel) and takes files dropped on it;
// something dropped between two apps is kept there.
#include <algorithm>

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "dock/Dock.h"
#include "launcher/FolderPanel.h"
#include "shell/AppGroups.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "ui/DockLook.h"
#include "ui/Draw.h"
#include "ui/FileDrop.h"
#include "ui/GlassMenu.h"
#include "ui/Loc.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr float kGapReach = 8;  // DIPs on either side of the place between two apps
constexpr float kDividerWidth = 17;
}

void Dock::AddDivider(const std::wstring& key) {
    std::vector<std::wstring> before;
    int number = 1;
    for (const auto& item : all) {
        if (!item.pinned) continue;
        before.push_back(item.pin.key);
        if (PlaceOf(item.pin) == Place::Divider) number = std::max(number, _wtoi(item.pin.target.c_str()) + 1);
    }
    Pin pin = PlacePin(std::to_wstring(number), Place::Divider);
    pin.name = loc::Say(L"구분선", L"Divider", L"区切り線", L"分隔线");
    if (!data::SetDockPinned({pin.key, pin.name, L"", pin.target, L""}, true)) return;
    auto after = before;
    const auto at = std::find(after.begin(), after.end(), key);
    after.insert(at == after.end() ? at : at + 1, pin.key);
    before.push_back(pin.key);
    data::SetDockOrder(before, after);
    ReloadDockOrder();
    ReloadPins();
}

void Dock::DividerMenu(const Item& item) {
    if (!data::Writable()) return;
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    const int choice = glass_menu::Run({{1, loc::Say(L"구분선 빼기", L"Remove divider", L"区切り線を削除", L"移除分隔线"), "close"}}, at);
    menuOpen = false;
    if (choice == 1 && data::SetDockPinned({item.pin.key, item.pin.name, L"", item.pin.target, L""}, false)) ReloadPins();
}

// Where the row may have buttons of different widths a divider takes little room; elsewhere a whole place.
void Dock::NarrowDividers() {
    if (style::DockVertical() || style::DexLowerBar()) return;
    for (auto& item : items)
        if (PlaceOf(item.pin) == Place::Divider) item.width = kDividerWidth;
}

void Dock::OpenPlace(const Item& item) {
    if (PlaceOf(item.pin) == Place::Divider) return;
    if (PlaceOf(item.pin) == Place::Group) {
        groups::Open(item.pin.target);
        return;
    }
    if (PlaceOf(item.pin) == Place::File) {
        Log("dock", "open a file kept here");
        LaunchApp(L"", item.pin.target);
        return;
    }
    if (!folder) folder.reset(new FolderPanel());
    previews.Close();
    HideTip();
    RECT button = MoreKey();
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].pin.key == item.pin.key) button = AppColumn(ItemX(i), ItemWidth(i));
    folder->Toggle(item.pin.target, button);
}

void Dock::PlaceMenu(const Item& item) {
    if (PlaceOf(item.pin) == Place::Group) return GroupMenu(item);
    if (PlaceOf(item.pin) == Place::Divider) return DividerMenu(item);
    const std::wstring path = item.pin.target;
    std::vector<GlassMenuItem> entries;
    if (PlaceOf(item.pin) == Place::Folder) entries.push_back({1, L"탐색기에서 열기", "folder"});
    else entries.push_back({1, L"열기", "window"});
    entries.push_back({2, L"파일 위치 열기", "folder"});
    entries.push_back({3, L"경로 복사", "clipboard"});
    if (data::Writable()) {
        entries.push_back({});
        entries.push_back({4, L"작업표시줄에서 빼기", "close"});
    }
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    const int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (choice == 1) shell::Open(path);
    else if (choice == 2) shell::ShowInFolder(path);
    else if (choice == 3) shell::CopyText(path);
    else if (choice == 4 && data::SetDockPinned({item.pin.key, item.pin.name, L"", path, L""}, false)) ReloadPins();
}

int Dock::GapAt(int along) const {
    if (!data::Writable()) return -1;
    const float x = float(along) / apps.Scale();
    int gap = 0;
    float at = appFirst;
    for (size_t i = 0; i <= items.size(); ++i) {
        const bool more = i < items.size() && items[i].pinned;
        if (more && items[i].further) {
            at += ItemWidth(i);
            continue;
        }
        if (std::abs(x - at) <= kGapReach) return gap;
        if (!more) break;
        at += ItemWidth(i);
        ++gap;
    }
    return -1;
}

void Dock::DrawGap(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush) const {
    if (dropGap < 0) return;
    float at = appFirst;
    int gap = 0;
    for (size_t i = 0; i < items.size() && items[i].pinned; ++i) {
        if (!items[i].further && gap++ == dropGap) break;
        at += ItemWidth(i);
    }
    const D2D1_COLOR_F before = brush->GetColor();
    brush->SetColor(D2D1::ColorF(0x409CFF));
    context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(at - 1.5f, 7, at + 1.5f, 37)), 1.5f, 1.5f), brush);
    brush->SetColor(before);
}

void Dock::PinPaths(const std::vector<std::wstring>& paths, int gap) {
    std::vector<std::wstring> before, added;
    for (const auto& item : all)
        if (item.pinned) before.push_back(item.pin.key);
    for (const auto& path : paths) {
        const int32_t kind = otb_place_kind(path.data(), path.size());
        const Pin pin = PlacePin(path, kind == 1 ? Place::Folder : kind == 2 ? Place::File : Place::None);
        const auto same = [&](const std::wstring& key) { return _wcsicmp(key.c_str(), pin.key.c_str()) == 0; };
        if (std::any_of(added.begin(), added.end(), same)) continue;
        // What is here already only moves.
        if (std::none_of(before.begin(), before.end(), same)) {
            if (!data::SetDockPinned({pin.key, pin.name, pin.appId, pin.target, pin.executable}, true)) continue;
            before.push_back(pin.key);
        }
        added.push_back(pin.key);
    }
    if (added.empty()) return;
    std::vector<std::wstring> after;
    const auto isAdded = [&](const std::wstring& key) { return std::any_of(added.begin(), added.end(), [&](const auto& one) { return _wcsicmp(one.c_str(), key.c_str()) == 0; }); };
    for (size_t i = 0; i <= before.size(); ++i) {
        if (int(i) == gap) after.insert(after.end(), added.begin(), added.end());
        if (i < before.size() && !isAdded(before[i])) after.push_back(before[i]);
    }
    data::SetDockOrder(before, after);
    Log("dock", "kept " + std::to_string(added.size()) + " places");
    ReloadDockOrder();
    ReloadPins();
}

void Dock::PickFolder() {
    menuOpen = true;
    const std::wstring path = rust::Take(otb_folder_pick(apps.Handle()));
    menuOpen = false;
    if (!path.empty()) PinPaths({path}, int(std::count_if(all.begin(), all.end(), [](const Item& item) { return item.pinned; })));
}

}  // namespace otb
