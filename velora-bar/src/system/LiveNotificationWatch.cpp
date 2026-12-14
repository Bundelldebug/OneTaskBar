#include "system/LiveNotificationWatch.h"

#include <array>
#include <cstddef>
#include "system/NotificationFeed.h"

namespace otb {
LiveNotificationWatch::LiveNotificationWatch(HWND owner, std::wstring path) : target(owner), folder(std::move(path)) {
    if (folder.empty()) {
        wchar_t user[32768]{};
        const DWORD length = GetEnvironmentVariableW(L"USERPROFILE", user, ARRAYSIZE(user));
        if (length && length < ARRAYSIZE(user)) folder = std::wstring(user) + L"\\AppData\\Local\\Microsoft\\Windows\\Notifications";
    }
    stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (stop && wake) thread = std::thread([this] { Run(); });
}
LiveNotificationWatch::~LiveNotificationWatch() {
    if (stop) SetEvent(stop);
    if (thread.joinable()) thread.join();
    if (stop) CloseHandle(stop);
    if (wake) CloseHandle(wake);
}
void LiveNotificationWatch::SetActive(bool value) {
    if (active.exchange(value) != value && wake) SetEvent(wake);
}
void LiveNotificationWatch::ConsumeNotificationEntry(HANDLE& directory, HANDLE& ready) {
    alignas(DWORD) std::array<BYTE, 8192> buffer{};
    while (active && WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
        OVERLAPPED pending{};
        pending.hEvent = ready;
        ResetEvent(ready);
        if (!ReadDirectoryChangesW(directory, buffer.data(), DWORD(buffer.size()), FALSE,
                                   FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_FILE_NAME,
                                   nullptr, &pending, nullptr)) break;
        const HANDLE events[] = {stop, wake, ready};
        const DWORD result = WaitForMultipleObjects(3, events, FALSE, INFINITE);
        DWORD bytes = 0;
        if (result != WAIT_OBJECT_0 + 2) {
            CancelIoEx(directory, &pending);
            GetOverlappedResult(directory, &pending, &bytes, TRUE);
            if (result == WAIT_OBJECT_0) break;
            continue;
        }
        if (!GetOverlappedResult(directory, &pending, &bytes, FALSE)) break;
        bool changed = bytes == 0;  // An overflow needs one fresh snapshot too.
        for (DWORD at = 0; at + sizeof(FILE_NOTIFY_INFORMATION) <= bytes;) {
            const auto* entry = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer.data() + at);
            const DWORD end = at + DWORD(offsetof(FILE_NOTIFY_INFORMATION, FileName)) + entry->FileNameLength;
            if (end > bytes || (entry->FileNameLength & 1)) break;
            const std::wstring name(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
            changed = changed || _wcsicmp(name.c_str(), L"wpndatabase.db") == 0 || _wcsicmp(name.c_str(), L"wpndatabase.db-wal") == 0;
            if (!entry->NextEntryOffset || entry->NextEntryOffset > bytes - at) break;
            at += entry->NextEntryOffset;
        }
        if (changed && WaitForSingleObject(stop, 120) == WAIT_TIMEOUT && active) {
            PostMessageW(target, NotificationFeed::kNotificationMessage, 1, 0);
        }
    }
    CloseHandle(ready);
    CloseHandle(directory);
}

void LiveNotificationWatch::Run() {
    const HANDLE idle[] = {stop, wake};
    while (WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
        if (!active || folder.empty()) {
            if (WaitForMultipleObjects(2, idle, FALSE, INFINITE) == WAIT_OBJECT_0) break;
            continue;
        }
        HANDLE directory = CreateFileW(folder.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (directory == INVALID_HANDLE_VALUE) {
            if (WaitForMultipleObjects(2, idle, FALSE, INFINITE) == WAIT_OBJECT_0) break;
            continue;
        }
        HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ready) {
            CloseHandle(directory);
            break;
        }
        ConsumeNotificationEntry(directory, ready);
    }
}
}  // namespace otb
