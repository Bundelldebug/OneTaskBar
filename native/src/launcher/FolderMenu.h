#pragma once
#include <functional>
#include <string>
#include <vector>

#include "shell/StartData.h"

namespace otb {

// The C# tile menus of Start (StartWindow.PinMenu, store start-pins.json) and all apps (DrawerWindow.AppMenu, store
// apps-layout.json), on the glass menu:
// - a folder: "폴더 이름 변경", "폴더 풀기 · 앱 유지";
// - an app: the app menu (launcher/AppMenu); in all apps then "모든 앱에서 숨기기 / 다시 표시" and, at the top level,
//   "새 폴더 만들기"; inside an open folder "폴더 밖으로 꺼내기", else "폴더로 묶기" with a submenu of the other tiles
//   ("<folder>에 추가" / "<app>와 새 폴더").
// Entries that change data need the C# app to be off (shell/DataStore).
struct TileMenuResult {
    enum Kind { None, Changed, Rename, HiddenChanged } kind = None;
    std::wstring folder;  // Rename: the folder whose name takes the keyboard (opened first)
};

struct TileMenuContext {
    std::wstring file;                    // start-pins.json or apps-layout.json
    const std::vector<StartTile>* top;    // the top-level tiles of that store
    std::wstring openFolder;              // the folder shown, or empty
    bool drawer = false;                  // all apps (hide and new-folder entries)
    std::function<bool(const std::wstring&)> hidden;  // all apps: is this key hidden
    std::function<std::wstring(const StartTile&)> name;  // the name the panel shows
};

TileMenuResult RunTileMenu(const TileMenuContext& where, const StartTile& tile);

}  // namespace otb
