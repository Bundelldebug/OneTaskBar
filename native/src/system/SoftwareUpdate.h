#pragma once
#include <functional>
#include <string>

namespace otb {

// The C# SoftwareUpdate. Nothing is fetched until "업데이트 확인" is pressed; the installed app can then download the
// release's setup program, check it against the size and SHA-256 GitHub published, and run it.
namespace update {

// "10.0.2", or "9.5.12b" for a lettered re-release; from the native product version (CMakeLists.txt).
std::wstring Current();
// With the build code: "10.0.2 A1A1".
std::wstring Detail();
bool Beta();
// What this program was built for: "x64" or "ARM64".
std::wstring Architecture();
// Availability follows the product major version; a saved Fluid choice survives a stable run unchanged.
bool FluidAvailable();
int EffectiveUi(int requested);
// A new GitHub issue with the build details filled in; nothing is sent until Submit is pressed there.
std::wstring FeedbackAddress(int uiVersion);
// Asks GitHub for the newest release (betas too when chosen) and returns the line to show. Blocks: call on a worker.
std::wstring Check(bool betas);

// The newer setup program the last check found; not Ready() when there was none that can be verified.
struct Offer {
    std::wstring url;
    std::string sha256;  // lowercase hex
    unsigned long long size = 0;
    bool Ready() const { return !url.empty() && sha256.size() == 64 && size > 0; }
};
Offer Pending();
// Where the downloaded setup program is kept: <LocalAppData>\OneTaskBar\Updates\OneTaskBar-Setup.exe.
std::wstring SetupFile();
// HTTPS only. False, and no file left, unless exactly `size` bytes with that SHA-256 arrived. Blocks.
bool Download(const Offer& offer, const std::wstring& file, const std::function<void(int percent)>& progress);
// SHA-256 of a file in lowercase hex, empty when it cannot be read.
std::string Hash(const std::wstring& file);
// --download-test: the download and its checks against the release list itself (no program is fetched).
bool DownloadSelfTest(const std::wstring& folder);

}  // namespace update

}  // namespace otb
