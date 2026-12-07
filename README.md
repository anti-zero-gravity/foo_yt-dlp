# yt-dlp Audio Bridge (`foo_yt-dlp`)

**yt-dlp Audio Bridge - foobar2000 component (x64 & x86)**

[日本語ガイド (spec_ja.md)](spec_ja.md)

Direct `yt-dlp` YouTube integration, FFmpeg media audio decoder (`.ts`, `.m2ts`, `.avi`, `.flv`, `.mov`, etc.), and a zero-device-occupation 24-bit PCM WAV (`pcm_s24le`) + `playsound.exe` (`sndPlaySoundA`) output bridge for **foobar2000 v2.0+**.

---

## Features / 主な機能

- **Direct YouTube Integration via `yt-dlp` (nightly auto-managed)**
  - Automatically downloads and updates `yt-dlp.exe` (nightly) into `<profile>\foo_yt-dlp\tools\yt-dlp.exe`.
  - Add YouTube video or playlist URLs via:
    1. **Drag & Drop** from your web browser
    2. **`File > Add location...`** (`Ctrl+U`)
    3. **`Add YouTube URL from Clipboard`** (`File` menu / Playlist right-click menu / Keyboard Shortcut) — inserts immediately before the selected track (or at the end if nothing is selected).
  - **20-second Early-Play**: Starts playback in ~2–3 seconds via `yt-dlp -o - | ffmpeg -t 20.000` while downloading the full audio in the background, then hands off seamlessly at `20s - Flying Overlap` (default `210 ms`) without terminating the first process.
  - **Seamless Local Track Upgrade**: Once the full `.webm`/`.m4a` finishes downloading, foobar2000's `Now Playing` upgrades seamlessly to the real local file without interrupting audio — enabling native **Waveform Minibar (mod)** scanning and **Enhanced Spectrum Analyzer** visualization.
  - **Smart Playlist Context Menu (`yt-dlp ▶`)**:
    - `Open URL in Browser` (uses configured browser or Windows default browser)
    - `Auto-play on Add` (toggle)
    - `Save to Above Track's Folder` (toggle; falls back safely to WebM Cache if unavailable)
    - `Remove & Send to Recycle Bin` / `Remove & Delete Permanently` (multi-file support)
- **24-bit PCM WAV + `playsound.exe` Output Bridge**
  - Never opens WASAPI/DirectSound devices from foobar2000.
  - Renders 24-bit PCM WAV (`image.wav`), auto-syncs `HKCU\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`, and plays via bundled 32-bit `playsound.exe` (`sndPlaySoundA`).
  - Supports both **FFmpeg Direct** mode and **foobar2000 Decoder + Active DSP Chain (EQ / VST3)** mode.
  - Intuitive **CPU Core (`&h=mask`)** setting: `0` = All CPU Cores, `1..N` = 1-based Core number, `&h...` / `0x...` = hex bitmask (verified against actual system cores).
- **FFmpeg Media Audio Decoder**
  - Play audio directly from `.ts`, `.m2ts`, `.mts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.mov`, `.rmvb`, etc., with accurate duration, seek, Waveform Minibar, and DSP support.
  - Includes one-click **`Auto / Install`** in Preferences to download only `ffmpeg.exe` into `<profile>\foo_yt-dlp\tools\ffmpeg.exe`.

---

## Installation / 導入方法

1. Download **`foo_yt-dlp.fb2k-component`** from the [Releases](https://github.com/anti-zero-gravity/foo_yt-dlp/releases) page.
2. Double-click `foo_yt-dlp.fb2k-component` (or go to `Preferences > Components > Install...`) and restart foobar2000.
   - Both **x64** and **x86** builds plus the bundled 32-bit `playsound.exe` are packaged inside.
3. *(Optional)* Select **`yt-dlp Audio Bridge (playsound.exe)`** in `Preferences > Playback > Output`.
4. Configure `WAV Output Directory` (SSD or RAM disk recommended for long tracks) and `ffmpeg.exe` in **`Preferences > Tools > yt-dlp Audio Bridge`**.

> **Note**: Do not run alongside `foo_youtube` (both components handle YouTube URLs and will conflict).
>
> **Tip**: You can assign a keyboard shortcut (e.g. `Ctrl+Shift+V`) via `Preferences > Keyboard Shortcuts > Add new > [main] > File > Add YouTube URL from Clipboard`.

---

## Building from Source

### Requirements
- Visual Studio 2022 (MSVC C++20, x64 & x86 toolsets)
- Windows 10/11 SDK
- Official **foobar2000 SDK** and **WTL** headers extracted under `sdk/`

### Build & Test
```powershell
# Build x64 & x86 DLLs and package dist/foo_yt-dlp.fb2k-component
pwsh -NoProfile -File .\build_plugin.ps1

# Run x64 & x86 unit/integration tests
pwsh -NoProfile -File .\run_tests.ps1
```

---

## License

[MIT License](LICENSE)
