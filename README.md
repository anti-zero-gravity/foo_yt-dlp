[English](README.md) | [日本語](README.ja.md)

---

# yt-dlp Audio Bridge (`foo_yt-dlp`)

[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-F16061?style=flat-square&logo=ko-fi&logoColor=white)](https://ko-fi.com/antizerogravity)

**yt-dlp Audio Bridge (`foo_yt-dlp`)** is a **foobar2000 (v2.0+)** component (x64 & x86) that lets you paste YouTube video or playlist URLs straight into foobar2000, automatically save high-quality audio files (WebM / M4A, etc.) locally, and play, seek, visualize, and organize them just like regular local music tracks.

`yt-dlp` itself is automatically downloaded and kept up to date behind the scenes — no manual setup required. In addition, with one-click auto-installed `ffmpeg.exe` from Preferences, you can also directly play audio from video and other media formats supported by FFmpeg that foobar2000 does not natively open.

---

## Key Features

- **Paste YouTube URLs to Auto-Save & Play**:
  - Works with both individual video URLs and full playlist URLs.
  - Once downloaded, playlist items automatically switch to the local audio files so they play instantly offline from then on.
  - Re-adding an already cached video URL reuses the existing local file without re-downloading.
- **Automatic `yt-dlp` (nightly) Management**:
  - Automatically downloads `yt-dlp.exe` on first launch and updates to the latest nightly build on startup.
- **3 Ways to Add URLs + Insert Before Selected Track**:
  - Supports **Drag & Drop** from your browser, **`File > Add location...`** (`Ctrl+U`), and one-click **Clipboard addition** (`File > Add YouTube URL from Clipboard` / right-click).
  - By assigning `[main] > File > Add YouTube URL from Clipboard` in foobar2000's `Preferences > Keyboard Shortcuts`, you can paste URLs directly with `Ctrl+V` (works even on an empty playlist).
  - When a track is selected in your playlist, new URLs are inserted immediately **before** it (select the top track to insert at the very top).
- **Clear Real-Time Progress**:
  - Displays live progress directly in the playlist: `[QUERYING]` → `[QUEUE]` → `[WAIT]` → `[ETA mm:ss NN%]`, then switches cleanly to the track title upon completion.
- **Automatic Tag Embedding & Organized Filenames**:
  - Automatically embeds title, uploader (Artist / Album), upload date, and source URL tags (when `ffmpeg.exe` is present).
  - Filenames include download timestamp, video ID, uploader, title, duration, and audio format info for effortless folder browsing.
- **Waveform Minibar & Spectrum Analyzer Ready**:
  - Because tracks seamlessly switch to the real local audio file on completion, **Waveform Minibar (mod)** waveforms and **Enhanced Spectrum Analyzer** work just like any local file.
- **Clean Right-Click Menu (`yt-dlp ▶`)**:
  - Keeps the root context menu compact with only 2 rows: **`Add YouTube URL from Clipboard`** and **`yt-dlp ▶`**.
  - **`Open URL in Browser`**: Opens the track's source YouTube URL in your configured browser (or Windows default browser).
  - **`Auto-play on Add`**: Toggle automatic playback when adding URLs.
  - **`Save to Above Track's Folder`**: Toggle saving downloaded audio into the same folder as the track directly above the insertion point (great for genre/album folders; falls back safely to WebM Cache if unavailable).
  - **`Remove & Send to Recycle Bin`** / **`Remove & Delete Permanently`**: Remove selected tracks (multi-select supported) from the playlist and recycle or permanently delete their local files.
- **Video & Media Audio Playback (with `ffmpeg.exe`)**:
  - Click **`Auto / Install`** in Preferences to automatically install `ffmpeg.exe`, enabling direct playback, seeking, and waveform display for video and media formats supported by FFmpeg that foobar2000 does not natively open.

---

## Installation

1. Download **`foo_yt-dlp.fb2k-component`** from [Releases](https://github.com/anti-zero-gravity/foo_yt-dlp/releases) (includes both x64 & x86 builds).
2. Double-click `foo_yt-dlp.fb2k-component` (or go to `Preferences > Components > Install...`) and restart foobar2000.
3. Ready to use! Copy a YouTube URL and drag & drop it into a playlist, or use `File > Add YouTube URL from Clipboard` (or playlist right-click).

> **Note**: Do not run alongside `foo_youtube` — both components handle YouTube URLs and will conflict.

---

## Preferences (`Preferences > Tools > yt-dlp Audio Bridge`)

Everything works out of the box with default settings. Adjust only if you want to customize folders or tools:

| Setting | Default | Description |
|---|---|---|
| **WebM Cache** | *(blank)* | Folder where downloaded YouTube audio files are saved (defaults to `<profile>\foo_yt-dlp\youtube_cache`). Any folder can be set. |
| **Browser** | *(blank)* | Browser executable used by `Open URL in Browser` (blank = Windows default browser). |
| **ffmpeg.exe Path** | *(blank)* | Auto-detected. If not installed, click **`Auto / Install`** to download only `ffmpeg.exe` (~200MB+). Used for tag embedding, video file playback, and early-play. |
| **Auto-play on Add** *(menu)* | ON | Automatically starts playback when adding a YouTube URL. |
| **Save to Above Track's Folder** *(menu)* | OFF | Saves downloaded audio into the folder of the track directly above (falls back to `WebM Cache` if unavailable). |

---

The following is an extremely roundabout playback feature for audiophiles / enthusiasts. Regular users can safely skip this section.

<details>
<summary><b>playsound.exe Output Bridge</b></summary>

Includes a dedicated output device **`yt-dlp Audio Bridge (playsound.exe)`** specialized for CPU scheduling isolation without using foobar2000's own audio output. Where normal playback uses ASIO / WASAPI Exclusive, this intentionally outputs through WASAPI Shared mode. If you only have an ASIO audio device, you can route it via Voicemeeter or similar virtual routing.

### Architecture
- Pre-renders tracks to 24-bit PCM WAV (`pcm_s24le` / `image.wav`) and plays them in an isolated 32-bit `playsound.exe` process via Windows sound alias `Notification.Looping.Call10`.
- foobar2000 advances its seekbar/waveform cursor on a virtual clock without ever touching an audio device.
- For the philosophy and extensive documentation behind this approach, see:
  - [AudioThreadIsolator (ATI)](https://github.com/anti-zero-gravity/AudioThreadIsolator)
  - [MsiAffinityUtility-v9](https://github.com/anti-zero-gravity/MsiAffinityUtility-v9)

### Seeking & YouTube 20s Early-Play Behavior
- Because `playsound.exe` has no native seek function, seeking re-renders a WAV starting from the target offset (e.g. from Opus) and plays it from the start.
- For uncached YouTube videos, only the first 20 seconds are piped out immediately for fast playback start; once finished, the remaining WAV (from 20s onward) is played to continue.
- Because switching has a small processing lag, **`Flying Overlap (ms)`** (default `210 ms`) is provided: increase it if you hear a gap at the 20s mark, or decrease it if you hear overlap. (By design, it cannot be 100% seamless.)

### Related Settings (`Preferences > Tools > yt-dlp Audio Bridge`)
- **Output Device**: Select `yt-dlp Audio Bridge (playsound.exe)` under `Preferences > Playback > Output`.
- **WAV Output Directory (`image.wav`)**: Temporary WAV path (default `<profile>\foo_yt-dlp`). **SSD or RAM disk recommended** to minimize write/seek delay on long tracks (25 min @ 48kHz/24-bit ≈ 432 MB).
- **Windows Sound Alias Registry (`Sync Registry`)**: Syncs `Notification.Looping.Call10\.Current` to `image.wav`. Click the button after choosing your temporary WAV folder.
- **playsound.exe Path**: Leave blank to use the bundled 32-bit `playsound.exe`. If you believe the executable's disk location affects sound quality, move it and specify its path here.
- **CPU Core (`&h=mask`)**: Affinity pinning for `playsound.exe`:
  - `0` *(default)*: **All CPU Cores**
  - `1..N`: 1-based single core number (e.g. `1` = Core #1, `2` = Core #2)
  - `&h...` / `0x...`: Hex bitmask (e.g. `&hB` = Cores #1, #2, #4)
- **WAV Render Mode**:
  - `FFmpeg Direct` *(default, fastest)*
  - `foobar2000 Decoder + Active DSP Chain (EQ etc.)` *(renders post-DSP 24-bit WAV)*
  - *Note: When using any output device other than `playsound.exe`, no WAV rendering occurs and foobar2000 uses its standard playback pipeline.*

</details>

---

## License

[MIT License](LICENSE)
