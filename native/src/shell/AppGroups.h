#pragma once
#include <string>
#include <vector>

#include "shell/Pins.h"
#include "shell/StartData.h"

// Apps kept together on the dock (the logic is otb_core's groups.rs; groups.json beside the log). A dock pin of
// Place::Group carries the group's id as its target.
namespace otb::groups {

struct App {
    Pin pin;
    std::wstring program;  // the file name its windows belong to, in small letters
};
struct Group {
    std::wstring name;
    std::vector<App> apps;
    StartTile preview;
};

// Read once and kept until it changes here; empty when there is no such group.
const Group& Of(const std::wstring& id);
void Forget();  // the kept ones: the file may be another one now
// Keeps `apps` and where their windows are; an empty id makes a new group. The id, or empty when nothing was kept.
std::wstring Save(const std::wstring& id, const std::vector<App>& apps);
inline bool IsFolder(const std::wstring& id) { return id.starts_with(L"folder-"); }
std::wstring AddShortcut(const std::wstring& id, const Pin& pin, const Pin* second = nullptr);
std::wstring ImportFolder(const StartTile& tile);
bool Rename(const std::wstring& id, const std::wstring& name);
// The last app goes with its group.
bool TakeOut(const std::wstring& id, size_t app);
bool Remove(const std::wstring& id);
// Starts what is not open and puts the windows in place as they appear. How many were started.
int Open(const std::wstring& id);
Pin PinOf(const std::wstring& id);

}  // namespace otb::groups
