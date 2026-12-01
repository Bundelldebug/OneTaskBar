#pragma once
#include <d2d1_1.h>

#include <string>

#include "core/Com.h"
#include "system/BudsModel.h"

namespace otb {

// Retire the shared output symbol before releasing the drawing device.
void ReleaseOutputBuds();

// The volume bar's and the output list's icon when the output is a pair of Galaxy Buds: the Galaxy Wearable app's
// picture of that model. False for any other output, or without the app (the caller draws its glyph then).
bool DrawOutputBuds(ID2D1DeviceContext* context, const std::wstring& output, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size);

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
};

}  // namespace otb
