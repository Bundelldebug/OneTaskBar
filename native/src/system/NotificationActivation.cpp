#include "system/NotificationActivation.h"

#include <windows.h>
#include <shobjidl.h>
#include <roapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <windows.data.xml.dom.h>
#include <windows.ui.notifications.h>
#include <winstring.h>
#include <xmllite.h>

#include <algorithm>
#include <cwctype>
#include <set>
#include <thread>
#include <vector>

#include "core/Background.h"
#include "core/Com.h"
#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/PackageLogo.h"
#include "system/NotificationCenterRoute.h"
#include "system/Sqlite.h"

// Named, not anonymous: GCC devirtualises calls through COM interfaces it believes are local to this file.
namespace otb::activation::detail {

namespace N = ABI::Windows::UI::Notifications;
namespace X = ABI::Windows::Data::Xml::Dom;

// notificationactivationcallback.h
struct INotificationActivationCallback : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Activate(LPCWSTR appId, LPCWSTR arguments, const void* data, ULONG count) = 0;
};
const IID IID_Callback = {0x53E31837, 0x6600, 0x4A81, {0x93, 0x95, 0x75, 0xCF, 0xFE, 0x74, 0x6F, 0x94}};

struct Text {
    HSTRING_HEADER header;
    HSTRING value = nullptr;
    explicit Text(const wchar_t* text) { WindowsCreateStringReference(text, UINT32(wcslen(text)), &header, &value); }
};

struct Action {
    std::wstring content, arguments, type;
};

struct Payload {
    bool found = false;
    std::wstring launch, type;
    std::vector<Action> actions;  // the toast's buttons, in order (context-menu ones left out)
};

std::wstring Bare(const std::wstring& text) {
    std::wstring result;
    for (wchar_t c : text)
        if (!std::iswspace(c)) result += c;
    return result;
}

// An XmlLite reader over a string held in memory.
Com<IXmlReader> Reader(const std::wstring& xml) {
    Com<IXmlReader> reader;
    std::wstring marked = L"\xFEFF" + xml;
    Com<IStream> stream;
    *stream.Put() = SHCreateMemStream(reinterpret_cast<const BYTE*>(marked.data()), UINT(marked.size() * sizeof(wchar_t)));
    if (!stream || FAILED(CreateXmlReader(__uuidof(IXmlReader), reader.PutVoid(), nullptr))) return Com<IXmlReader>();
    reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    if (FAILED(reader->SetInput(stream.Get()))) return Com<IXmlReader>();
    return reader;
}

std::wstring Name(IXmlReader* reader) {
    const wchar_t* name = nullptr;
    return SUCCEEDED(reader->GetLocalName(&name, nullptr)) && name ? name : L"";
}

std::wstring Attribute(IXmlReader* reader, const wchar_t* name) {
    std::wstring result;
    if (reader->MoveToAttributeByName(name, nullptr) == S_OK) {
        const wchar_t* value = nullptr;
        if (SUCCEEDED(reader->GetValue(&value, nullptr)) && value) result = value;
    }
    reader->MoveToElement();
    return result;
}

static Payload ParseToastPayload(const std::wstring& words, auto& payload, auto& reader) {
    std::wstring launch, type, shown;
    std::vector<Action> actions;
    bool generic = false, inText = false;
    int texts = 0;
    XmlNodeType node;
    while (reader->Read(&node) == S_OK) {
        if (node == XmlNodeType_Element) {
            std::wstring name = Name(reader.Get());
            if (name == L"toast") {
                launch = Attribute(reader.Get(), L"launch");
                type = Attribute(reader.Get(), L"activationType");
            } else if (name == L"action") {
                Action action{Attribute(reader.Get(), L"content"), Attribute(reader.Get(), L"arguments"), Attribute(reader.Get(), L"activationType")};
                if (action.type.empty()) action.type = L"foreground";
                if (Attribute(reader.Get(), L"placement") != L"contextMenu" && action.type != L"system" && !action.arguments.empty())
                    actions.push_back(std::move(action));
            } else if (name == L"binding") {
                generic = Attribute(reader.Get(), L"template") == L"ToastGeneric";
            } else if (name == L"text" && generic && !reader->IsEmptyElement()) {
                inText = ++texts <= 2;
            }
        } else if (node == XmlNodeType_EndElement) {
            std::wstring name = Name(reader.Get());
            if (name == L"text") inText = false;
            else if (name == L"binding") generic = false;
        } else if (inText && (node == XmlNodeType_Text || node == XmlNodeType_CDATA)) {
            const wchar_t* value = nullptr;
            if (SUCCEEDED(reader->GetValue(&value, nullptr)) && value) shown += value;
        }
    }
    if (shown.empty() || Bare(shown) != Bare(words)) return payload;
    payload.found = true;
    payload.launch = launch;
    payload.type = type.empty() ? L"foreground" : type;
    payload.actions = std::move(actions);
    return payload;
}

