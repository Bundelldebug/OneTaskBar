#pragma once
#include <string>
#include <vector>

#include "activity/Activities.h"
#include "core/Json.h"

namespace otb::custom {

// Prism's Override as a live activity (https://github.com/Bundelldebug/prism-music-android). Prism itself finds the
// owner's other devices and does the hand-over; One TaskBar only reads what the Prism PC app publishes about them in a
// small state file and asks Prism to act. The contract (file, fields, command line) is docs/PRISM_OVERRIDE.md.
//
// While another device plays, its name and track show as a live activity; pressing it starts Prism with
// `--override-pull <device id>` (play it here). Nothing shows while Prism is closed (the file goes stale) or without it.
std::vector<activity::Item> PrismOverrideItems(const Json& settings);
// The card's press: true when the item was Prism's.
bool OpenPrismOverride(const activity::Item& item);
void StopPrismOverride();

// The reader against fixture files (fresh, stale, malformed, paused, own device): false when any case is read wrongly.
bool PrismOverrideSelfTest();

}  // namespace otb::custom
