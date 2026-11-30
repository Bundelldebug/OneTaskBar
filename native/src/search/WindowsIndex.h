#pragma once
#include <atomic>
#include <string>
#include <vector>

namespace otb {

// The Windows Search index (C# LauncherSearch.Files, Search.CollatorDSO): up to 30 files under `home` whose name holds
// every word of one of the spellings of the question, newest first. Empty when the index cannot be asked.
std::vector<std::wstring> IndexedFiles(const std::vector<std::wstring>& spellings, const std::wstring& home, const std::atomic<bool>& cancelled);

}  // namespace otb
