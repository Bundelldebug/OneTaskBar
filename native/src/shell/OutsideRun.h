#pragma once
#include <string>

// Work that must not happen inside this app's package: its registry writes would stay in the package's private copy,
// and an elevated child would carry the package identity. Task Scheduler starts a plain copy of the program for it,
// and the copy answers through named events.
namespace otb::outside {

enum class Result { kDone, kFailed, kCancelled, kTimedOut };

// Runs "<this program> <arguments> --done <token>" outside the package and waits for its answer. Blocks: use a worker.
Result Run(const std::wstring& arguments, int seconds);
// In the copy: answers the caller named by the --done token in `commandLine`.
void Finish(const std::wstring& commandLine, Result result);
// The word after `name` in `commandLine`, empty when it is not there.
std::wstring Word(const std::wstring& commandLine, const std::wstring& name);

}  // namespace otb::outside
