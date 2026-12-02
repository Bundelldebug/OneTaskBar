#pragma once
#include "core/Json.h"
#include "search/SearchData.h"
#include "shell/AppWindows.h"

namespace otb::recent {

// Same recent-apps.json keys/tick epoch as C#. No idle timer, process scan or global hook.
bool Record(const std::wstring& key, double ticks = 0);
void Prepare(std::vector<CatalogApp>& catalog, const std::vector<AppWindow>& running);
std::vector<const CatalogApp*> Recommend(const std::vector<CatalogApp>& catalog, size_t limit);
bool Check();

}  // namespace otb::recent
