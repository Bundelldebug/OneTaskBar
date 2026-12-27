#pragma once
#include <optional>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "settings/SettingsModel.h"
#include "settings/SettingsPaint.h"
#include "ui/Motion.h"
#include "ui/TextField.h"

namespace otb::settings {

// What one control is: the thing it belongs to and its number there. Stable across redraws.
using Key = std::pair<const void*, int>;

// One place the pointer acts on, rebuilt by every drawing; the last one under the pointer wins.
struct Spot {
    D2D1_RECT_F rect;
    Key key;
    std::function<void()> click;
    // Sliders: called with the pointer's x while held (release false) and once when let go (release true).
    std::function<void(float x, bool release)> drag;
    TextField* field = nullptr;
    bool button = false;  // has the Motion.Button press
    // For the keyboard and screen readers: what it is called, whether it is on (-1: it is no switch), a slider's step.
    std::wstring name;
    int on = -1;
    std::function<void(int)> nudge;
};

struct Field {
    std::unique_ptr<TextField> box;
    std::function<void(const std::wstring&)> commit;  // Enter
    bool commitOnLeave = false;
};

// What a page keeps between drawings.
struct ViewState {
    double arrival = 2;  // settled unless the Fluid page/window arrival starts it
    std::map<const Block*, Tween> toggles;
    std::map<Key, ButtonPress> presses;
    std::set<const Block*> expanded;
    std::map<const void*, Field> fields;
    // The slider being dragged and the value under the pointer.
    const Block* slider = nullptr;
    int sliderValue = 0;
    // The open drop-down: its block (or the owner's key), the box it hangs from, its choices.
    const void* combo = nullptr;
    D2D1_RECT_F comboBox{};
    std::vector<std::wstring> comboOptions;
    int comboSelected = -1;
    std::function<void(int)> comboPick;
    float comboScroll = 0;
    // A search result being shown: where its block lies (window DIPs while drawn), and a soft light over it that fades.
    const Block* locate = nullptr;
    float locatedTop = -1, locatedBottom = -1;
    const Block* flash = nullptr;
    double flashTime = 0;
    static constexpr double kFlashSeconds = 1.8;
};

// Draws the blocks of a page, or only measures them while `context` is null.
class BlockPainter {
public:
    BlockPainter(ID2D1DeviceContext* context, const Palette& palette, ViewState& state, std::vector<Spot>& spots, const D2D1_RECT_F& clip)
        : context(context), palette(palette), state(state), spots(spots), clip(clip) {}

    // The blocks from `y` down between `left` and `right` (the card's inner edges), with the separators; returns the
    // bottom.
    float Column(const std::vector<Block>& blocks, float left, float right, float y);
    // Top-level headings divide a settings page into separate cards; nested expanders remain a column.
    float Cards(const std::vector<Block>& blocks, float left, float right, float y);

    // Draws `body` with the button's press scale and opacity and adds its spot.
    void Button(const D2D1_RECT_F& box, Key key, const std::function<void()>& body, std::function<void()> click);
    void AddSpot(Spot spot);
    // A pill with a centred (or left aligned) label.
    void Chip(const D2D1_RECT_F& box, Key key, const std::wstring& label, bool selected, std::function<void()> click,
              Align align = Align::Center);
    // The closed drop-down box.
    void ComboBox(const D2D1_RECT_F& box, const void* owner, const std::vector<std::wstring>& options, int selected,
                  std::function<void(int)> pick);
    // A text box over `box`, kept for `owner`; `value` is its text when first made.
    TextField* Input(const D2D1_RECT_F& box, const void* owner, const std::wstring& value, bool masked, const std::wstring& hint,
                     D2D1_COLOR_F ground, D2D1_COLOR_F ink, std::function<void(const std::wstring&)> commit, bool commitOnLeave = false);

    ID2D1DeviceContext* context;
    const Palette& palette;
    ViewState& state;

private:
    float ColumnRange(const std::vector<Block>& blocks, size_t begin, size_t end, float left, float right, float y);
    float One(const Block& block, float left, float right, float y, bool first);
    float Heading(const Block& block, float left, float right, float y, bool first);
    // A row's icon, title and description, with `control` DIPs left free at the right end; the row's middle and bottom.
    struct RowPlace {
        float middle, bottom;
    };
    RowPlace Row(const Block& block, float left, float right, float y, float control);
    float Toggle(const Block& block, float left, float right, float y);
    float Choice(const Block& block, float left, float right, float y);
    float Chips(const Block& block, float left, float right, float y);
    float Glow(const Block& block, float left, float right, float y);
    float Buttons(const Block& block, float left, float right, float y);
    float Slider(const Block& block, float left, float right, float y);
    float Combo(const Block& block, float left, float right, float y);
    float DesktopStyle(const Block& block, float left, float right, float y);
    float Expander(const Block& block, float left, float right, float y);
    float InputRow(const Block& block, float left, float right, float y);
    float Power(const Block& block, float left, float right, float y);
    float Info(const Block& block, float left, float right, float y);
    float Charge(const Block& block, float left, float right, float y);
    float Wallpaper(const Block& block, float left, float right, float y);
    void Switch(const Block& block, float x, float middle);

    std::vector<Spot>& spots;
    D2D1_RECT_F clip;
    const Block* now = nullptr;  // the block being drawn, which names its controls
    void Describe(Spot& spot) const;

    void DrawTimeCard(float& left, float& right, float& y, int& arrived, float& preceding, D2D1_RECT_F& box,
        auto& body);
    float DrawBlockText(auto& block, float& left, float& right, float& y);
    void DrawChipOptions(auto& block, float& x, float& centerY, auto& self);
};

}  // namespace otb::settings
