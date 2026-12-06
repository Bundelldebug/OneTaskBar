# Prism Override in One TaskBar

One TaskBar shows Prism's Override as a live activity. Prism does all of the work: it finds the owner's other devices,
keeps the encryption keys and hands playback over. One TaskBar only **reads one state file** that the Prism PC app writes
and **starts Prism with a command line** when the card is pressed. Its only network use is downloading a cover from
`peers[].art` when Prism gives no local `artFile`; it never reads the passkey or handles account ids.

Reader: `native/src/custom/PrismOverride.cpp`. Setting: `LivePrismOverride` (Live Activities page, on by default; nothing
shows while there is no fresh file).

## State file (Prism writes, One TaskBar reads)

Path: `%LOCALAPPDATA%\Prism\override-state.json` (the real LocalAppData of the user; Prism PC is unpackaged).

Write it whole and atomically: write `override-state.json.tmp` in the same folder, then
`File.Replace` / `MoveFileEx(MOVEFILE_REPLACE_EXISTING)`. UTF-8, no BOM required.

Rewrite it **at least every 5 seconds** while Prism runs (and immediately when a peer appears, goes, starts or stops
playing). One TaskBar treats a file older than **15 seconds** as Prism being closed. Delete it, or stop rewriting it, when
Override is turned off or Prism exits.

```json
{
  "schema": 1,
  "updatedMs": 1765000000000,
  "program": "C:\\Users\\...\\AppData\\Local\\Programs\\Prism\\Prism.exe",
  "self": { "id": "pc-0123abcd...", "name": "Galaxy Book6 Pro" },
  "peers": [
    {
      "id": "android-...",
      "name": "Galaxy S26 Ultra",
      "platform": "android",
      "formFactor": "phone",
      "online": true,
      "playing": true,
      "source": "spotify",
      "title": "Song title",
      "artist": "Artist",
      "art": "https://i.scdn.co/image/...",
      "positionMs": 61000,
      "durationMs": 214000
    }
  ]
}
```

| Field | Required | Meaning |
| --- | --- | --- |
| `schema` | yes | `1`. A different number is ignored (bump it only for an incompatible change). |
| `updatedMs` | yes | Unix time in milliseconds when the file was written. |
| `program` | no | Full path of the running `Prism.exe`; used for the card's icon and the command line. Without it One TaskBar tries `%LOCALAPPDATA%\Programs\Prism\Prism.exe`. |
| `self.id` | no | This PC's own Override id; a peer with the same id is skipped. |
| `peers[].id` | yes | The peer's Override device id, passed back in the command line. |
| `peers[].name` | yes | Device name shown as the card title. |
| `peers[].online` | no | `false` hides the peer (offline peers kept for 30 days must be written with `false`). Default `true`. |
| `peers[].playing` | yes | Only playing peers are shown. |
| `peers[].title`, `artist` | no | Shown as "title · artist" under the device name. |
| `peers[].artFile` | no | Full path of a local copy of the cover (JPEG/PNG/WebP) Prism already has; preferred, no download needed. |
| `peers[].art` | no | https cover URL on a music image server (`*.scdn.co`, `*.spotifycdn.com`, `*.ytimg.com`, `*.ggpht.com`, `*.googleusercontent.com`, `*.mzstatic.com`); One TaskBar downloads it once when there is no `artFile`. The round chip turns this cover like a record. |
| `platform`, `formFactor`, `source`, `positionMs`, `durationMs` | no | Read by later versions (device icon, progress); write them now if available. |

At most two playing peers are shown, in file order (put the most recent first).

## Commands (One TaskBar starts Prism)

| Command line | When | Expected in Prism |
| --- | --- | --- |
| `Prism.exe --override-pull "<peer id>"` | the card is pressed | Take that peer's playback over to this PC (the existing pull / CD-pill pull path), then show the player. |
| `Prism.exe --override-open` | the card has no peer id | Bring Prism to the front. |

Prism should be single-instance: a second start forwards its arguments to the running instance and exits. A Prism that
does not know these switches just opens, which is harmless.

## Not part of this contract

The encrypted LAN discovery, BLE wake, passkey and the TCP hand-over stay inside Prism. One TaskBar sends nothing over
the network.
