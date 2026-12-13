#pragma once
#include <d2d1_1.h>

#include <string>

#include "core/Com.h"
#include "system/BudsModel.h"

namespace otb {

// Retire the shared output symbol before releasing the drawing device.
void ReleaseOutputBuds();

// Shared output icon (legacy function name). Buds use the installed mask; other kinds use the device catalog.
// A muted device retains that icon with a slash. Built-in/unknown outputs return false for the original level glyph.
bool DrawOutputBuds(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size, bool muted = false);

// The C# DeviceSymbol of the Buds toggle: the installed Galaxy Wearable app's picture of the model (no artwork is
// shipped), used as an alpha mask in the glyph's ink.
class BudsSymbol {
public:
    bool Output(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size);
    void Reset();
    // Draws it uniformly in a `size` square around `center`; false when the app or its picture is missing (the caller
    // draws its own glyph then). `appId` is the Galaxy Buds app, `output` the current output's name.
    bool Draw(ID2D1DeviceContext* context, const std::wstring& appId, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size);

private:
    std::wstring file, knownApp, knownOutput, checkedOutput;
    bool checkedBuds = false;
    ULONGLONG retry = 0;
    Com<ID2D1Bitmap1> mask;
    ID2D1Device* device = nullptr;

    bool LoadBudsSymbol(ID2D1DeviceContext*& context, const std::wstring& appId, const std::wstring& output, size_t& bang,
        auto& current);
};

}  // namespace otb
