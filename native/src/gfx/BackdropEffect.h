#pragma once
#include "gfx/WinComp.h"

namespace otb::wc {

// The C# CompositionBlur.CreateVivid: a Gaussian blur of `blur` pixels over the live backdrop, then a saturation lift,
// as one composition effect brush (the liquid and Fluid glass). Null where Windows refuses the effect.
Com<C::ICompositionBrush> VividBackdrop(C::ICompositionBrush* backdrop, float blur, float saturation);

}  // namespace otb::wc
