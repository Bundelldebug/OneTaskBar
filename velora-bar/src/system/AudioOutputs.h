#pragma once
#include <string>
#include <vector>

namespace otb {

// The active sound outputs (C# Native.AudioOutputs / SetAudioOutput): id, friendly name and whether it is the
// default. Setting one makes it the default for all three roles through the shell's policy config object.
struct OutputDevice {
    std::wstring id, name;
    bool current = false;
};

std::vector<OutputDevice> AudioOutputs();
bool SetAudioOutput(const std::wstring& id);

}  // namespace otb
