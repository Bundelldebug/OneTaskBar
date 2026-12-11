#pragma once

#include <algorithm>
#include <string>
#include <vector>
#include "core/Json.h"

namespace otb {
// The enabled list remains readable by legacy bars. The right list is membership, not a
// second source of order. Unknown IDs survive a reorder so newer plugins don't disappear.
class WidgetPlacement {
    using Id = std::wstring;
    using List = std::vector<Id>;
    List enabled, right;
    static Id Canon(Id id) {
        for (auto& c : id) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
        return id;
    }
    static List Split(const Id& csv) {
        List out;
        Id word;
        const auto push = [&] {
            if (!word.empty() && std::find(out.begin(), out.end(), word) == out.end()) out.push_back(word);
            word.clear();
        };
        for (wchar_t c : Canon(csv)) {
            if (c == L',' || c == L';' || c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') push();
            else word += c;
        }
        push();
        return out;
    }
    static Id Join(const List& list) {
        Id result;
        for (const auto& id : list) { if (!result.empty()) result += L','; result += id; }
        return result;
    }
public:
    static WidgetPlacement Parse(const Id& csv, const Id& rightCsv = L"world") {
        WidgetPlacement p;
        p.enabled = Split(csv);
        p.right = Split(rightCsv);
        auto memory = std::find(p.enabled.begin(), p.enabled.end(), L"memory");
        if (memory != p.enabled.end()) {
            // Keep the existing System slot when both were present; otherwise use
            // Memory's exact position and side. Unrelated entries stay where they were.
            if (p.Enabled(L"system")) {
                p.enabled.erase(memory);
            } else {
                *memory = L"system";
                std::erase(p.right, L"system");
                if (p.IsRight(L"memory")) p.right.push_back(L"system");
            }
        }
        std::erase_if(p.right, [&](const auto& id) { return !p.Enabled(id); });
        return p;
    }
    static WidgetPlacement Read(const Json& j) {
        return Parse(j["TopBarWidgets"].String(L"system,weather,world"),
                     j["TopBarWidgetsRight"].String(L"world"));
    }
    // The lower dock has one ordered list. Reorder the entire saved list (including
    // temporarily hidden or unknown kinds), but never migrate or write upper preferences.
    static bool ReorderLower(Json& value, const Id& id, const Id& before) {
        if (!value["ShowLowerBarWidgets"].Bool(true)) return false;
        WidgetPlacement model;
        model.enabled = Split(value["BarWidgets"].String(L"system,weather,focus"));
        if (!model.Move(id, false, before)) return false;
        value.Set("BarWidgets", Json::Of(Join(model.enabled)));
        return true;
    }
    bool Enabled(const Id& id) const { return std::find(enabled.begin(), enabled.end(), Canon(id)) != enabled.end(); }
    bool IsRight(const Id& id) const { return std::find(right.begin(), right.end(), Canon(id)) != right.end(); }
    List Lane(bool side) const {
        List out;
        for (const auto& id : enabled) if (IsRight(id) == side) out.push_back(id);
        return out;
    }
    // Empty before = end of this lane. Any invalid/stale key or drop on self is a no-op.
    bool Move(const Id& idArg, bool side, const Id& beforeArg = {}) {
        const Id id = Canon(idArg), before = Canon(beforeArg);
        if (!Enabled(id) || id == before || (!before.empty() && (!Enabled(before) || IsRight(before) != side))) return false;
        const auto previous = Lane(side);
        const bool same = IsRight(id) == side;
        auto next = previous;
        std::erase(next, id);
        next.insert(std::find(next.begin(), next.end(), before), id);
        if (same && next == previous) return false;
        std::erase(enabled, id);
        std::erase(right, id);
        if (side) right.push_back(id);
        auto at = std::find(enabled.begin(), enabled.end(), before);
        if (before.empty()) {
            for (auto i = enabled.begin(); i != enabled.end(); ++i)
                if (IsRight(*i) == side) at = i + 1;
        }
        enabled.insert(at, id);
        return true;
    }
    void SetEnabled(const Id& idArg, bool on, bool side) {
        const Id id = Canon(idArg);
        if (id.empty() || id == L"memory") return;
        if (!on) { std::erase(enabled, id); std::erase(right, id); return; }
        if (Enabled(id)) { if (IsRight(id) != side) Move(id, side); return; }
        enabled.push_back(id);
        if (side) right.push_back(id);
    }
    void Save(Json& j) const {
        j.Set("TopBarWidgets", Json::Of(Join(enabled)));
        j.Set("TopBarWidgetsRight", Json::Of(Join(Lane(true))));

    }
};
}  // namespace otb
