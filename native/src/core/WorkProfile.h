#pragma once
#include <windows.h>

namespace otb {

// ONETASKBAR_LOOP_PROFILE (any value), or a file loop-profile.flag in the data folder: where the time goes at rest.
bool LoopProfile();

// The processor cycles one step of a background worker took, added up by name and written to the log every 30 s.
// Only the fixed step names and numbers are kept, and nothing at all unless LoopProfile() is on.
class WorkSpan {
public:
    explicit WorkSpan(const char* step);
    ~WorkSpan();
    WorkSpan(const WorkSpan&) = delete;
    WorkSpan& operator=(const WorkSpan&) = delete;

private:
    const char* name;
    ULONG64 began = 0;
};

}  // namespace otb