// NotificationPayload.Parse: a ToastGeneric toast whose words are the notification's.
Payload Parse(const std::wstring& xml, const std::wstring& words) {
    Payload payload;
    if (xml.empty() || xml.size() > 524288) return payload;
    auto reader = Reader(xml);
    if (!reader) return payload;
    return ParseToastPayload(words, payload, reader);
}

// NotificationPayload.Read: the one matching toast in the app's history; two different ones are no answer.
Payload Read(const std::wstring& appId, const std::wstring& words) {
    Payload result;
    Com<N::IToastNotificationManagerStatics2> statics;
    Text name(L"Windows.UI.Notifications.ToastNotificationManager");
    if (FAILED(RoGetActivationFactory(name.value, __uuidof(N::IToastNotificationManagerStatics2), statics.PutVoid()))) return result;
    Com<N::IToastNotificationHistory> history;
    Com<N::IToastNotificationHistory2> listing;
    if (FAILED(statics->get_History(history.Put())) || !history ||
        FAILED(history->QueryInterface(__uuidof(N::IToastNotificationHistory2), listing.PutVoid())))
        return result;
    Text app(appId.c_str());
    Com<__FIVectorView_1_Windows__CUI__CNotifications__CToastNotification> toasts;
    if (FAILED(listing->GetHistoryWithId(app.value, toasts.Put())) || !toasts) return result;
    unsigned count = 0;
    toasts->get_Size(&count);
    std::set<std::wstring> seen;
    for (unsigned i = 0; i < std::min(count, 64u); ++i) {
        Com<N::IToastNotification> toast;
        Com<X::IXmlDocument> document;
        Com<X::IXmlNodeSerializer> serializer;
        if (FAILED(toasts->GetAt(i, toast.Put())) || !toast || FAILED(toast->get_Content(document.Put())) || !document ||
            FAILED(document->QueryInterface(__uuidof(X::IXmlNodeSerializer), serializer.PutVoid())))
            continue;
        HSTRING xml = nullptr;
        if (FAILED(serializer->GetXml(&xml))) continue;
        UINT32 length = 0;
        const wchar_t* chars = WindowsGetStringRawBuffer(xml, &length);
        Payload payload = Parse(std::wstring(chars, length), words);
        WindowsDeleteString(xml);
        if (!payload.found) continue;
        seen.insert(payload.type + L'\x1e' + payload.launch);
        result = payload;
    }
    if (seen.size() != 1) result.found = false;
    return result;
}

static void ReadStoredXml(UINT32& id, std::wstring& found, auto& sql, std::string& sender, auto& database,
    auto& statement) {
    sql.busy(database, 30);
    // the sender's own record first; then the notification by its number alone (Phone Link posts each
    // phone app's notifications under a handler of that app, not under the id Windows reports for it).
    const char* queries[] = {
        "SELECT n.Payload FROM Notification n JOIN NotificationHandler h ON n.HandlerId=h.RecordId "
        "WHERE n.Id=?1 AND h.PrimaryId=?2 LIMIT 1",
        "SELECT n.Payload FROM Notification n WHERE n.Id=?1 AND ?2 IS NOT NULL LIMIT 1"};
    for (const char* query : queries) {
        if (!found.empty()) break;
        if (statement) {
            sql.finalize(statement);
            statement = nullptr;
        }
        if (sql.prepare(database, query, -1, &statement, nullptr) != 0) continue;
        sql.bindNumber(statement, 1, static_cast<long long>(id));
        sql.bind(statement, 2, sender.data(), int(sender.size()), Sqlite::Transient());
        if (sql.step(statement) == 100) {
            int size = sql.columnBytes(statement, 0);
            const auto* bytes = static_cast<const unsigned char*>(sql.columnBlob(statement, 0));
            if (bytes && size > 1 && size <= 524288) {
                std::wstring xml;
                if ((bytes[0] == 255 && bytes[1] == 254) || bytes[1] == 0) {
                    xml.assign(reinterpret_cast<const wchar_t*>(bytes), size_t(size) / sizeof(wchar_t));
                } else {
                    const char* narrow = reinterpret_cast<const char*>(bytes);
                    int length = MultiByteToWideChar(CP_UTF8, 0, narrow, size, nullptr, 0);
                    xml.resize(size_t(std::max(0, length)));
                    MultiByteToWideChar(CP_UTF8, 0, narrow, size, xml.data(), length);
                }
                if (!xml.empty() && xml.front() == 0xFEFF) xml.erase(0, 1);
                while (!xml.empty() && !xml.back()) xml.pop_back();
                found = xml;
            }
        }
    }
}

