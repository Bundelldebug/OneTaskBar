#pragma once
#include "core/Com.h"
#include <wincodec.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace otb {
// Map only resources. Rebuild a one-image ICO in memory so WIC handles both
// compressed PNG frames and legacy colour/mask frames without GDI objects.
// One RT_ICON picture wrapped into a one-entry .ico file and decoded.
inline Com<IWICBitmap> DecodeIconResource(IWICImagingFactory* wic, const BYTE* directoryEntry, const BYTE* image, DWORD size) {
    const DWORD offset = 22;
    std::vector<BYTE> ico(offset + size);
    ico[2] = ico[4] = 1;
    std::memcpy(ico.data() + 6, directoryEntry, 8);
    std::memcpy(ico.data() + 14, &size, 4);
    std::memcpy(ico.data() + 18, &offset, 4);
    std::memcpy(ico.data() + offset, image, size);
    Com<IWICStream> stream;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmap> bitmap;
    if (SUCCEEDED(wic->CreateStream(stream.Put())) &&
        SUCCEEDED(stream->InitializeFromMemory(ico.data(), DWORD(ico.size()))) &&
        SUCCEEDED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.Put())) &&
        SUCCEEDED(decoder->GetFrame(0, frame.Put()))) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(frame->GetSize(&w, &h)) && w && h && w <= 256 && h <= 256)
            wic->CreateBitmapFromSource(frame.Get(), WICBitmapCacheOnLoad, bitmap.Put());
    }
    return bitmap;
}

inline Com<IWICBitmap> ExecutableIcon(IWICImagingFactory* wic, const std::wstring& path, int pixels, int iconIndex = 0) {
    if (!wic || path.size() < 3 || path[1] != L':' || path[2] != L'\\') return {};
    struct Mapping {
        HMODULE module;
        ~Mapping() { if (module) FreeLibrary(module); }
    } file{LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)};
    if (!file.module) return {};
    HRSRC group = nullptr;
    if (iconIndex < 0) {
        group = FindResourceW(file.module, MAKEINTRESOURCEW(-iconIndex), RT_GROUP_ICON);
    } else {
        struct Pick {
            int wanted;
            int seen;
            HRSRC group;
        } pick{iconIndex, 0, nullptr};
        EnumResourceNamesW(file.module, RT_GROUP_ICON, [](HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR data) -> BOOL {
            auto* into = reinterpret_cast<Pick*>(data);
            if (into->seen++ == into->wanted) {
                into->group = FindResourceW(module, name, type);
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LONG_PTR>(&pick));
        group = pick.group;
    }
    if (!group) return {};
    auto bytes = [&](HRSRC res) {
        return static_cast<const BYTE*>(LockResource(LoadResource(file.module, res)));
    };
    const DWORD length = SizeofResource(file.module, group);
    const auto* directory = bytes(group);
    if (!directory || length < 20) return {};
    auto word = [](const BYTE* p) { return int(p[0]) + 256 * int(p[1]); };
    const int count = word(directory + 4);
    if (!count || count > 512 || length < 6u + 14u * count || word(directory + 2) != 1) return {};
    const BYTE* best = nullptr;
    int score = -1000000;
    for (int i = 0; i < count; ++i) {
        const auto* entry = directory + 6 + 14 * i;
        const int size = entry[0] ? entry[0] : 256;
        const int rank = (size >= pixels ? 512 - size : size) * 64 + std::min(32, word(entry + 6));
        if (rank > score) {
            best = entry;
            score = rank;
        }
    }
    HRSRC icon = FindResourceW(file.module, MAKEINTRESOURCEW(word(best + 12)), RT_ICON);
    if (!icon) return {};
    DWORD size = SizeofResource(file.module, icon);
    const auto* image = bytes(icon);
    if (!size || size > 4 * 1024 * 1024 || !image) return {};
    return DecodeIconResource(wic, best, image, size);
}
}
