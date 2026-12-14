#include "launcher/FolderMenu.h"
#include "ui/TouchInput.h"

#include "launcher/AppMenu.h"
#include "shell/DataStore.h"

namespace otb {

namespace {
constexpr int kRename = 200, kDissolve = 201, kExtract = 202, kCreate = 203, kHide = 204, kGroup = 205, kGroupTargets = 1000;
}

static TileMenuResult ApplyTileMenuChoice(auto& where, auto& tile, auto& result, bool& writable, auto& extra,
    bool& isHidden) {
    std::vector<const StartTile*> targets;
    if (!where.openFolder.empty()) {
        if (!extra.empty()) extra.push_back({});
        extra.push_back({kExtract, L"폴더 밖으로 꺼내기", nullptr, writable});
    } else {
        // "폴더로 묶기": every other top-level tile, a folder to add to or an app to make a new folder with.
        GlassMenuItem group{kGroup, L"폴더로 묶기"};
        for (const auto& other : *where.top) {
            if (other.key == tile.key) continue;
            std::wstring name = where.name ? where.name(other) : other.name;
            group.children.push_back({kGroupTargets + int(targets.size()), other.Folder() ? name + L"에 추가" : name + L"와 새 폴더"});
            targets.push_back(&other);
        }
        group.enabled = writable && !group.children.empty();
        if (!extra.empty()) extra.push_back({});
        extra.push_back(group);
    }
    bool pinsChanged = false;
    int choice = RunAppMenu(tile, extra, &pinsChanged);
    if (pinsChanged) result.kind = TileMenuResult::Changed;
    if (choice == kHide) {
        if (data::SetHiddenApp(tile.key, !isHidden)) result.kind = TileMenuResult::HiddenChanged;
    } else if (choice == kCreate) {
        std::wstring folder = data::CreateFolder(where.file, tile.key);
        if (!folder.empty()) {
            result.kind = TileMenuResult::Rename;
            result.folder = folder;
        }
    } else if (choice == kExtract) {
        if (data::ExtractFromFolder(where.file, tile.key)) result.kind = TileMenuResult::Changed;
    } else if (choice >= kGroupTargets && choice < kGroupTargets + int(targets.size())) {
        if (data::CombineInFolder(where.file, tile.key, targets[size_t(choice - kGroupTargets)]->key)) result.kind = TileMenuResult::Changed;
    }
    return result;
}

TileMenuResult RunTileMenu(const TileMenuContext& where, const StartTile& tile) {
    TileMenuResult result;
    bool writable = data::Writable();
    if (tile.Folder()) {
        POINT at;
        input::PointerPosition(&at);
        int choice = glass_menu::Run({{kRename, L"폴더 이름 변경", nullptr, writable}, {kDissolve, L"폴더 풀기 · 앱 유지", nullptr, writable}}, at);
        if (choice == kRename) {
            result.kind = TileMenuResult::Rename;
            result.folder = tile.key;
        } else if (choice == kDissolve && data::DissolveFolder(where.file, tile.key)) {
            result.kind = TileMenuResult::Changed;
        }
        return result;
    }
    std::vector<GlassMenuItem> extra;
    bool isHidden = where.drawer && where.hidden && where.hidden(tile.key);
    if (where.drawer) {
        extra.push_back({kHide, isHidden ? L"모든 앱에 다시 표시" : L"모든 앱에서 숨기기", nullptr, writable});
        if (where.openFolder.empty()) {
            extra.push_back({});
            extra.push_back({kCreate, L"새 폴더 만들기", nullptr, writable});
        }
    }
    return ApplyTileMenuChoice(where, tile, result, writable, extra, isHidden);
}

}  // namespace otb
