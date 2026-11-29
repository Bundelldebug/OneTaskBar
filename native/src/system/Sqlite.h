#pragma once

namespace otb {

// Windows' own SQLite (winsqlite3.dll), loaded on first use; `ready` is false without it. Read-only callers only.
struct Sqlite {
    using Function = void(__cdecl*)(void*, int, void**);
    using Progress = int(__cdecl*)(void*);
    using Destructor = void(__cdecl*)(void*);

    int(__cdecl* open)(const char*, void**, int, const char*) = nullptr;
    int(__cdecl* close)(void*) = nullptr;
    int(__cdecl* busy)(void*, int) = nullptr;
    void(__cdecl* progress)(void*, int, Progress, void*) = nullptr;
    int(__cdecl* prepare)(void*, const char*, int, void**, const char**) = nullptr;
    int(__cdecl* bind)(void*, int, const char*, int, Destructor) = nullptr;
    int(__cdecl* bindNumber)(void*, int, long long) = nullptr;
    int(__cdecl* step)(void*) = nullptr;
    int(__cdecl* columnBytes)(void*, int) = nullptr;
    const unsigned char*(__cdecl* columnText)(void*, int) = nullptr;
    const void*(__cdecl* columnBlob)(void*, int) = nullptr;
    int(__cdecl* finalize)(void*) = nullptr;
    int(__cdecl* create)(void*, const char*, int, int, void*, Function, Function, void*, void*) = nullptr;
    const unsigned char*(__cdecl* valueText)(void*) = nullptr;
    int(__cdecl* valueBytes)(void*) = nullptr;
    void(__cdecl* resultNull)(void*) = nullptr;
    void(__cdecl* resultText)(void*, const char*, int, Destructor) = nullptr;
    bool ready = false;

    // SQLITE_TRANSIENT: SQLite copies the text at once.
    static Destructor Transient();
    static Sqlite& Library();

private:
    Sqlite();
};

}  // namespace otb
