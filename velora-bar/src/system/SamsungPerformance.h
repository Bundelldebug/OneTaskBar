#pragma once
#include <string>
#include <vector>

namespace otb {

// Samsung Settings' performance mode (C# SamsungPerformance): the modes the PC supports and the selected one from the
// registry, and changing it through the Samsung service's own request pipe (ModulePerformance/Value only; when the
// service refuses an outside client nothing else is tried). Probe and Set block; run them on a worker thread.
namespace samsung {

enum class Access { Unknown, Ready, Denied, Unavailable };

struct Mode {
    int id;
    std::wstring name;  // 조용함, 저소음, 최적화, 고성능
};

struct State {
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
// Opens Samsung Settings on its performance page.
void Open();

}  // namespace samsung

}  // namespace otb
