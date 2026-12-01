#pragma once
#include <d2d1_1.h>

#include <string>
#include <vector>

namespace otb::widgets {

// Every desktop widget kind: its gallery category, its sizes ("2x2"), its own two colours and the Windows app a
// click opens. desktop-widgets.json rows name them by `key`.
struct Kind {
    const wchar_t* key;
    const wchar_t* title;
    int category;
    std::vector<std::wstring> spans;
    unsigned top, bottom;  // 0xRRGGBB
};

const std::vector<Kind>& Kinds();
const Kind* Find(const std::wstring& key);
const std::vector<const wchar_t*>& Categories();

// A colour of the right-click menu; `name` is what a row's "Color" holds. "glass" has no colour of its own.
struct Colour {
    const wchar_t* name;
    const wchar_t* title;
    unsigned top, bottom;
};
const std::vector<Colour>& Colours();
const Colour* FindColour(const std::wstring& name);

D2D1_COLOR_F Rgb(unsigned value, float alpha = 1);

// What a click opens when the row's "Open" is empty: "app:<AppUserModelID>", a settings or web address, "exe:<file>",
// or empty (nothing). The first candidate that is installed on this PC.
std::wstring DefaultTarget(const std::wstring& family);
// The row's choice ("" the default, "none", else a target).
std::wstring Target(const std::wstring& family, const std::wstring& open);
// Opens a target; false when there is nothing to open.
bool Launch(const std::wstring& target);
// The name shown for a target in the menu.
std::wstring TargetName(const std::wstring& target);

}  // namespace otb::widgets
