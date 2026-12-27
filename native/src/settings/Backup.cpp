#include "settings/Backup.h"

#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"
#include "shell/DataStore.h"

#include <windows.h>

#include <filesystem>
#include <fstream>

namespace otb::backup {

namespace {

std::wstring FileName(const char* name, size_t length) { return std::wstring(name, name + length); }

// The native app's own files lie beside its log, not among the C# app's.
bool Native(const std::wstring& name) { return name == L"snippets.json" || name == L"window-layouts.json" || name == L"groups.json"; }

// Through a file beside it, so that it is whole or as it was.
bool SaveNative(const std::wstring& name, const char* text, size_t size) {
    const std::wstring path = DataFolder() + L"\\" + name, beside = path + L".part";
    std::ofstream file(std::filesystem::path(beside), std::ios::binary);
    file.write(text, std::streamsize(size));
    file.close();
    return file.good() && MoveFileExW(beside.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// The data files as the app itself reads and writes them.
const OtbStore kStore{
    [](const char* name, size_t length, void* into) {
        Json value;
        const std::wstring file = FileName(name, length);
        if (Native(file)) value = Json::ReadFile(DataFolder() + L"\\" + file);
        else if (!data::Load(file, value)) return false;
        if (value.IsNull()) return true;
        const std::string text = value.Serialize();
        otb_backup_give(into, text.data(), text.size());
        return true;
    },
    [](const char* name, size_t length, const char* text, size_t size) {
        const std::wstring file = FileName(name, length);
        if (Native(file)) return SaveNative(file, text, size);
        return data::Save(file, Json::Parse(std::string(text, size)));
    }};

}  // namespace

bool Save(const std::wstring& path) { return otb_backup_save(path.data(), path.size(), kStore); }

Result Restore(const std::wstring& path) {
    const std::wstring kept = LegacyDataFolder() + L"\\backup-before-restore.json";
    const int result = otb_backup_restore(path.data(), path.size(), kept.data(), kept.size(), kStore);
    Log("backup", "restore: " + std::to_string(result));
    return static_cast<Result>(result);
}

std::wstring Name() { return rust::Take(otb_backup_name()); }

}  // namespace otb::backup
