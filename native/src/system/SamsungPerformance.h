#pragma once
#include <memory>
#include <string>
#include <vector>

namespace otb {

// Samsung Settings' performance mode (C# SamsungPerformance): the modes the PC supports and the selected one from the
// registry, and changing it through the Samsung service's own request pipe (ModulePerformance/Value only). When the
// service refuses an outside client, the mode is chosen on Samsung Settings' own page (rust samsung.rs), as battery
// protection and its limit always are. Probe and the changes block; run them on a worker thread.
namespace samsung {

enum class Access { Unknown, Ready, Denied, Unavailable };

struct Mode {
    int id;
    std::wstring name;  // 조용함, 저소음, 최적화, 고성능
};

struct Protection {
    bool available = false, on = false;
    bool adjustable = false;  // the limit can be chosen, 50 to 90 % in tens
    int limit = 80;
};

struct State {
    Protection protection;
    bool available = false, stale = false;
    int selected = -1;
    int maximumFan = -1;  // -1 unknown, 0 off, 1 on (only for 고성능)
    std::vector<Mode> modes;
    std::wstring error;
};

State Read(bool installed);
Access Probe(bool force);
Access CurrentAccess();
std::wstring AccessMessage();
// Returns an error message, empty when the service applied the mode.
std::wstring Set(int value);
std::wstring SetProtection(bool on);
std::wstring SetLimit(int percent);
// For a check: shown and changed instead of the PC's own.
inline std::shared_ptr<State> probe;
// Opens Samsung Settings on its performance page.
void Open();

}  // namespace samsung

}  // namespace otb
