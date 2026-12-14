#pragma once
#include <wincodec.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "settings/SettingsPaint.h"
#include "ui/IconShape.h"
#include "ui/TextField.h"

namespace otb {

// The C# icon editor (AppIconStudio): the apps with a search box at the left; the original and the result side by
// side, the five ways of making the icon, an own image, the tile colour, the artwork size and PNG / ICO export at the
// right. What it saves is the C# AppIconOverrides store (icon-overrides\icons.json and the images beside it), and
// only while the C# app is off.
class IconStudio {
public:
    IconStudio();
    ~IconStudio();
    void Open(bool dark);
    // After a rule was saved or the squircle switch was pressed.
    std::function<void()> changed;

private:
    struct App {
        std::wstring name, identity, source;
    };
    struct Spot {
        D2D1_RECT_F box;
        std::function<void(float x)> press;
        bool drags = false;
    };

    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Render();
    void Filter();
    void Choose(int index);
    void Preview();
    void Import(bool asIs);
    void ChooseColour();
    void AddApp();
    void Save();
    void Export();
    void Squircle(bool on);

    Surface surface;
    TextField search;
    std::vector<App> apps;
    std::vector<int> shown;
    std::vector<Spot> spots;
    std::function<void(float)> dragging;
    settings::Palette palette{};

    int selected = -1;
    float scroll = 0;
    iconshape::Choice draft;
    Com<IWICBitmap> original;
    Com<IWICBitmapSource> imported;
    bool importedNew = false;  // chosen here, not yet written beside icons.json
    std::wstring imageName, status, description;
    Com<ID2D1Bitmap> before, after;
    bool squircle = false;

    void DrawIconTrack(ID2D1DeviceContext*& context, auto& button, float& right);
    void DrawIconEditor(ID2D1DeviceContext*& context, float& right);
    void DrawIconList(ID2D1DeviceContext*& context, auto& button);
    void SaveDraftIdentity(auto& app, std::wstring& name);
    void ExportIconImages(auto& picture, auto& bytes);
    bool HandleIconPress(float& x, float& y);
    bool HandleScaleChange(LPARAM& lParam, LRESULT& result, float& scale);
};

}  // namespace otb
