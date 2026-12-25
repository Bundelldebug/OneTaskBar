#include "settings/Backup.h"

#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"
#include "shell/DataStore.h"

namespace otb::backup {

namespace {

std::wstring FileName(const char* name, size_t length) { return std::wstring(name, name + length); }

// The data files as the app itself reads and writes them.
const OtbStore kStore{
    [](const char* name, size_t length, void* into) {
        Json value;
        if (!data::Load(FileName(name, length), value)) return false;
        if (value.IsNull()) return true;
        const std::string text = value.Serialize();
        otb_backup_give(into, text.data(), text.size());
        return true;
    },
    [](const char* name, size_t length, const char* text, size_t size) {
        return data::Save(FileName(name, length), Json::Parse(std::string(text, size)));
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
