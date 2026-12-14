use serde::Serialize;
use windows::{
    UI::Notifications::{
        Management::{
            UserNotificationListener as Listener, UserNotificationListenerAccessStatus as Access,
        },
        NotificationKinds, UserNotification,
    },
    core::HSTRING,
};

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Notice {
    pub id: u32,
    app: String,
    title: String,
    body: String,
    pub time: i64,
}

fn parse(n: UserNotification) -> windows::core::Result<Notice> {
    let id = n.Id()?;
    let time = (n.CreationTime()?.UniversalTime / 10000) - 11644473600000;
    let app = n.AppInfo()?.DisplayInfo()?.DisplayName()?.to_string_lossy();
    let binding = n
        .Notification()?
        .Visual()?
        .GetBinding(&HSTRING::from("ToastGeneric"))?;
    let elements = binding.GetTextElements()?;
    let mut lines = elements.into_iter().take(5).filter_map(|text| {
        text.Text()
            .ok()
            .map(|s| s.to_string_lossy().chars().take(500).collect::<String>())
    });
    let title = lines.next().unwrap_or_default();
    let body = lines.collect::<Vec<_>>().join("\n");
    Ok(Notice {
        id,
        time,
        app,
        title,
        body,
    })
}

pub fn list() -> Result<Vec<Notice>, &'static str> {
    let listener = Listener::Current().map_err(|_| "package")?;
    match listener.GetAccessStatus() {
        Ok(Access::Allowed) => {}
        Ok(Access::Denied) => return Err("denied"),
        _ => return Err("off"),
    }
    let all = listener
        .GetNotificationsAsync(NotificationKinds::Toast)
        .and_then(|op| op.get())
        .map_err(|_| "unavailable")?;
    let mut items: Vec<_> = all.into_iter().filter_map(|n| parse(n).ok()).collect();
    items.sort_by_key(|n| std::cmp::Reverse(n.time));
    items.truncate(80);
    Ok(items)
}

pub fn dismiss(id: u32, time: i64) -> bool {
    let Ok(listener) = Listener::Current() else {
        return false;
    };
    let Ok(n) = listener.GetNotification(id) else {
        return false;
    };
    if !n
        .CreationTime()
        .is_ok_and(|date| date.UniversalTime / 10000 - 11644473600000 == time)
    {
        return false;
    }
    listener.RemoveNotification(id).is_ok()
}
