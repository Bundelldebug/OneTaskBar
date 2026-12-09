#pragma once
#include "dock/ReferenceAiWidgets.h"
namespace otb::reference_ai::detail {
Service Decode(const std::string& id, const std::string& utf8, std::int64_t now);
std::wstring Day(std::int64_t time);
bool IsLocalFolder(const std::wstring& folder);
}
