#include "ui/FileDrop.h"

#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <atomic>
#include <map>

#include "core/Com.h"
#include "core/Log.h"
#include "core/RustFeatures.h"

namespace otb::file_drop {
namespace {

bool OleReady() {
    static int ready = -1;
    if (ready < 0) {
        const HRESULT hr = OleInitialize(nullptr);
        ready = SUCCEEDED(hr) ? 1 : 0;
        if (!ready) Log("drop", "OLE not available");
    }
    return ready == 1;
}

std::vector<std::wstring> Paths(IDataObject* data) {
    std::vector<std::wstring> paths;
    if (!data) return paths;
    FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium))) return paths;
    if (auto* drop = static_cast<HDROP>(GlobalLock(medium.hGlobal))) {
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count && i < 64; ++i) {
            const UINT length = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(length + 1, L'\0');
            DragQueryFileW(drop, i, path.data(), length + 1);
            path.resize(length);
            if (!path.empty()) paths.push_back(path);
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return paths;
}

class Target : public IDropTarget {
public:
    Target(std::function<void(const std::vector<std::wstring>&)> dropped, std::function<void(bool)> hovering, std::function<bool(POINT)> over)
        : dropped(std::move(dropped)), hovering(std::move(hovering)), over(std::move(over)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --references;
        if (!left) delete this;
        return left;
    }
    HWND owner = nullptr;
    Com<IDropTargetHelper> helper;
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL at, DWORD* effect) override {
        FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        files = data && data->QueryGetData(&format) == S_OK;
        *effect = Accepts(at) ? DROPEFFECT_LINK : DROPEFFECT_NONE;
        if (files && hovering) hovering(true);
        POINT point{at.x, at.y};
        if (files && SUCCEEDED(CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(helper.Put()))))
            helper->DragEnter(owner, data, &point, *effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL at, DWORD* effect) override {
        *effect = Accepts(at) ? DROPEFFECT_LINK : DROPEFFECT_NONE;
        POINT point{at.x, at.y};
        if (helper) helper->DragOver(&point, *effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        if (files && hovering) hovering(false);
        if (helper) helper->DragLeave();
        helper.Reset();
        files = false;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL at, DWORD* effect) override {
        const bool here = Accepts(at);
        if (files && hovering) hovering(false);
        const auto paths = here ? Paths(data) : std::vector<std::wstring>{};
        *effect = paths.empty() ? DROPEFFECT_NONE : DROPEFFECT_LINK;
        files = false;
        POINT point{at.x, at.y};
        if (helper) helper->Drop(data, &point, *effect);
        helper.Reset();
        if (!paths.empty() && dropped) dropped(paths);
        return S_OK;
    }

private:
    std::atomic<ULONG> references{1};
    std::function<void(const std::vector<std::wstring>&)> dropped;
    std::function<void(bool)> hovering;
    std::function<bool(POINT)> over;
    bool files = false;
    bool Accepts(POINTL at) const { return files && (!over || over(POINT{at.x, at.y})); }
};

class Source : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropSource) {
            *out = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --references;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape) return DRAGDROP_S_CANCEL;
        if (!(keys & (MK_LBUTTON | MK_RBUTTON))) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
    std::atomic<ULONG> references{1};
};

std::map<HWND, bool> registered;

}  // namespace

void Accept(HWND window, std::function<void(const std::vector<std::wstring>&)> dropped, std::function<void(bool)> hovering,
            std::function<bool(POINT)> over) {
    if (!window || !OleReady() || registered.count(window)) return;
    auto* target = new Target(std::move(dropped), std::move(hovering), std::move(over));
    target->owner = window;
    const HRESULT hr = RegisterDragDrop(window, target);
    target->Release();  // the registration holds it
    if (SUCCEEDED(hr)) registered[window] = true;
    else Log("drop", "RegisterDragDrop failed hr=" + std::to_string(hr));
}

bool CopyFiles(const std::vector<std::wstring>& paths) {
    const std::wstring all = rust::Joined(paths);
    return otb_copy_files(all.data(), all.size());
}

void Forget(HWND window) {
    if (!registered.erase(window)) return;
    RevokeDragDrop(window);
}

bool DragOut(const std::vector<std::wstring>& paths, bool& moved) {
    moved = false;
    if (paths.empty() || !OleReady()) return false;
    std::vector<PIDLIST_ABSOLUTE> lists;
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE list = nullptr;
        if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &list, 0, nullptr)) && list) lists.push_back(list);
    }
    bool dropped = false;
    if (!lists.empty()) {
        Com<IShellItemArray> items;
        Com<IDataObject> data;
        if (SUCCEEDED(SHCreateShellItemArrayFromIDLists(UINT(lists.size()), const_cast<PCIDLIST_ABSOLUTE_ARRAY>(lists.data()), items.Put())) && items &&
            SUCCEEDED(items->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(data.Put()))) && data) {
            Com<IDragSourceHelper> image;
            if (SUCCEEDED(CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(image.Put())))) {
                Com<IShellItemImageFactory> factory;
                HBITMAP thumbnail = nullptr;
                if (SUCCEEDED(SHCreateItemFromIDList(lists.front(), IID_PPV_ARGS(factory.Put()))) &&
                    SUCCEEDED(factory->GetImage(SIZE{88, 88}, SIIGBF_RESIZETOFIT, &thumbnail)) && thumbnail) {
                    BITMAP dimensions{};
                    GetObjectW(thumbnail, sizeof(dimensions), &dimensions);
                    SHDRAGIMAGE preview{{dimensions.bmWidth, dimensions.bmHeight}, {4, 4}, thumbnail, CLR_NONE};
                    if (FAILED(image->InitializeFromBitmap(&preview, data.Get()))) {
                        DeleteObject(thumbnail);
                        thumbnail = nullptr;
                    }
                }
                SHFILEINFOW info{};
                if (!thumbnail && SHGetFileInfoW(paths.front().c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON)) {
                    SHDRAGIMAGE preview{};
                    preview.sizeDragImage = {40, 40};
                    preview.ptOffset = {4, 4};
                    preview.crColorKey = CLR_NONE;
                    BITMAPINFO bi{};
                    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), 40, -40, 1, 32, BI_RGB};
                    void* bits = nullptr;
                    HDC dc = CreateCompatibleDC(nullptr);
                    preview.hbmpDragImage = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
                    if (dc && preview.hbmpDragImage) {
                        auto old = SelectObject(dc, preview.hbmpDragImage);
                        DrawIconEx(dc, 4, 4, info.hIcon, 32, 32, 0, nullptr, DI_NORMAL);
                        SelectObject(dc, old);
                        if (FAILED(image->InitializeFromBitmap(&preview, data.Get()))) DeleteObject(preview.hbmpDragImage);
                    }
                    if (dc) DeleteDC(dc);
                    DestroyIcon(info.hIcon);
                }
            }
            auto* source = new Source();
            DWORD effect = DROPEFFECT_NONE;
            const HRESULT hr = DoDragDrop(data.Get(), source, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
            source->Release();
            dropped = hr == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE;
            moved = dropped && (effect & DROPEFFECT_MOVE);
        }
    }
    for (auto list : lists) CoTaskMemFree(list);
    return dropped;
}

}  // namespace otb::file_drop
