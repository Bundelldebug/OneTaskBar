#pragma once
#include <windows.h>
#include <wincodec.h>

#include <memory>
#include <string>
#include <vector>

#include "core/Com.h"
#include "system/LiveNotification.h"

namespace otb {

// Windows notifications (C# NotificationService, Windows.UI.Notifications.Management.UserNotificationListener by
// hand-declared ABI): whether this process may read them (it needs the app's package identity and the user's consent),
// the toast notifications in Windows' history with their app, logo, title and body, and removing them. Changes come as
// listener events; the snapshot is read on a system thread and posted to the owner as kNotificationMessage (wParam 0).
// wParam 1 asks the owner to call Refresh on its own thread (the listener is bound to the thread that created it).
class NotificationFeed {
public:
    static constexpr UINT kNotificationMessage = WM_APP + 79;

    struct Item {
        UINT32 id = 0;
        std::wstring app, appId, title, body;
        INT64 created = 0;                  // FILETIME (UTC)
        LiveNotification live;
        Com<IWICBitmapSource> liveLogo;
        Com<IWICBitmapSource> logo;         // the app's logo from Windows, null without one
        Com<IWICBitmapSource> picture;      // the notification's own image, shown instead of the logo
        Com<IWICBitmapSource> artwork;      // uncropped hero/inline artwork for a rich Buds connection card
        // What stands for this notification: its own picture, else the app's logo.
        const Com<IWICBitmapSource>& Face() const { return picture ? picture : logo; }
    };
    enum class Access { Unavailable, Unspecified, Allowed, Denied };  // Unavailable: no package identity
    struct State {
        Access access = Access::Unavailable;
        std::vector<Item> items;  // newest first
        unsigned version = 0;
    };

    explicit NotificationFeed(HWND target);
    ~NotificationFeed();
    State Read() const;
    void Refresh();
    // Shows Windows' consent prompt (C# "Windows 알림 연결").
    void RequestAccess();
    void Remove(UINT32 id);
    void Clear();

    struct Shared;

private:
    std::shared_ptr<Shared> shared;
};

}  // namespace otb
