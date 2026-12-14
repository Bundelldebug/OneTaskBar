#pragma once
#include <windows.h>
#include <audioclient.h>

#include <string>
#include <vector>

#include "core/Com.h"

namespace otb {

// One app's sound on the default output (C# AppVolumes): every audio session of its program is moved together.
struct AppVolume {
    std::wstring name, path;
    float level = 0;
    bool muted = false, active = false;
    std::vector<Com<ISimpleAudioVolume>> sessions;
    void Apply(float level, bool muted);
};

// The apps with an audio session, the sounding ones first, then by name; at most eight.
std::vector<AppVolume> AppVolumes();

}  // namespace otb
