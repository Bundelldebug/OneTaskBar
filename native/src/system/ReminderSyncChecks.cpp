#include "system/ReminderSync.h"

#include <algorithm>
#include <map>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"

namespace otb::google_tasks {

namespace {

// Google Tasks as far as the exchange uses it: twenty tasks to a page.
struct StandIn {
    std::vector<std::pair<std::wstring, std::wstring>> open;  // id, title
    int made = 0;
    bool offline = false;
    std::string broken;  // answers a list with this instead

    std::string Page(size_t from) const {
        Json list = Json::Object(), items = Json::Array();
        list.Set("kind", Json::Of(std::wstring(L"tasks#tasks")));
        for (size_t i = from; i < open.size() && i < from + 20; ++i) {
            Json task = Json::Object();
            task.Set("id", Json::Of(open[i].first));
            task.Set("title", Json::Of(open[i].second));
            task.Set("status", Json::Of(std::wstring(L"needsAction")));
            items.Push(task);
        }
        if (!open.empty()) list.Set("items", items);
        if (from + 20 < open.size()) list.Set("nextPageToken", Json::Of(std::to_wstring(from + 20)));
        return list.Serialize();
    }

    bool Answer(const std::wstring& method, const std::wstring& path, const std::string& body, DWORD& code, std::string& response) {
        if (offline) return false;
        code = 200;
        if (method == L"GET") {
            const size_t at = path.find(L"&pageToken=");
            response = broken.empty() ? Page(at == std::wstring::npos ? 0 : size_t(_wtoi(path.c_str() + at + 11))) : broken;
        } else if (method == L"POST") {
            const std::wstring id = L"made" + std::to_wstring(++made);
            open.emplace_back(id, Json::Parse(body)["title"].String());
            response = "{\"id\":\"" + Narrow(id) + "\"}";
        } else {
            const std::wstring id = path.substr(path.find_last_of(L'/') + 1);
            if (!std::erase_if(open, [&id](const auto& task) { return task.first == id; })) code = 404;
        }
        return true;
    }
    Send Line() {
        return [this](const wchar_t* method, const std::wstring& path, const std::string& body, DWORD& code, std::string& response) {
            return Answer(method, path, body, code, response);
        };
    }
};

bool Holds(const std::wstring& title) {
    const auto items = ReadLocal();
    return std::any_of(items.begin(), items.end(), [&title](const Reminder& r) { return r.title == title; });
}

// As Complete() does it, without the network.
void CompleteHere(const std::wstring& title) {
    for (const auto& r : ReadLocal())
        if (r.title == title) {
            if (!r.googleId.empty()) QueueCompletion(r.googleId);
            ChangeLocal([&r](std::vector<Reminder>& items) { return std::erase_if(items, [&r](const Reminder& i) { return i.id == r.id; }) > 0; });
            return;
        }
}

void AddHere(const std::wstring& title) {
    ChangeLocal([&title](std::vector<Reminder>& items) {
        items.push_back(Reminder{MakeId(), L"", title, L"", false});
        return true;
    });
}

}  // namespace

bool ReminderSyncSelfTest() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    auto check = [&passed](bool ok, const char* name) {
        Log("tasks-test", std::string(ok ? "pass " : "FAIL ") + name);
        passed = passed && ok;
    };
    StandIn google;
    const Send line = google.Line();
    ChangeLocal([](std::vector<Reminder>& items) { items.clear(); return true; });
    for (int i = 0; i < 51; ++i) google.open.emplace_back(L"g" + std::to_wstring(i), L"task " + std::to_wstring(i));
    AddHere(L"only here");
    check(Synchronize(line).done && ReadLocal().size() == 52 && Holds(L"task 50") && Holds(L"only here"), "51 tasks over three pages, and the local one");
    check(google.open.size() == 52 && Synchronize(line).done && google.open.size() == 52 && ReadLocal().size() == 52, "the local one is sent once");

    for (const char* broken : {"", "{\"kind\":\"tasks#tasks\",\"items\":[{\"id\":\"g0\"", "<html>sign in</html>", "{}", "[]"}) {
        google.broken = *broken ? broken : " ";
        const SyncOutcome outcome = Synchronize(line);
        check(!outcome.done && outcome.damaged && ReadLocal().size() == 52, "a damaged answer changes nothing");
    }
    google.broken.clear();

    google.offline = true;
    CompleteHere(L"task 7");
    AddHere(L"written offline");
    SendPending(line);
    check(!Synchronize(line).done && !Holds(L"task 7") && Holds(L"written offline"), "offline: completed and written here");
    google.offline = false;
    check(Synchronize(line).done && !Holds(L"task 7") && Holds(L"written offline") && google.open.size() == 52, "back online: both reach Google, nothing returns");
    check(!Holds(L"task 7") && std::none_of(google.open.begin(), google.open.end(), [](const auto& t) { return t.first == L"g7"; }), "the completion was sent");

    google.open.erase(google.open.begin());
    check(Synchronize(line).done && !Holds(L"task 0"), "completed on Google: gone here");

    AddHere(L"same");
    AddHere(L"same");
    google.open.emplace_back(L"twin", L"same");
    Synchronize(line);
    const auto twins = ReadLocal();
    check(std::count_if(twins.begin(), twins.end(), [](const Reminder& r) { return r.title == L"same"; }) == 2, "two reminders of one name both stay");

    const size_t before = ReadLocal().size();
    HANDLE held = CreateFileW((LegacyDataFolder() + L"\\reminders.json").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    AddHere(L"while locked");
    const bool locked = !Synchronize(line).done && ReadLocal().size() == before;
    CloseHandle(held);
    check(held != INVALID_HANDLE_VALUE && locked && ReadLocal().size() == before, "a locked file is neither emptied nor written");

    check(Unlink() && ReadLocal().size() == before, "disconnecting keeps every reminder");
    google.open.clear();
    check(Synchronize(line).done && ReadLocal().size() == before && google.open.size() == before, "another empty account receives them");
    return passed;
}

}  // namespace otb::google_tasks
