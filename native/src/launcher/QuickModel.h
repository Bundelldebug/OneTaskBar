#pragma once
#include <string>
#include <vector>

namespace otb {

// The quick settings board as the C# app keeps it: QuickWidgetLayout (Data\quick-layout-9.json, four columns) and
// QuickToggleOrder (Data\quick-toggle-order-9.json, the toggle group's order and which toggles stand outside it).
// Saving goes through the data store, so nothing is written while the C# app runs.

struct QuickSlot {
    std::wstring key;
    int x = 0, y = 0, columns = 1, rows = 1;
    bool hidden = false;
};

class QuickLayout {
public:
    static constexpr int kColumns = 4, kMaximumHeight = 5, kMaximumRow = 96;
    static bool Slider(const std::wstring& key) { return key == L"brightness" || key == L"volume"; }

    // The saved layout (cleaned as QuickWidgetLayout.Restore), else the defaults.
    void Load();
    bool Save() const;
    void Reset();
    const std::vector<QuickSlot>& Items() const { return items; }
    const QuickSlot* Find(const std::wstring& key) const;
    // QuickWidgetBoard.PresentLayout: a copy with the idle media row shrunk and the toggle group expanded.
    QuickLayout Presented(bool mediaIdle, int expandedRows) const;
    void Restore(const std::vector<QuickSlot>& saved);
    bool Move(const std::wstring& key, int x, int y);
    bool Resize(const std::wstring& key, int columns, int rows, bool vertical);
    void SetHidden(const std::wstring& key, bool hidden);
    // The first free place for a widget.
    void PlaceFirst(const std::wstring& key);

private:
    QuickSlot* Mutable(const std::wstring& key);
    int MinimumRows(const std::wstring& key) const { return key == L"media" && !presentation ? 2 : 1; }
    void Pack(const std::wstring& priority);
    std::vector<QuickSlot> items;
    bool presentation = false;
};

class QuickOrder {
public:
    void Load();
    // The group's toggles in order.
    std::vector<std::wstring> Members() const;
    bool Contains(const std::wstring& key) const;
    bool Move(const std::wstring& source, const std::wstring& target, bool after);
    // Out of the group / back into it (at the end).
    bool Extract(const std::wstring& key);
    bool Regroup(const std::wstring& key);

private:
    bool Commit(const std::vector<std::wstring>& order, const std::vector<std::wstring>& out);
    std::vector<std::wstring> keys, outside;
};

}  // namespace otb