// NativeToastAssets.Read: this notification's own XML from Windows' database, read only.
std::wstring StoredText(const std::wstring& appId, UINT32 id) {
    std::wstring found;
    Sqlite& sql = Sqlite::Library();
    wchar_t user[MAX_PATH]{};
    if (!sql.ready || !GetEnvironmentVariableW(L"USERPROFILE", user, MAX_PATH)) return found;
    auto utf8 = [](const std::wstring& text) {
        int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
        std::string result(size_t(std::max(0, length)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), result.data(), length, nullptr, nullptr);
        return result;
    };
    std::string file = utf8(std::wstring(user) + L"\\AppData\\Local\\Microsoft\\Windows\\Notifications\\wpndatabase.db");
    std::string sender = utf8(appId);
    void* database = nullptr;
    void* statement = nullptr;
    if (sql.open(file.c_str(), &database, 1, nullptr) == 0) {
        ReadStoredXml(id, found, sql, sender, database, statement);
    }
    if (statement) sql.finalize(statement);
    if (database) sql.close(database);
    return found;
}

Payload Stored(const std::wstring& appId, UINT32 id, const std::wstring& words) {
    std::wstring xml = StoredText(appId, id);
    return xml.empty() ? Payload{} : Parse(xml, words);
}

bool ParseClsid(std::wstring text, CLSID& id) {
    if (text.empty()) return false;
    if (text.front() != L'{') text = L"{" + text + L"}";
    return SUCCEEDED(CLSIDFromString(text.c_str(), &id));
}

std::wstring FileText(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return L"";
    std::string bytes;
    char block[8192];
    DWORD read = 0;
    while (bytes.size() < 1048576 && ReadFile(file, block, sizeof(block), &read, nullptr) && read) bytes.append(block, read);
    CloseHandle(file);
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);
    int length = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    std::wstring result(size_t(std::max(0, length)), L'\0');
    if (length > 0) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), result.data(), length);
    return result;
}

