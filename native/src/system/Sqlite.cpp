#include "system/Sqlite.h"

#include <windows.h>

#include <type_traits>

namespace otb {

Sqlite::Sqlite() {
    HMODULE module = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return;
    auto find = [module](auto& target, const char* name) {
        target = reinterpret_cast<std::remove_reference_t<decltype(target)>>(reinterpret_cast<void*>(GetProcAddress(module, name)));
        return target != nullptr;
    };
    ready = find(open, "sqlite3_open_v2") && find(close, "sqlite3_close") && find(busy, "sqlite3_busy_timeout") &&
            find(progress, "sqlite3_progress_handler") && find(prepare, "sqlite3_prepare_v2") && find(bind, "sqlite3_bind_text") &&
            find(bindNumber, "sqlite3_bind_int64") && find(step, "sqlite3_step") && find(columnBytes, "sqlite3_column_bytes") &&
            find(columnText, "sqlite3_column_text") && find(columnBlob, "sqlite3_column_blob") && find(finalize, "sqlite3_finalize") &&
            find(create, "sqlite3_create_function_v2") && find(valueText, "sqlite3_value_text") && find(valueBytes, "sqlite3_value_bytes") &&
            find(resultNull, "sqlite3_result_null") && find(resultText, "sqlite3_result_text");
}

Sqlite::Destructor Sqlite::Transient() { return reinterpret_cast<Destructor>(static_cast<INT_PTR>(-1)); }

Sqlite& Sqlite::Library() {
    static Sqlite library;
    return library;
}

}  // namespace otb
