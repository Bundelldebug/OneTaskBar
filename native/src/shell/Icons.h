#pragma once
#include <string>
#include <utility>
#include <vector>

#include "gfx/Graphics.h"
#include "shell/IconLoader.h"

namespace otb {

// App icons as Direct2D bitmaps, from the shell's own image factory (the same icon Explorer and Start show), cached
// per source and size. A source is "shell:AppsFolder\<AppUserModelID>" or a file path. Bitmaps belong to the shared
// Direct2D device, so any surface's context can draw them.
// Themed entries also include the case-insensitive app identity; missing icons retry after five seconds on a later
// request. Plain artwork stays separate from themed entries.
// C# AppIcons.Normalize: at most 256 px, the transparent padding around the artwork removed (2.5 % kept). The same
// bitmap comes back when there is nothing to cut.
Com<IWICBitmap> TrimIconPadding(Com<IWICBitmap> source);

struct StartTile;
class Icons {
public:
    static ID2D1Bitmap* Tile(ID2D1DeviceContext* context, const StartTile& tile, int pixels, HWND notify);
    static ID2D1Bitmap* Stock(ID2D1DeviceContext* context, bool document = false);
    static constexpr UINT kReady = WM_APP + 225;
    // A panel supplies its HWND for nonblocking loads. kReady requests a new draw.
    // `identity` is the C# AppIconTheme.Identity of the app (AppID, else target, else executable); empty means the source's.
    static ID2D1Bitmap* Get(ID2D1DeviceContext* context, const std::wstring& source, int pixels, const std::wstring& identity = L"",
                            bool themed = true, HWND notify = nullptr);
    // A file's shell thumbnail (pictures, video frames, document pages), for the launcher's recent items. Returns the
    // cached bitmap, or null while it loads on a worker thread (or when the file has no thumbnail); a finished load
    // posts kReady to the panel so the owner can redraw.
    static ID2D1Bitmap* Thumbnail(ID2D1DeviceContext* context, const std::wstring& path, int pixels, HWND notify);
    // Decodes these (source, pixel size) icons on a background thread so a later Get finds them ready.
    static void Prefetch(const std::vector<std::pair<std::wstring, int>>& wanted);
    static void Clear();
    // Called between draws, never while a presenter is using a borrowed bitmap.
    static void ReleaseIdle();
    // Evicts cached icons for a specific window (e.g., Electron/PWA dynamic WM_SETICON or HSHELL_REDRAW).
    static void InvalidateWindow(HWND window);
    // Evicts cached entries matching a source path/AppID.
    static void InvalidateSource(const std::wstring& source);
    // Resolves updated Electron/Squirrel `app-X.Y.Z\app.exe` paths to the newest sibling version when present.
    static std::wstring ResolveUpdatedPath(const std::wstring& path);
    // Lightweight periodic check: returns true if any cached file/package/window icon changed on disk or in-memory
    // and evicted stale entries so callers can repaint in real time. One change is told once, however long it takes until
    // the icon is drawn again.
    static bool RefreshStale();
    // Marks cached app icons stale (keeping old bitmaps until reloaded) and resets miss backoff so new/updated apps refresh immediately.
    static bool MarkAppIconsStale();
    // True when at least one missing icon is waiting for its retry deadline without an in-flight reload.
    static bool HasPendingRetry();
    // Registers/unregisters a shell icon & shortcut change watcher (SHChangeNotifyRegister) delivering `message` to `target`.
    static ULONG WatchShellChanges(HWND target, UINT message);
    static void UnwatchShellChanges(ULONG id);
    // The icon as the shell gives it (padding trimmed), without the theme, for the icon editor.
    static Com<IWICBitmap> Original(const std::wstring& source, int pixels);
    // Same as Original(), also returning the resolved backing file path and its disk timestamp/size for staleness checks.
    static icon_loader::DecodedIcon OriginalWithStamp(const std::wstring& source, int pixels);

private:
    static ID2D1Bitmap * FindCachedBitmap(const std::wstring& source, auto& cacheKey, auto& cache, auto& bitmap,
                                          const icon_loader::DecodedIcon* decoded = nullptr);
};

}  // namespace otb