// NotificationActivation.Callback: the app's registered toast activator, or the one its package manifest names.
bool Activator(const std::wstring& appId, CLSID& id) {
    std::wstring path = L"Software\\Classes\\AppUserModelId\\" + appId;
    for (HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        wchar_t value[64]{};
        DWORD size = sizeof(value);
        if (RegGetValueW(hive, path.c_str(), L"CustomActivator", RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS && ParseClsid(value, id))
            return true;
    }
    size_t mark = appId.find(L'!');
    if (mark == std::wstring::npos) return false;
    std::wstring folder = PackageFolder(appId.substr(0, mark)), application = appId.substr(mark + 1);
    if (folder.empty()) return false;
    auto reader = Reader(FileText(folder + L"\\AppxManifest.xml"));
    if (!reader) return false;
    bool inside = false;
    XmlNodeType node;
    while (reader->Read(&node) == S_OK) {
        if (node == XmlNodeType_Element) {
            std::wstring name = Name(reader.Get());
            if (name == L"Application") inside = Attribute(reader.Get(), L"Id") == application;
            else if (inside && name == L"ToastNotificationActivation" && ParseClsid(Attribute(reader.Get(), L"ToastActivatorCLSID"), id)) return true;
        } else if (node == XmlNodeType_EndElement && Name(reader.Get()) == L"Application") {
            inside = false;
        }
    }
    return false;
}

// Runs one launch string the way Windows would: a link with a scheme is opened, anything else goes to the app's toast activator.
bool Run(const std::wstring& appId, const std::wstring& type, const std::wstring& launch) {
    AllowSetForegroundWindow(ASFW_ANY);
    if (type == L"protocol") {
        // Only a link with a scheme; a bare path in a toast is not run.
        size_t colon = launch.find(L':');
        if (colon == std::wstring::npos || colon < 2) return false;
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", launch.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    }
    CLSID id{};
    if (!Activator(appId, id)) {
        // No toast activator: Windows itself starts the app with the toast's arguments, as pressing the toast would.
        Com<IApplicationActivationManager> manager;
        if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_IApplicationActivationManager, manager.PutVoid()))) {
            Log("notification", "no activator and no activation manager");
            return false;
        }
        DWORD process = 0;
        HRESULT hr = manager->ActivateApplication(appId.c_str(), launch.c_str(), AO_NOERRORUI, &process);
        Log("notification", "no activator; started the app with its toast arguments, hr=" + std::to_string(long(hr)) + ", " + std::to_string(launch.size()) + " characters");
        return SUCCEEDED(hr);
    }
    Com<INotificationActivationCallback> callback;
    HRESULT hr = CoCreateInstance(id, nullptr, CLSCTX_LOCAL_SERVER, IID_Callback, callback.PutVoid());
    if (SUCCEEDED(hr)) hr = callback->Activate(appId.c_str(), launch.c_str(), nullptr, 0);
    if (FAILED(hr)) Log("notification", "activator hr=" + std::to_string(long(hr)));
    return SUCCEEDED(hr);
}

Payload Find(const std::wstring& appId, UINT32 notification, const std::wstring& words) {
    Payload payload = Stored(appId, notification, words);
    if (!payload.found) payload = Read(appId, words);
    return payload;
}

bool Invoke(const std::wstring& appId, UINT32 notification, const std::wstring& words) {
    Payload payload = Find(appId, notification, words);
    if (!payload.found) return false;
    return Run(appId, payload.type, payload.launch);
}

// The toast's own button (Samsung Internet's "continue the tab"), which the toast body's launch does not do: the first
// button that runs. False when the toast has none, so the caller opens it as an ordinary notification.
bool InvokeAction(const std::wstring& appId, UINT32 notification, const std::wstring& words) {
    Payload payload = Find(appId, notification, words);
    if (!payload.found) {
        Log("notification", "action: toast not found");
        return false;
    }
    Log("notification", "action: launch type=" + std::to_string(payload.type.size()) + " buttons=" + std::to_string(payload.actions.size()));
    for (const auto& action : payload.actions) {
        if (Run(appId, action.type, action.arguments)) {
            Log("notification", "ran its button");
            return true;
        }
    }
    return false;
}

}  // namespace otb::activation::detail

namespace otb::activation {

std::wstring StoredXml(const std::wstring& appId, UINT32 id) { return detail::StoredText(appId, id); }

void Open(const NotificationFeed::Item& item) {
    if (item.appId.empty()) return;
    notification_center::Entry entry{item.app, item.title, item.body, item.created};
    background::Run("NotificationActivation.Open", [appId = item.appId, id = item.id, entry] {
        HRESULT ready = RoInitialize(RO_INIT_MULTITHREADED);
        if (detail::Invoke(appId, id, entry.title + entry.body)) {
            Log("notification", "opened its own action");
        } else if (!notification_center::Open(entry)) {
            Log("notification", "opened the app");
            LaunchApp(appId, L"");
        }
        if (SUCCEEDED(ready)) RoUninitialize();
    });
}

void OpenAction(const NotificationFeed::Item& item) {
    if (item.appId.empty()) return;
    notification_center::Entry entry{item.app, item.title, item.body, item.created};
    background::Run("NotificationActivation.OpenAction", [appId = item.appId, id = item.id, entry] {
        HRESULT ready = RoInitialize(RO_INIT_MULTITHREADED);
        const std::wstring words = entry.title + entry.body;
        if (detail::InvokeAction(appId, id, words) || detail::Invoke(appId, id, words)) {
            Log("notification", "opened its own action");
        } else if (!notification_center::Open(entry)) {
            Log("notification", "opened the app");
            LaunchApp(appId, L"");
        }
        if (SUCCEEDED(ready)) RoUninitialize();
    });
}
}  // namespace otb::activation
