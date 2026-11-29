#include "system/NotificationActivation.h"

#include <windows.h>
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

#include "core/Com.h"
#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/PackageLogo.h"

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

struct Payload {
    bool found = false;
    std::wstring launch, type;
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

// NotificationPayload.Parse: a ToastGeneric toast whose words are the notification's.
Payload Parse(const std::wstring& xml, const std::wstring& words) {
    Payload payload;
    if (xml.empty() || xml.size() > 524288) return payload;
    auto reader = Reader(xml);
    if (!reader) return payload;
    std::wstring launch, type, shown;
    bool generic = false, inText = false;
    int texts = 0;
    XmlNodeType node;
    while (reader->Read(&node) == S_OK) {
        if (node == XmlNodeType_Element) {
            std::wstring name = Name(reader.Get());
            if (name == L"toast") {
                launch = Attribute(reader.Get(), L"launch");
                type = Attribute(reader.Get(), L"activationType");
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
    return payload;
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

bool Invoke(const std::wstring& appId, const std::wstring& words) {
    Payload payload = Read(appId, words);
    if (!payload.found) return false;
    AllowSetForegroundWindow(ASFW_ANY);
    if (payload.type == L"protocol") {
        // Only a link with a scheme; a bare path in a toast is not run.
        size_t colon = payload.launch.find(L':');
        if (colon == std::wstring::npos || colon < 2) return false;
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", payload.launch.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    }
    CLSID id{};
    if (!Activator(appId, id)) return false;
    Com<INotificationActivationCallback> callback;
    HRESULT hr = CoCreateInstance(id, nullptr, CLSCTX_LOCAL_SERVER, IID_Callback, callback.PutVoid());
    if (SUCCEEDED(hr)) hr = callback->Activate(appId.c_str(), payload.launch.c_str(), nullptr, 0);
    if (FAILED(hr)) Log("notification", "activator hr=" + std::to_string(long(hr)));
    return SUCCEEDED(hr);
}

}  // namespace otb::activation::detail

namespace otb::activation {

void Open(const std::wstring& appId, const std::wstring& title, const std::wstring& body) {
    if (appId.empty()) return;
    std::thread([appId, words = title + body] {
        HRESULT ready = RoInitialize(RO_INIT_MULTITHREADED);
        bool opened = detail::Invoke(appId, words);
        Log("notification", opened ? "opened its own action" : "opened the app");
        if (!opened) LaunchApp(appId, L"");
        if (SUCCEEDED(ready)) RoUninitialize();
    }).detach();
}

}  // namespace otb::activation
