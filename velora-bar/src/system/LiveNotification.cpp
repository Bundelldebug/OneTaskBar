#include "system/LiveNotification.h"

#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>

#include <cmath>
#include <cwchar>
#include "core/Com.h"

namespace otb {
namespace {
std::wstring Attribute(IXmlReader* reader, const wchar_t* name) {
    std::wstring result;
    if (reader->MoveToAttributeByName(name, nullptr) == S_OK) {
        const wchar_t* value = nullptr;
        if (SUCCEEDED(reader->GetValue(&value, nullptr)) && value) result = value;
    }
    reader->MoveToElement();
    return result;
}
std::wstring Literal(std::wstring value) {
    // Windows data-bound values may be unavailable in a stored payload. Never display tokens or invent progress.
    return value.find(L'{') == std::wstring::npos ? value : std::wstring();
}
}  // namespace

void LiveNotification::ReadLiveProgress(auto& live, auto& reader, bool& complete) {
    live.kind = Kind::Progress;
    live.title = Literal(Attribute(reader.Get(), L"title"));
    live.status = Literal(Attribute(reader.Get(), L"status"));
    const auto value = Attribute(reader.Get(), L"value");
    wchar_t* end = nullptr;
    const double progress = wcstod(value.c_str(), &end);
    if (!value.empty() && end && !*end && std::isfinite(progress) && progress >= 0 && progress <= 1) {
        live.progress = progress;
        complete = progress >= 1;
    }
}

LiveNotification LiveNotification::ReadToastName(const std::wstring& xml, auto& live, auto& reader) {
    bool toast = false, generic = false, complete = false;
    HRESULT result;
    XmlNodeType type;
    while ((result = reader->Read(&type)) == S_OK) {
        const wchar_t* name = nullptr;
        if (FAILED(reader->GetLocalName(&name, nullptr)) || !name) continue;
        if (type == XmlNodeType_Element) {
            UINT depth = 0;
            reader->GetDepth(&depth);
            if (depth == 0 && wcscmp(name, L"toast") != 0) return LiveNotification{};
            if (wcscmp(name, L"toast") == 0 && depth == 0) {
                toast = true;
                const auto scenario = Attribute(reader.Get(), L"scenario");
                if (scenario == L"alarm") live.kind = Kind::Alarm;
                else if (scenario == L"reminder") live.kind = Kind::Reminder;
                else if (scenario == L"incomingCall") live.kind = Kind::Call;
            } else if (toast && wcscmp(name, L"binding") == 0) {
                generic = Attribute(reader.Get(), L"template") == L"ToastGeneric";
            } else if (toast && generic && wcscmp(name, L"progress") == 0) {
                ReadLiveProgress(live, reader, complete);
            }
        } else if (type == XmlNodeType_EndElement && wcscmp(name, L"binding") == 0) {
            generic = false;
        }
    }
    if (FAILED(result) || !toast || complete) return LiveNotification{};
    std::uint64_t hash = 1469598103934665603ull;
    for (wchar_t value : xml) {
        hash ^= std::uint16_t(value);
        hash *= 1099511628211ull;
    }
    live.revision = hash;
    return live;
}

LiveNotification LiveNotification::Parse(const std::wstring& xml) {
    LiveNotification live;
    if (xml.empty() || xml.size() > 524288) return live;
    const std::wstring marked = L"\xFEFF" + xml;
    Com<IStream> stream;
    *stream.Put() = SHCreateMemStream(reinterpret_cast<const BYTE*>(marked.data()), UINT(marked.size() * sizeof(wchar_t)));
    Com<IXmlReader> reader;
    if (!stream || FAILED(CreateXmlReader(__uuidof(IXmlReader), reader.PutVoid(), nullptr))) return live;
    reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    if (FAILED(reader->SetInput(stream.Get()))) return live;
    return ReadToastName(xml, live, reader);
}
}  // namespace otb
