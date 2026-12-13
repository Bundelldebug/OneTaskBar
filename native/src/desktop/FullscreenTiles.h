#pragma once
#include <optional>
#include <functional>
#include <string>
#include <vector>

#include "core/Json.h"
#include "desktop/WidgetTiles.h"

namespace otb {

struct FullscreenFamily {
    const wchar_t* key;
    const wchar_t* title;
    std::vector<std::wstring> spans;
};
const std::vector<FullscreenFamily>& FullscreenFamilies();

// The collapsed player's two-row board. Persisted tokens are shared with the C# FullscreenTileStrip.
class FullscreenTiles {
public:
    struct Cell { int column = -1; float row = -1; };
    static std::vector<Cell> Place(const std::vector<int>& columns, const std::vector<int>& rows, int limit);
    void Load(HWND window);
    void Retire();
    void Draw(ID2D1DeviceContext* context, float width, float top, float room, float opacity,
              const TileScheme& scheme, const SYSTEMTIME& now, const MediaSession::State& media);
    bool Message(UINT message, WPARAM w, LPARAM l, float scale);
    bool Escape();
    void EndEdit();
    void ProbeEdit();
    void ProbePicker() {
        choosing = true;
        if (redraw)
            redraw();
    }
    std::string CheckEdits();  // test data copy only; restores settings before returning
    std::function<void()> redraw;
    std::function<void(const std::wstring&)> invoke;
    std::function<void(int)> tileAction;

private:
    struct Entry {
        std::wstring token;
        WidgetTile tile;
        bool action = false;
        D2D1_RECT_F box{};
        bool visible = false;
    };
    enum Role { kEntry, kRemove, kSize, kMove, kAdd, kDone, kChoose, kChooseClose };
    struct Spot {
        D2D1_RECT_F box;
        Role role;
        int entry = -1;
        std::wstring value;
    };
    void Sync(const Json& settings);
    void Save(const std::vector<std::wstring>& tokens, bool actions);
    void Activate(const Spot& spot);
    void Remove(int index);
    void Resize(int index, const std::wstring& span);
    void Move(int index, int delta);
    void Drop(int index, float x, float y);
    int Hit(float x, float y) const;
    void BeginEdit(int index);
    void CancelPress();
    void Editor(ID2D1DeviceContext* context, float width, float bottom);
    void Chooser(ID2D1DeviceContext* context, float width, float top, float bottom);

    HWND host = nullptr;
    std::vector<Entry> entries;
    std::vector<Spot> spots;
    std::vector<std::wstring> savedTiles, savedActions;
    Com<ID2D1Layer> layer;
    int selected = -1, pressed = -1;
    Spot pressSpot{};
    D2D1_POINT_2F pressAt{}, pointer{};
    float fit = 1, pickerScroll = 0;
    bool enabled = true, editing = false, choosing = false, dragging = false, held = false, interactive = false;

    void DrawTileEntry(ID2D1DeviceContext*& context, auto& scheme, const SYSTEMTIME& now, auto& media, size_t& index,
        D2D1_RECT_F& box);
    void FitTileCells(ID2D1DeviceContext*& context, float& width, float& top, float& room, float& opacity, auto& scheme,
        const SYSTEMTIME& now, auto& media, auto& columns, auto& rows);
    void AddTileChoice(auto& options);
    void ActivateEntry(auto& spot);
    bool ResolveTileClick(UINT& message, WPARAM& wParam, LPARAM& lParam, float& scale, float& x, float& y, int& hot);
    std::optional<bool> HandleTileHold(UINT& message, WPARAM& wParam);
    static void FindFreeCells(auto& columns, auto& rows, auto& used, auto& result, size_t& index, float& best, int& c);
};

}  // namespace otb
