#pragma once
#include <uiautomation.h>
#include "activity/Activities.h"
#include "core/Json.h"

namespace otb::custom {
std::vector<activity::Item> AssistantItems(IUIAutomation* automation, const Json& settings);
std::vector<activity::Item> BandizipItems(IUIAutomation* automation, bool enabled);
void NoteAssistantAttention(HWND window);
void NoteAssistantNotification(const std::wstring& appId);
bool OpenWorkActivity(const activity::Item& item);
}  // namespace otb::custom
