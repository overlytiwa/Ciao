# Ciao Now Playing feed, version 1

When the user checks **Share with Windows media controls and local wallpapers**,
Ciao publishes the current track to Windows media controls and to a read-only
consumer feed. The feed is a page-file-backed Windows memory mapping, available
only to the publishing Windows user in that desktop session. Sharing opens no
network listener, writes no snapshots to files, and accepts no commands. The
separate saved-covers option stores its encrypted local cache only if enabled.

## Reading the feed

Open the existing mapping named
`Local\Tiwa.Ciao.NowPlaying.v1.<current Windows user SID>` using
`OpenFileMappingW(FILE_MAP_READ, FALSE, name)` and map a 1,048,576-byte read-only
view with `MapViewOfFile`. Do not create the mapping from your reader. Obtain the
user SID from the account running your wallpaper. Poll approximately once a
second, unmap the view, and close its handle after each poll so the producer
can recreate it after a restart.

| Byte offset | Field |
| ---: | --- |
| 0 | Little-endian 32-bit revision. Odd revisions indicate a write in progress. |
| 4 | Little-endian 32-bit UTF-8 byte length, from 0 through 1,048,568. Zero means no track. |
| 8 | The indicated number of UTF-8 JSON bytes. No terminator is needed. |

Read an even revision, issue a memory barrier, copy the length and payload,
issue a second memory barrier, and reread the revision. Accept the snapshot
only if both revisions match and are even, the length is valid and the JSON
`version` is 1. Retry on the next poll if a write is in progress. Treat a missing
mapping, zero-length payload, or `observedAtUnixMs` older than 3 seconds as a
cleared track. Ciao refreshes the timestamp about once per second. The
freshness check also handles a crashed publisher while a consumer still holds
a mapped view.

## JSON fields

| Field | Meaning |
| --- | --- |
| `version` | Integer schema version, currently 1. |
| `source` | `airplay` or `bluetooth`. |
| `title`, `artist`, `album` | Source-supplied text. A missing artist or album is an empty string. |
| `playbackState` | `playing`, `paused`, or `unknown`. AirPlay streaming activity can establish playing, while the iPhone Bluetooth media service can also report a pause. |
| `positionSeconds`, `durationSeconds` | Numbers in seconds, or null when unavailable. |
| `observedAtUnixMs` | UTC Unix timestamp in milliseconds when Ciao created the snapshot. |
| `artworkPngBase64` | Base64-encoded PNG thumbnail, or null. |
| `artworkSource` | Optional. `airplay` means the sender matched the cover to the live track by RTP timestamp. `airplay-cache-metadata-match` means the user opted into local reuse and Ciao matched a previously received cover by title, artist, album, and duration. Consumers should label this as a saved metadata match. The field is absent when no cover is available. |

A consumer that already uses Windows System Media Transport Controls can
enumerate sessions with `GlobalSystemMediaTransportControlsSessionManager`,
read the Ciao session's metadata and timeline, and listen for session removal.
Ciao requests the desktop app identity `Tiwa.Ciao.NowPlaying`. Use the memory
mapping for a saved metadata match, since Windows media sessions do not carry
cover provenance, or when Windows does not enumerate the Ciao session. For a source picker, keep
Ciao separately selectable so publishing it does not replace a wallpaper's
existing local player selection.
