#include "system/BudsWatcher.h"

#include <bluetoothapis.h>
#include <dbt.h>
#include <shellapi.h>

#include "core/Log.h"
#include "system/DeviceLevels.h"
#include "ui/BudsSymbol.h"

namespace otb {

namespace {

constexpr wchar_t kClass[] = L"OneTaskBarNativeBuds";
constexpr UINT_PTR kSettle = 1;
// GUID_BLUETOOTH_HCI_EVENT and BTH_HCI_EVENT_INFO (bthdef.h).
const GUID kHciEvent = {0xfc240062, 0x1541, 0x49be, {0xb4, 0x63, 0x84, 0xc4, 0xdc, 0xd7, 0xbf, 0x7f}};
struct HciEventInfo {
    ULONGLONG address;
    UCHAR connectionType;
    UCHAR connected;
};

// The paired devices that are connected now.
std::set<ULONGLONG> Connected() {
    std::set<ULONGLONG> result;
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnConnected = TRUE;
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    HBLUETOOTH_DEVICE_FIND find = BluetoothFindFirstDevice(&search, &device);
    if (!find) return result;
    do {
        if (device.fConnected) result.insert(device.Address.ullLong);
    } while (BluetoothFindNextDevice(find, &device));
    BluetoothFindDeviceClose(find);
    return result;
}

}  // namespace

BudsWatcher::BudsWatcher() {
    WNDCLASSW type{};
    type.lpfnWndProc = Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kClass;
    RegisterClassW(&type);
    // A hidden top-level window: device nodes changing (a radio coming back) is only broadcast to those.
    window = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    quiet = std::make_unique<DoNotDisturb>(window);
    quiet->Refresh();
    Register();
}

BudsWatcher::~BudsWatcher() {
    Unregister();
    quiet.reset();
    if (window) DestroyWindow(window);
}

void BudsWatcher::Register() {
    Unregister();
    up = Connected();
    BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
    if (!find) {
        radio = nullptr;
        return;
    }
    BluetoothFindRadioClose(find);
    DEV_BROADCAST_HANDLE filter{};
    filter.dbch_size = sizeof(filter);
    filter.dbch_devicetype = DBT_DEVTYP_HANDLE;
    filter.dbch_handle = radio;
    filter.dbch_eventguid = kHciEvent;
    notification = RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    Log("buds", notification ? "watching Bluetooth connections" : "the radio gave no connection events");
}

void BudsWatcher::Unregister() {
    if (notification) UnregisterDeviceNotification(notification);
    notification = nullptr;
    if (radio) CloseHandle(radio);
    radio = nullptr;
}

void BudsWatcher::Event(ULONGLONG address, bool connects) {
    if (!connects) {
        up.erase(address);
        if (pending == address) pending = 0;
        return;
    }
    if (!up.insert(address).second) return;
    pending = address;
    quiet->Refresh();
    SetTimer(window, kSettle, 400, nullptr);
}

void BudsWatcher::Report() {
    ULONGLONG address = pending;
    pending = 0;
    if (!address || !connected) return;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    device.Address.ullLong = address;
    if (BluetoothGetDeviceInfo(nullptr, &device) != ERROR_SUCCESS || !(device.fAuthenticated || device.fRemembered) || !device.fConnected) return;
    std::wstring name = device.szName;
    if (!IsBudsName(name)) return;
    DoNotDisturb::State state = quiet->Read();
    QUERY_USER_NOTIFICATION_STATE presence = QUNS_NOT_PRESENT;
    if (!state.available || state.enabled || FAILED(SHQueryUserNotificationState(&presence)) || presence != QUNS_ACCEPTS_NOTIFICATIONS) return;
    int battery = DeviceBattery(name);
    Log("buds", "connected");
    connected(name, battery >= 0 ? L"연결됨 · 배터리 " + std::to_wstring(battery) + L"%" : L"연결됨");
}

LRESULT CALLBACK BudsWatcher::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<BudsWatcher*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == WM_TIMER && w == kSettle) {
        KillTimer(window, kSettle);
        self->Report();
        return 0;
    }
    if (self && message == WM_DEVICECHANGE) {
        if (w == DBT_CUSTOMEVENT && l) {
            auto* header = reinterpret_cast<DEV_BROADCAST_HANDLE*>(l);
            if (header->dbch_devicetype == DBT_DEVTYP_HANDLE && IsEqualGUID(header->dbch_eventguid, kHciEvent)) {
                auto* info = reinterpret_cast<const HciEventInfo*>(header->dbch_data);
                self->Event(info->address, info->connected != 0);
            }
        } else if (w == DBT_DEVNODES_CHANGED) {
            // A radio that went away or came back: only re-register when there is none or it no longer answers.
            BLUETOOTH_RADIO_INFO info{sizeof(info)};
            if (!self->radio || BluetoothGetRadioInfo(self->radio, &info) != ERROR_SUCCESS) self->Register();
        } else if (w == DBT_DEVICEQUERYREMOVE || w == DBT_DEVICEREMOVECOMPLETE) {
            auto* header = reinterpret_cast<DEV_BROADCAST_HDR*>(l);
            if (header && header->dbch_devicetype == DBT_DEVTYP_HANDLE) self->Unregister();
        }
        return TRUE;
    }
    return DefWindowProcW(window, message, w, l);
}

}  // namespace otb
