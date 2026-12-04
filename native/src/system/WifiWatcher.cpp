#include "system/WifiWatcher.h"

#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <wlanapi.h>

#include "core/Log.h"

namespace otb {

WifiWatcher::WifiWatcher(HWND target) : target(target) {
    DWORD version = 0;
    if (WlanOpenHandle(2, nullptr, &version, &client) != ERROR_SUCCESS) {
        client = nullptr;
        Log("wifi", "WLAN service unavailable");
        return;
    }
    // Connection (ACM) and signal (MSM) notices only.
    cached = ReadNow();
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    worker = std::thread([this] { Work(); });
    WlanRegisterNotification(client, WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM, TRUE,
                             reinterpret_cast<WLAN_NOTIFICATION_CALLBACK>(&WifiWatcher::Notify), this, nullptr, nullptr);
}

void WifiWatcher::Work() {
    while (!stopping) {
        WaitForSingleObject(wake, INFINITE);
        if (stopping) break;
        // Several notices in a row (a roam) are read once.
        Sleep(60);
        State state = ReadNow();
        {
            std::lock_guard<std::mutex> lock(gate);
            cached = state;
        }
        if (!stopping) PostMessageW(target, kWifiMessage, 0, 0);
    }
}

WifiWatcher::~WifiWatcher() {
    if (!client) return;
    WlanRegisterNotification(client, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
    stopping = true;
    if (wake) SetEvent(wake);
    if (worker.joinable()) worker.join();
    if (wake) CloseHandle(wake);
    WlanCloseHandle(client, nullptr);
}

void WINAPI WifiWatcher::Notify(void* data, void* context) {
    auto* notice = static_cast<WLAN_NOTIFICATION_DATA*>(data);
    auto* self = static_cast<WifiWatcher*>(context);
    if (!notice || !self) return;
    bool relevant = notice->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM
                        ? (notice->NotificationCode == wlan_notification_acm_connection_complete ||
                           notice->NotificationCode == wlan_notification_acm_disconnected ||
                           notice->NotificationCode == wlan_notification_acm_interface_arrival ||
                           notice->NotificationCode == wlan_notification_acm_interface_removal)
                        : (notice->NotificationCode == wlan_notification_msm_signal_quality_change ||
                           notice->NotificationCode == wlan_notification_msm_connected ||
                           notice->NotificationCode == wlan_notification_msm_disconnected);
    if (relevant && self->wake) SetEvent(self->wake);
}

WifiWatcher::State WifiWatcher::Read() const {
    State state;
    unsigned long long id = 0;
    {
        std::lock_guard<std::mutex> lock(gate);
        state = cached;
        id = luid;
    }
    if (state.connected && id) {
        MIB_IF_ROW2 row{};
        row.InterfaceLuid.Value = id;
        if (GetIfEntry2(&row) == NO_ERROR) {
            state.sent = (long long)row.OutOctets;
            state.received = (long long)row.InOctets;
        }
    }
    return state;
}

WifiWatcher::State WifiWatcher::ReadNow() const {
    State state;
    if (!client) return state;
    WLAN_INTERFACE_INFO_LIST* interfaces = nullptr;
    if (WlanEnumInterfaces(client, nullptr, &interfaces) != ERROR_SUCCESS || !interfaces) return state;
    if (interfaces->dwNumberOfItems > 0) {
        state.present = true;
        const auto& first = interfaces->InterfaceInfo[0];
        if (first.isState == wlan_interface_state_connected) {
            WLAN_CONNECTION_ATTRIBUTES* connection = nullptr;
            DWORD size = 0;
            if (WlanQueryInterface(client, &first.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &size,
                                   reinterpret_cast<void**>(&connection), nullptr) == ERROR_SUCCESS && connection) {
                state.connected = true;
                state.quality = int(connection->wlanAssociationAttributes.wlanSignalQuality);
                int phy = int(connection->wlanAssociationAttributes.dot11PhyType);
                state.generation = phy == 7 ? 4 : phy == 8 ? 5 : phy == 10 ? 6 : phy == 11 ? 7 : 0;
                NET_LUID luid{};
                if (ConvertInterfaceGuidToLuid(&first.InterfaceGuid, &luid) == NO_ERROR) {
                    {
                        std::lock_guard<std::mutex> lock(gate);
                        this->luid = luid.Value;
                    }
                    MIB_IF_ROW2 row{};
                    row.InterfaceLuid = luid;
                    if (GetIfEntry2(&row) == NO_ERROR) {
                        state.sent = (long long)row.OutOctets;
                        state.received = (long long)row.InOctets;
                    }
                }
                const auto& ssid = connection->wlanAssociationAttributes.dot11Ssid;
                state.network = Widen(std::string(reinterpret_cast<const char*>(ssid.ucSSID), ssid.uSSIDLength));
                WlanFreeMemory(connection);
            }
        }
    }
    WlanFreeMemory(interfaces);
    return state;
}

}  // namespace otb
