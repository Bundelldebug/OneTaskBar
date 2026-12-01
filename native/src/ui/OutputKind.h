#pragma once
#include "system/OutputDevices.h"

namespace otb {

inline const char* OutputKind(const std::wstring& name) {
    return OutputProfileFor(name).glyph;
}

}  // namespace otb
