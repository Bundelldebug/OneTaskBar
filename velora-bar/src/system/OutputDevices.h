#pragma once
#include <string>
#include <vector>

namespace otb {
enum class OutputType { Unknown, Earphones, Headphones, Speakers, Dac, Display, Buds };
struct OutputProfile {
    const char* id;
    const wchar_t* name;
    OutputType type;
    const char* glyph;
    const wchar_t* product;  // official product page; never a personal endpoint label
};
const std::vector<OutputProfile>& OutputProfiles();
const OutputProfile& OutputProfileById(const std::string& id);
const OutputProfile& OutputProfileFor(const std::wstring& name);
bool CheckOutputDevices();
}
