#pragma once
#include <string>

// The owner's settings, pins, app folders and widgets in one file (native/rust/otb_core/src/backup.rs).
namespace otb::backup {

bool Save(const std::wstring& path);
enum class Result { kRestored, kNotBackup, kFailed };
// The app has to start again to show it; what was there is kept in backup-before-restore.json.
Result Restore(const std::wstring& path);
std::wstring Name();  // what a new backup is offered as

}  // namespace otb::backup
