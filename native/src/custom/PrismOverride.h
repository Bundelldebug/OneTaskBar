#pragma once
#include <string>
#include <vector>

#include "activity/Activities.h"
#include "core/Json.h"

namespace otb::custom {

// Prism's Override as a live activity (https://github.com/Bundelldebug/prism-music-android). Prism instances signed in to
// the same account announce themselves on the LAN with encrypted UDP beacons (multicast 239.255.77.83:48392, AES-256-CBC +
// HMAC-SHA256, keys from the account id and the shared passkey). This listener only reads those beacons: while another of
// the user's devices is playing, its device name, track and artist show as a live activity; the card opens the Prism app on
// this PC. Nothing is sent and nothing is handed over (that needs Prism's own TCP handshake).
//
// Off until switched on in the settings (LivePrismOverride) with the account id(s) (PrismOverrideAccount, comma separated)
// and the passkey (PrismOverridePasskey, at least 6 characters). The listener starts, restarts and stops with them.
std::vector<activity::Item> PrismOverrideItems(const Json& settings);
void StopPrismOverride();

// The beacon wire format on its own, for the check: derives the keys, builds an encrypted beacon exactly as Prism does
// and reads it back. Returns the playing flag and track of the inner message, or false when anything does not match.
bool PrismOverrideSelfTest(const std::wstring& account, const std::wstring& passkey, std::wstring& title, bool& playing);

}  // namespace otb::custom
