#include "search/WindowsIndex.h"

#include <windows.h>
#include <oleauto.h>

#include <algorithm>
#include <initializer_list>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

namespace {

// ADO late bound: one call by name on an automation object. Arguments are given in their natural order.
HRESULT Call(IDispatch* target, const wchar_t* name, WORD kind, std::initializer_list<VARIANT> arguments, VARIANT* result) {
    if (!target) return E_POINTER;
    DISPID id = 0;
    LPOLESTR member = const_cast<LPOLESTR>(name);
    HRESULT hr = target->GetIDsOfNames(IID_NULL, &member, 1, LOCALE_USER_DEFAULT, &id);
    if (FAILED(hr)) return hr;
    std::vector<VARIANT> reversed(arguments);
    std::reverse(reversed.begin(), reversed.end());
    DISPPARAMS parameters{reversed.empty() ? nullptr : reversed.data(), nullptr, UINT(reversed.size()), 0};
    DISPID put = DISPID_PROPERTYPUT;
    if (kind == DISPATCH_PROPERTYPUT) {
        parameters.rgdispidNamedArgs = &put;
        parameters.cNamedArgs = 1;
    }
    return target->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, kind, &parameters, result, nullptr, nullptr);
}

struct Text {
    VARIANT value;
    explicit Text(const std::wstring& text) {
        VariantInit(&value);
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(text.c_str());
    }
    ~Text() { VariantClear(&value); }
};

struct Result {
    VARIANT value;
    Result() { VariantInit(&value); }
    ~Result() { VariantClear(&value); }
    IDispatch* Object() const { return value.vt == VT_DISPATCH ? value.pdispVal : nullptr; }
};

VARIANT Number(long number) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_I4;
    value.lVal = number;
    return value;
}

// One LIKE pattern's word: quotes doubled, the wildcard characters dropped.
std::wstring Word(const std::wstring& raw) {
    std::wstring word;
    for (wchar_t c : raw) {
        if (c == L'%' || c == L'_' || c == L'[' || c == L']') continue;
        word += c;
        if (c == L'\'') word += c;
    }
    return word;
}

std::wstring Where(const std::vector<std::wstring>& spellings) {
    std::wstring groups;
    for (const auto& spelling : spellings) {
        std::wstring group;
        int words = 0;
        size_t at = 0;
        while (at < spelling.size() && words < 6) {
            size_t start = spelling.find_first_not_of(L" \t", at);
            if (start == std::wstring::npos) break;
            size_t end = spelling.find_first_of(L" \t", start);
            if (end == std::wstring::npos) end = spelling.size();
            std::wstring word = Word(spelling.substr(start, end - start));
            ++words;
            at = end;
            if (word.empty()) continue;
            if (!group.empty()) group += L" AND ";
            group += L"System.ItemNameDisplay LIKE '%" + word + L"%'";
        }
        if (group.empty()) continue;
        if (!groups.empty()) groups += L" OR ";
        groups += L"(" + group + L")";
    }
    return groups;
}

// "file:C:/Users/..." as a path; the index does not escape anything in it.
std::wstring PathOfUrl(std::wstring url) {
    if (url.rfind(L"file:", 0) == 0) url.erase(0, 5);
    if (url.rfind(L"///", 0) == 0) url.erase(0, 3);
    std::replace(url.begin(), url.end(), L'/', L'\\');
    return url;
}

}  // namespace

std::vector<std::wstring> IndexedFiles(const std::vector<std::wstring>& spellings, const std::wstring& home, const std::atomic<bool>& cancelled) {
    std::vector<std::wstring> paths;
    std::wstring names = Where(spellings);
    if (names.empty() || home.empty()) return paths;
    std::wstring scope = home;
    std::replace(scope.begin(), scope.end(), L'\\', L'/');
    for (size_t at = scope.find(L'\''); at != std::wstring::npos; at = scope.find(L'\'', at + 2)) scope.insert(at, 1, L'\'');
    CLSID connectionClass{};
    if (FAILED(CLSIDFromProgID(L"ADODB.Connection", &connectionClass))) return paths;
    Com<IDispatch> connection;
    if (FAILED(CoCreateInstance(connectionClass, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, connection.PutVoid()))) return paths;
    Text source(L"Provider=Search.CollatorDSO;Extended Properties='Application=Windows';");
    if (FAILED(Call(connection.Get(), L"Open", DISPATCH_METHOD, {source.value}, nullptr))) {
        Log("search", "index not opened");
        return paths;
    }
    Call(connection.Get(), L"CommandTimeout", DISPATCH_PROPERTYPUT, {Number(2)}, nullptr);
    // Not System.ItemPathDisplay: that one has the folders' translated names (C:\사용자\...), which are no paths.
    Text sql(L"SELECT TOP 30 System.ItemUrl FROM SYSTEMINDEX WHERE SCOPE='file:" + scope + L"' AND NOT SCOPE='file:" + scope + L"/AppData' AND (" + names +
             L") ORDER BY System.DateModified DESC");
    {
        Result records;
        if (!cancelled && SUCCEEDED(Call(connection.Get(), L"Execute", DISPATCH_METHOD, {sql.value}, &records.value)) && records.Object()) {
            while (!cancelled && paths.size() < 30) {
                Result end, fields, field, path;
                if (FAILED(Call(records.Object(), L"EOF", DISPATCH_PROPERTYGET, {}, &end.value)) || end.value.vt != VT_BOOL || end.value.boolVal) break;
                if (FAILED(Call(records.Object(), L"Fields", DISPATCH_PROPERTYGET, {}, &fields.value))) break;
                if (FAILED(Call(fields.Object(), L"Item", DISPATCH_PROPERTYGET, {Number(0)}, &field.value))) break;
                if (SUCCEEDED(Call(field.Object(), L"Value", DISPATCH_PROPERTYGET, {}, &path.value)) && path.value.vt == VT_BSTR && path.value.bstrVal)
                    paths.push_back(PathOfUrl(path.value.bstrVal));
                if (FAILED(Call(records.Object(), L"MoveNext", DISPATCH_METHOD, {}, nullptr))) break;
            }
            Call(records.Object(), L"Close", DISPATCH_METHOD, {}, nullptr);
        } else if (!cancelled) {
            Log("search", "index query refused");
        }
    }
    Call(connection.Get(), L"Close", DISPATCH_METHOD, {}, nullptr);
    return paths;
}

}  // namespace otb
