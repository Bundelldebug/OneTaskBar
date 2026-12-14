#pragma once
#include <string>
#include <vector>

namespace otb {

// C# YouTubeArtwork: Windows only hands over a tiny cover for a browser. With the YouTube option (or the one allowed
// video) set, the exact playing title is looked up in Samsung Internet's current profile history, and that video's
// image is fetched from YouTube's image server. Nothing is read or requested without the option.
namespace youtube {

bool Allowed(const std::wstring& appId, const std::wstring& title);

// The JPEG bytes of the matching video's large image; empty when nothing matched or loaded. Blocks: worker threads only.
std::vector<unsigned char> Read(const std::wstring& appId, const std::wstring& title);

}  // namespace youtube

}  // namespace otb
