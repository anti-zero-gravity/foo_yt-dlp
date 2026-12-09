[English](README.md) | [日本語](README.ja.md)

---

# yt-dlp Audio Bridge (`foo_yt-dlp`)

[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-F16061?style=flat-square&logo=ko-fi&logoColor=white)](https://ko-fi.com/antizerogravity)

**yt-dlp Audio Bridge (`foo_yt-dlp`)** is a **foobar2000 (v2.0+)** component (x64 & x86) for playing audio-only streams from YouTube directly in foobar2000.

`yt-dlp.exe` is fetched and updated automatically on startup. With `ffmpeg.exe` installed via Preferences, it also decodes audio from video and media formats supported by FFmpeg that foobar2000 does not natively open.

## Features

- **Add YouTube & Other URLs (Single Video / Playlist)**:
  - Supports browser Drag & Drop, `File > Add location...` (`Ctrl+U`), and `File > Add YouTube URL from Clipboard` (can be bound to `Ctrl+V` in `Preferences > Keyboard Shortcuts`; inserts before the selected track).
- **Automatic `yt-dlp` (nightly) Management**:
  - Downloads `yt-dlp.exe` on first launch and runs automatic updates on startup.
- **Live Progress in Playlist**:
  - Shows status directly in the track title (`[QUERYING]` → `[QUEUE]` → `[WAIT]` → `[ETA mm:ss NN%]`).
- **Compact Context Menu (`yt-dlp ▶`)**:
  - Adds only 2 root entries (`Add YouTube URL from Clipboard` and `yt-dlp ▶`).
  - Submenu items: `Open URL in Browser`, `Auto-play on Add`, `Remove & Send to Recycle Bin`, `Remove & Delete Permanently` (multi-select supported), etc.
- **FFmpeg Media Audio Playback**:
  - Click `Auto / Install` in Preferences to fetch `ffmpeg.exe` (~200 MB+) and play audio from FFmpeg-supported video/media formats.

## Installation

1. Download **`foo_yt-dlp.fb2k-component`** from [Releases](https://github.com/anti-zero-gravity/foo_yt-dlp/releases) (x64 & x86).
2. Double-click the file (or use `Preferences > Components > Install...`) and restart foobar2000.

> **Note**: Do not run alongside `foo_youtube` (both components handle YouTube URLs and will conflict).

## Preferences (`Preferences > Tools > yt-dlp Audio Bridge`)

| Setting | Default | Description |
|---|---|---|
| **WebM Cache** | *(blank)* | Local cache directory (defaults to `<profile>\foo_yt-dlp\youtube_cache`). |
| **Browser** | *(blank)* | Browser executable for `Open URL in Browser` (blank = Windows default browser). |
| **ffmpeg.exe Path** | *(blank)* | Auto-detected; `Auto / Install` fetches only `ffmpeg.exe`. |
| **Auto-play on Add** *(menu)* | ON | Automatically starts playback when a URL is added. |

---

### Notes
- Because this component was originally built to play via the bundled external player (`playsound.exe`, automatically unpacked into the component folder on install) alongside [AudioThreadIsolator](https://github.com/anti-zero-gravity/AudioThreadIsolator) and [MsiAffinityUtility-v9](https://github.com/anti-zero-gravity/MsiAffinityUtility-v9), it caches audio locally for smooth playback and seeking, and includes an optional `yt-dlp Audio Bridge (playsound.exe)` output device (not required for standard foobar2000 output).
- Cached files are not deleted automatically. Please manage and remove unneeded cache files yourself (you can use `Remove & Send to Recycle Bin` or `Remove & Delete Permanently` from the `yt-dlp ▶` context menu).

## License
[MIT License](LICENSE)
