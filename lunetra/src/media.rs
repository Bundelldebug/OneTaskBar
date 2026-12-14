use crate::live::Status;
use base64::{Engine, engine::general_purpose::STANDARD};
use std::{
    sync::Arc,
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};
use windows::{
    Media::Control::{
        GlobalSystemMediaTransportControlsSessionManager as Sessions,
        GlobalSystemMediaTransportControlsSessionMediaProperties as Metadata,
        GlobalSystemMediaTransportControlsSessionPlaybackStatus as Playback,
    },
    Storage::Streams::DataReader,
};

#[derive(Default)]
pub struct Artwork {
    key: String,
    image: Option<Arc<str>>,
    attempted: Option<Instant>,
}
fn image_type(bytes: &[u8]) -> Option<&'static str> {
    if bytes.starts_with(b"\x89PNG\r\n\x1a\n") {
        Some("png")
    } else if bytes.starts_with(&[255, 216, 255]) {
        Some("jpeg")
    } else if bytes.starts_with(b"RIFF") && bytes.get(8..12) == Some(b"WEBP") {
        Some("webp")
    } else {
        None
    }
}
fn cover(meta: &Metadata) -> Option<Arc<str>> {
    let stream = meta.Thumbnail().ok()?.OpenReadAsync().ok()?.get().ok()?;
    let size = stream.Size().ok()?;
    if !(1..=1_500_000).contains(&size) {
        return None;
    }
    let reader = DataReader::CreateDataReader(&stream.GetInputStreamAt(0).ok()?).ok()?;
    if reader.LoadAsync(size as u32).ok()?.get().ok()? != size as u32 {
        return None;
    }
    let mut bytes = vec![0; size as usize];
    reader.ReadBytes(&mut bytes).ok()?;
    let kind = image_type(&bytes)?;
    Some(Arc::from(format!(
        "data:image/{kind};base64,{}",
        STANDARD.encode(bytes)
    )))
}

fn position(start: i64, end: i64, current: i64, elapsed: i64, rate: f64) -> i64 {
    let offset = (elapsed.max(0) as f64 * rate) as i64;
    current
        .saturating_add(offset)
        .clamp(start, end.max(start))
        .saturating_sub(start)
        / 10_000
}
pub fn read(
    sessions: &Sessions,
    op: &str,
    level: u32,
    s: &mut Status,
    cache: &mut Artwork,
) -> windows::core::Result<()> {
    let session = sessions.GetCurrentSession()?;
    match op {
        "play" => {
            session.TryTogglePlayPauseAsync()?.get()?;
        }
        "prev" => {
            session.TrySkipPreviousAsync()?.get()?;
        }
        "next" => {
            session.TrySkipNextAsync()?.get()?;
        }
        "seek" => {
            let timeline = session.GetTimelineProperties()?;
            let start = timeline.StartTime()?.Duration;
            let end = timeline.EndTime()?.Duration;
            if end > start
                && session
                    .GetPlaybackInfo()?
                    .Controls()?
                    .IsPlaybackPositionEnabled()?
            {
                let target = start.saturating_add(i64::from(level) * 10_000).min(end);
                session.TryChangePlaybackPositionAsync(target)?.get()?;
            }
        }
        _ => {}
    }
    let info = session.GetPlaybackInfo()?;
    let meta = session.TryGetMediaPropertiesAsync()?.get()?;
    s.playing = info.PlaybackStatus()? == Playback::Playing;
    s.track = meta.Title()?.to_string_lossy();
    s.artist = meta.Artist().unwrap_or_default().to_string_lossy();
    let app = session
        .SourceAppUserModelId()
        .unwrap_or_default()
        .to_string_lossy();
    s.source = app
        .rsplit(['\\', '!'])
        .next()
        .unwrap_or("")
        .trim_end_matches(".exe")
        .to_string();
    let key = format!(
        "{app}\0{}\0{}\0{}",
        s.track,
        s.artist,
        meta.AlbumTitle().unwrap_or_default()
    );
    if cache.key != key
        || (cache.image.is_none()
            && cache
                .attempted
                .is_none_or(|t| t.elapsed() > Duration::from_secs(20)))
    {
        cache.key = key;
        cache.image = cover(&meta);
        cache.attempted = Some(Instant::now());
    }
    s.cover = cache.image.clone();
    if let Ok(controls) = info.Controls() {
        s.seekable = controls.IsPlaybackPositionEnabled().unwrap_or(false);
        s.can_prev = controls.IsPreviousEnabled().unwrap_or(false);
        s.can_next = controls.IsNextEnabled().unwrap_or(false);
    }
    if let Ok(t) = session.GetTimelineProperties() {
        let start = t.StartTime()?.Duration;
        let end = t.EndTime()?.Duration;
        s.duration = end.saturating_sub(start).max(0) / 10_000;
        let now = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default()
            .as_millis() as i64
            * 10_000
            + 116444736000000000;
        let last = t.LastUpdatedTime().map(|d| d.UniversalTime).unwrap_or(now);
        let age = if last > 0 && s.playing {
            now.saturating_sub(last)
        } else {
            0
        };
        s.rate = info
            .PlaybackRate()
            .and_then(|r| r.Value())
            .unwrap_or(1.)
            .clamp(0., 16.);
        s.position = position(start, end, t.Position()?.Duration, age, s.rate);
    }
    Ok(())
}

#[test]
fn bounds_media_time_and_rejects_active_content() {
    assert_eq!(position(10000, 110000, 20000, 20000, 1.5), 4);
    assert_eq!(position(10000, 110000, 20000, i64::MAX, 1.), 10);
    assert_eq!(position(50000, 0, 0, 0, 1.), 0);
    assert_eq!(image_type(b"<svg>"), None);
    assert_eq!(image_type(&[255, 216, 255]), Some("jpeg"));
}
