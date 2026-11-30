#pragma once
#include <d2d1_1.h>

#include <string>

#include "core/Com.h"

namespace otb {

// BudsInfo.IsBuds: whether an output's name is a pair of Galaxy Buds.
bool IsBudsName(const std::wstring& name);

// The volume bar's and the output list's icon when the output is a pair of Galaxy Buds: the Galaxy Wearable app's
// picture of that model. False for any other output, or without the app (the caller draws its glyph then).
bool DrawOutputBuds(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size);

// The C# DeviceSymbol of the Buds toggle: the installed Galaxy Wearable app's picture of the model (no artwork is
// shipped), used as an alpha mask in the glyph's ink.
class BudsSymbol {
public:
    // Draws it uniformly in a `size` square around `center`; false when the app or its picture is missing (the caller
    // draws its own glyph then). `appId` is the Galaxy Buds app, `output` the current output's name.
    bool Draw(ID2D1DeviceContext* context, const std::wstring& appId, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size);

private:
    std::wstring file, known;
    Com<ID2D1Bitmap1> mask;
    ID2D1Device* device = nullptr;
};

}  // namespace otb
