#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "system/GoogleTasks.h"

// The reminders on this PC and their exchange with Google Tasks, without the account and the network: `Send` is one
// request to the Tasks API. A reminder leaves this PC only when the user completes it, or when Google's whole list was
// read and no longer holds it.
namespace otb::google_tasks {

using Send = std::function<bool(const wchar_t* method, const std::wstring& path, const std::string& body, DWORD& code, std::string& response)>;

std::wstring Trim(std::wstring text);
std::wstring MakeId();

// What is on this PC. A file that cannot be read now shows as it was last read.
std::vector<Reminder> ReadLocal();
// One change to them; `change` returns false to leave them alone. Never writes when the file could not be read.
bool ChangeLocal(const std::function<bool(std::vector<Reminder>&)>& change);

// Completed here, still to be told to Google; kept in a file until Google has answered.
bool QueueCompletion(const std::wstring& googleId);
// Sends waiting completions and reminders Google does not have yet. What fails stays for the next time.
void SendPending(const Send& send);
// Forgets the link to the Google account: every reminder stays, as a local one.
bool Unlink();

struct SyncOutcome {
    bool done = false, damaged = false;  // damaged: an answer that is not a whole task list
    DWORD code = 0;
    size_t count = 0;
};
SyncOutcome Synchronize(const Send& send);

// Against a stand-in for Google, on a copy of the data (needs ONETASKBAR_DATA_FOLDER).
bool ReminderSyncSelfTest();

}  // namespace otb::google_tasks
