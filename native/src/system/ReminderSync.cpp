#include "system/ReminderSync.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"

namespace otb::google_tasks {

namespace {

constexpr wchar_t kRemindersFile[] = L"reminders.json";
constexpr wchar_t kLegacyTodoFile[] = L"fullscreen-todo.json";
constexpr wchar_t kOutboxFile[] = L"reminders-outbox.json";
constexpr wchar_t kList[] = L"/tasks/v1/lists/@default/tasks";
constexpr int kMostPages = 100;

std::mutex storeGate;     // the files
std::mutex exchangeGate;  // one exchange with Google at a time, so nothing is sent twice

// Empty when the file exists but cannot be read.
std::optional<std::vector<Reminder>> LoadLocked() {
    std::vector<Reminder> out;
    Json doc;
    if (!data::Load(kRemindersFile, doc)) return std::nullopt;
    for (const auto& item : doc.Items()) {
        Reminder r{item["id"].String(), item["googleId"].String(), Trim(item["title"].String()), Trim(item["due"].String()), item["completed"].Bool(false)};
        if (r.title.empty() || r.completed) continue;
        if (r.id.empty()) r.id = MakeId();
        out.push_back(std::move(r));
    }
    if (!out.empty()) return out;
    Json legacy;
    if (!data::Load(kLegacyTodoFile, legacy)) return std::nullopt;
    for (const auto& value : legacy.Items())
        if (std::wstring title = Trim(value.String()); !title.empty()) out.push_back(Reminder{MakeId(), L"", title, L"", false});
    return out;
}

bool SaveLocked(const std::vector<Reminder>& items) {
    Json rows = Json::Array(), legacy = Json::Array();
    for (const auto& r : items) {
        if (r.completed || r.title.empty()) continue;
        Json row = Json::Object();
        row.Set("id", Json::Of(r.id));
        if (!r.googleId.empty()) row.Set("googleId", Json::Of(r.googleId));
        row.Set("title", Json::Of(r.title));
        if (!r.dueIso.empty()) row.Set("due", Json::Of(r.dueIso));
        row.Set("completed", Json::Of(false));
        rows.Push(std::move(row));
        legacy.Push(Json::Of(r.title));
    }
    const bool saved = data::Save(kRemindersFile, rows);
    if (saved) data::Save(kLegacyTodoFile, legacy);
    return saved;
}

std::optional<std::vector<std::wstring>> OutboxLocked() {
    Json doc;
    if (!data::Load(kOutboxFile, doc)) return std::nullopt;
    std::vector<std::wstring> ids;
    for (const auto& id : doc.Items())
        if (!id.String().empty()) ids.push_back(id.String());
    return ids;
}

bool SaveOutboxLocked(const std::vector<std::wstring>& ids) {
    Json doc = Json::Array();
    for (const auto& id : ids) doc.Push(Json::Of(id));
    return data::Save(kOutboxFile, doc);
}

std::vector<std::wstring> Outbox() {
    std::lock_guard lock(storeGate);
    return OutboxLocked().value_or(std::vector<std::wstring>{});
}

void SendCompletions(const Send& send) {
    for (const auto& id : Outbox()) {
        DWORD code = 0;
        std::string response;
        const bool answered = send(L"PATCH", std::wstring(kList) + L"/" + id, "{\"status\":\"completed\"}", code, response);
        // Gone there already, or refused for good: nothing left to tell.
        if (!answered || !(code == 200 || code == 400 || code == 404 || code == 410)) {
            Log("tasks", "completion kept for later, http " + std::to_string(code));
            continue;
        }
        std::lock_guard lock(storeGate);
        if (auto ids = OutboxLocked(); ids && std::erase(*ids, id)) SaveOutboxLocked(*ids);
    }
}

// Google's name for a reminder just sent. Completed here meanwhile: Google has to hear of that too.
void Linked(const Reminder& sent, const std::wstring& googleId) {
    bool here = false;
    const bool saved = ChangeLocal([&](std::vector<Reminder>& items) {
        for (auto& item : items)
            if (item.id == sent.id) {
                item.googleId = googleId;
                here = true;
            }
        return here;
    });
    if (!saved && !here) QueueCompletion(googleId);
}

size_t SendAdditions(const Send& send) {
    size_t sent = 0;
    for (const auto& r : ReadLocal()) {
        if (!r.googleId.empty()) continue;
        Json payload = Json::Object();
        payload.Set("title", Json::Of(r.title));
        if (r.dueIso.size() == 10) payload.Set("due", Json::Of(r.dueIso + L"T00:00:00.000Z"));
        DWORD code = 0;
        std::string response;
        if (!send(L"POST", kList, payload.Serialize(), code, response) || (code != 200 && code != 201)) continue;
        const std::wstring id = Json::Parse(response)["id"].String();
        if (id.empty()) continue;
        Linked(r, id);
        ++sent;
    }
    return sent;
}

std::wstring Escaped(const std::wstring& token) {
    std::wstring out;
    for (unsigned char c : Narrow(token)) {
        wchar_t hex[4];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += wchar_t(c);
        else if (swprintf(hex, 4, L"%%%02X", c) > 0) out += hex;
    }
    return out;
}

// Every page, or nothing: half a list would look like deleted reminders.
std::optional<std::vector<Reminder>> ReadRemote(const Send& send, SyncOutcome& outcome) {
    std::vector<Reminder> items;
    std::wstring token;
    for (int page = 0; page < kMostPages; ++page) {
        std::string response;
        std::wstring path = std::wstring(kList) + L"?showCompleted=false&maxResults=100";
        if (!token.empty()) path += L"&pageToken=" + Escaped(token);
        outcome.code = 0;
        if (!send(L"GET", path, "", outcome.code, response) || outcome.code != 200) return std::nullopt;
        const Json list = Json::Parse(response);
        outcome.damaged = list.Type() != Json::Kind::Object || list["kind"].String() != L"tasks#tasks";
        if (outcome.damaged) return std::nullopt;
        for (const auto& task : list["items"].Items()) {
            if (task["status"].String() == L"completed" || task["deleted"].Bool(false)) continue;
            const std::wstring title = Trim(task["title"].String());
            if (!title.empty()) items.push_back(Reminder{MakeId(), task["id"].String(), title, task["due"].String().substr(0, 10), false});
        }
        token = list["nextPageToken"].String();
        if (token.empty()) return items;
    }
    outcome.damaged = true;
    return std::nullopt;
}

// Google's list becomes the local one; what exists only here stays, to be sent.
std::vector<Reminder> Merge(std::vector<Reminder> remote, std::vector<Reminder> local, const std::vector<std::wstring>& completed) {
    std::erase_if(remote, [&](const Reminder& r) { return std::find(completed.begin(), completed.end(), r.googleId) != completed.end(); });
    auto take = [&local](auto&& matches) -> std::wstring {
        auto found = std::find_if(local.begin(), local.end(), matches);
        if (found == local.end()) return {};
        std::wstring id = found->id;
        local.erase(found);
        return id;
    };
    std::vector<Reminder*> fresh;
    for (auto& r : remote) {
        if (std::wstring id = take([&r](const Reminder& l) { return l.googleId == r.googleId; }); !id.empty()) r.id = id;
        else fresh.push_back(&r);
    }
    // Written on both sides before they knew of each other.
    for (Reminder* r : fresh)
        if (std::wstring id = take([r](const Reminder& l) { return l.googleId.empty() && _wcsicmp(l.title.c_str(), r->title.c_str()) == 0; }); !id.empty()) r->id = id;
    for (auto& l : local)
        if (l.googleId.empty()) remote.push_back(std::move(l));
    return remote;
}

}  // namespace

std::wstring Trim(std::wstring s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return {};
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::wstring MakeId() {
    static std::atomic<unsigned long long> seq{1};
    return L"r" + std::to_wstring(GetTickCount64()) + L"_" + std::to_wstring(seq.fetch_add(1));
}

std::vector<Reminder> ReadLocal() {
    static std::vector<Reminder> last;
    std::lock_guard lock(storeGate);
    if (auto items = LoadLocked()) last = std::move(*items);
    return last;
}

bool ChangeLocal(const std::function<bool(std::vector<Reminder>&)>& change) {
    std::lock_guard lock(storeGate);
    auto items = LoadLocked();
    return items && change(*items) && SaveLocked(*items);
}

bool QueueCompletion(const std::wstring& googleId) {
    std::lock_guard lock(storeGate);
    auto ids = OutboxLocked();
    if (!ids) return false;
    if (std::find(ids->begin(), ids->end(), googleId) != ids->end()) return true;
    ids->push_back(googleId);
    return SaveOutboxLocked(*ids);
}

void SendPending(const Send& send) {
    std::lock_guard exchange(exchangeGate);
    SendCompletions(send);
    SendAdditions(send);
}

bool Unlink() {
    std::lock_guard exchange(exchangeGate);
    const bool cleared = ChangeLocal([](std::vector<Reminder>& items) {
        for (auto& item : items) item.googleId.clear();
        return true;
    });
    std::lock_guard lock(storeGate);
    return SaveOutboxLocked({}) && cleared;
}

SyncOutcome Synchronize(const Send& send) {
    std::lock_guard exchange(exchangeGate);
    SyncOutcome outcome;
    SendCompletions(send);
    auto remote = ReadRemote(send, outcome);
    if (!remote) return outcome;
    outcome.done = ChangeLocal([&](std::vector<Reminder>& items) {
        // Completed here since the list was asked for: the outbox already holds it.
        auto completed = OutboxLocked();
        if (!completed) return false;
        items = Merge(std::move(*remote), std::move(items), *completed);
        outcome.count = items.size();
        return true;
    });
    if (outcome.done) SendAdditions(send);
    return outcome;
}

}  // namespace otb::google_tasks
