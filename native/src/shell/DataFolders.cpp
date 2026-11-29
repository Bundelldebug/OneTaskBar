// Folder changes of the Start pins and the all-apps screen (C# StartPinStore.CreateFolder / Rename / Extract / Dissolve
// / Combine); both stores share the format, so `file` is start-pins.json or apps-layout.json.
#include <windows.h>
#include <objbase.h>

#include <cwctype>
#include <functional>

#include "shell/DataStore.h"

namespace otb {

namespace {

bool Same(const std::wstring& a, const std::wstring& b) { return !a.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0; }
bool IsFolder(const Json& node) { return !node["Children"].Items().empty(); }

// "folder:" + Guid.NewGuid().ToString("N").
std::wstring NewFolderKey() {
    GUID id{};
    CoCreateGuid(&id);
    wchar_t text[40];
    swprintf(text, 40, L"%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x", id.Data1, id.Data2, id.Data3, id.Data4[0], id.Data4[1], id.Data4[2], id.Data4[3], id.Data4[4],
             id.Data4[5], id.Data4[6], id.Data4[7]);
    return L"folder:" + std::wstring(text);
}

Json Folder(const std::wstring& key, const std::wstring& name, Json children) {
    Json folder = Json::Object();
    folder.Set("Key", Json::Of(key));
    folder.Set("Name", Json::Of(name));
    folder.Set("AppID", Json());
    folder.Set("Target", Json());
    folder.Set("Executable", Json());
    folder.Set("Children", std::move(children));
    return folder;
}

// StartPinStore.Change: the list read again, edited, written; false when unchanged or not writable.
bool Change(const std::wstring& file, const std::function<bool(std::vector<Json>&)>& edit) {
    if (!data::Writable()) return false;
    Json list;
    if (!data::Load(file, list)) return false;
    std::vector<Json> nodes = list.Items();
    if (!edit(nodes)) return false;
    Json next = Json::Array();
    for (auto& node : nodes) next.Push(node);
    return data::Save(file, next);
}

}  // namespace

std::wstring data::FolderName(const std::wstring& value) {
    std::wstring name;
    for (wchar_t c : value) {
        if (iswcntrl(c)) continue;
        if (name.size() >= 48) break;
        name += c;
    }
    size_t first = name.find_first_not_of(L" \t"), last = name.find_last_not_of(L" \t");
    name = first == std::wstring::npos ? L"" : name.substr(first, last - first + 1);
    return name.empty() ? L"폴더" : name;
}

std::wstring data::CreateFolder(const std::wstring& file, const std::wstring& appKey) {
    std::wstring key = NewFolderKey();
    bool saved = Change(file, [&](std::vector<Json>& list) {
        for (auto& node : list)
            if (!IsFolder(node) && Same(node["Key"].String(), appKey)) {
                Json children = Json::Array();
                children.Push(node);
                node = Folder(key, L"폴더", children);
                return true;
            }
        return false;
    });
    return saved ? key : L"";
}

bool data::RenameFolder(const std::wstring& file, const std::wstring& folder, const std::wstring& name) {
    if (name.find_first_not_of(L" \t\r\n") == std::wstring::npos) return false;
    return Change(file, [&](std::vector<Json>& list) {
        for (auto& node : list)
            if (IsFolder(node) && Same(node["Key"].String(), folder)) {
                if (node["Name"].String() == FolderName(name)) return false;
                node.Set("Name", Json::Of(FolderName(name)));
                return true;
            }
        return false;
    });
}

bool data::ExtractFromFolder(const std::wstring& file, const std::wstring& key) {
    return Change(file, [&](std::vector<Json>& list) {
        for (size_t i = 0; i < list.size(); ++i) {
            if (!IsFolder(list[i])) continue;
            auto& children = list[i].MutableMember("Children").MutableItems();
            for (size_t c = 0; c < children.size(); ++c) {
                if (!Same(children[c]["Key"].String(), key)) continue;
                Json app = children[c];
                children.erase(children.begin() + long(c));
                bool empty = children.empty();
                list.insert(list.begin() + long(i) + 1, app);
                if (empty) list.erase(list.begin() + long(i));
                return true;
            }
        }
        return false;
    });
}

bool data::DissolveFolder(const std::wstring& file, const std::wstring& key) {
    return Change(file, [&](std::vector<Json>& list) {
        for (size_t i = 0; i < list.size(); ++i) {
            if (!IsFolder(list[i]) || !Same(list[i]["Key"].String(), key)) continue;
            std::vector<Json> children = list[i]["Children"].Items();
            list.erase(list.begin() + long(i));
            list.insert(list.begin() + long(i), children.begin(), children.end());
            return true;
        }
        return false;
    });
}

bool data::CombineInFolder(const std::wstring& file, const std::wstring& source, const std::wstring& target) {
    return Change(file, [&](std::vector<Json>& list) {
        long moving = -1, anchor = -1;
        for (size_t i = 0; i < list.size(); ++i) {
            if (moving < 0 && Same(list[i]["Key"].String(), source)) moving = long(i);
            if (anchor < 0 && Same(list[i]["Key"].String(), target)) anchor = long(i);
        }
        if (moving < 0 || anchor < 0 || moving == anchor || IsFolder(list[size_t(moving)])) return false;
        Json app = list[size_t(moving)];
        list.erase(list.begin() + moving);
        if (anchor > moving) --anchor;
        Json& into = list[size_t(anchor)];
        if (IsFolder(into)) {
            into.MutableMember("Children").Push(app);
        } else {
            Json children = Json::Array();
            children.Push(into);
            children.Push(app);
            into = Folder(NewFolderKey(), L"폴더", children);
        }
        return true;
    });
}

}  // namespace otb
