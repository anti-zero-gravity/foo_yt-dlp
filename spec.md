[English](spec.md) | [日本語](spec_ja.md)

# yt-dlp Audio Bridge (`foo_yt-dlp`) Specification

## 1. Overview & Architecture

### 1.1 Target Environment & Component Layout
- **Component Name**: `yt-dlp Audio Bridge` (DLL / package: `foo_yt-dlp.dll` / `foo_yt-dlp.fb2k-component`)
- **Target Version & Architecture**: **foobar2000 v2.0+** (dual `x64` / `x86` package; bundled external `playsound.exe` is a 32-bit binary)
- **Preferences Page**: `Preferences > Tools > yt-dlp Audio Bridge`
- **Optional Output Device**: `yt-dlp Audio Bridge (playsound.exe)` (not required when using standard foobar2000 output)
- **Data Folder**: `<foobar2000 profile>\foo_yt-dlp\`
  - `tools\` (`yt-dlp.exe` / `ffmpeg.exe`)
  - `youtube_cache\` (default local cache directory)
- **Portable Configuration**: No hardcoded paths; all paths are configurable in Preferences with one-click Windows Sound Alias registry sync (`Sync Registry`).

### 1.2 Isolated Playback (`playsound.exe`) & CPU Core Isolation
- When using the optional `playsound.exe` output device, instead of opening WASAPI / DirectSound inside fb2k, the component writes a **24-bit PCM WAV (`pcm_s24le`, `image.wav`) and triggers the legacy WinMM API (`sndPlaySoundA`) dating back to Windows 3.1 via the windowless isolated process `playsound.exe`**.
- Rather than calling `sndPlaySoundA` directly from inside the plugin, isolating playback into a separate executable allows affinity management tools such as Process Lasso to place foobar2000 and the playback process (`playsound.exe`) on separate CPU cores—which is why Preferences provides the `CPU Core` setting.
- This achieves a process-isolated architecture similar to how Chromium isolates its `AudioService` into a dedicated child process, while Windows Job Object integration (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`) ensures `playsound.exe` always exits together with foobar2000.
- For more granular setups, thread-level CPU isolation tools such as [AudioThreadIsolator](https://github.com/anti-zero-gravity/AudioThreadIsolator) can also be used alongside it; when doing so, assign foobar2000 itself to a CPU core other than the one dedicated to audio playback.
- On initial setup or whenever changing the WAV Output Directory, click **`Sync Registry`** in Preferences to write the output `image.wav` path to the Windows Sound Alias (`Notification.Looping.Call10\.Current`).

---

## 2. YouTube Integration & Local Cache Playback

> **Note**: Do not run alongside `foo_youtube` or other YouTube components, as YouTube URL handling will conflict.

`foo_yt-dlp.dll` passes the URL to `yt-dlp.exe` (nightly) and registers the cached audio (`bestaudio`; thumbnail-embedded `.opus` / `.m4a` formatted as `[<abr>kbps][<asr>k(<format_id>)].<ext>` when `ffmpeg.exe` is available) in the playlist. Because these cached files are not deleted automatically, please manage and remove them yourself as needed.

### 2.1 Automatic `yt-dlp.exe` (nightly) Management
- Uses `<foobar2000 profile>\foo_yt-dlp\tools\yt-dlp.exe` (no manual path configuration required).
- Automatically downloaded on first launch, and updated silently in the background (`CREATE_NO_WINDOW`) on startup via **`yt-dlp.exe -U --update-to nightly`**.

### 2.2 Preferences & Menu Options
1. **YouTube Cache Directory (`WebM Cache`)**: Directory for local cache files (defaults to `<profile>\foo_yt-dlp\youtube_cache` when blank; customizable).
2. **Auto-play on Add** (checkbox toggle, default **ON**): Available in `File` menu and playlist context submenu `yt-dlp ▶`. Automatically starts playback when a URL is added.
3. **Open URL in Browser**: First item in the `yt-dlp ▶` context submenu (root context menu stays compact at 2 rows: `Add YouTube URL from Clipboard` and `yt-dlp ▶`). Opens the selected track's source URL in the configured `Browser` executable (or Windows default browser if blank). Disabled when no URL is found.
4. **Remove & Delete Cache Files (Multi-Select, under separator in `yt-dlp ▶`)**:
   - **`Remove & Send to Recycle Bin`**: Removes selected tracks from the playlist and moves cache files to the Windows Recycle Bin (stops playback first if any selected track is playing).
   - **`Remove & Delete Permanently`**: Permanently deletes cache files and removes playlist entries after confirmation (stops playback first if playing).
5. **`ffmpeg.exe` Auto-Install**: Triggered via `Auto / Install` in Preferences or the missing-binary prompt. Shows a confirmation dialog centered on the parent window (displaying target folder and ~200 MB+ size), then extracts **only `tools\ffmpeg.exe`** from the official essentials ZIP.

### 2.3 Adding URLs, Playback & Progress Status
- **3 Ways to Add URLs**:
  1. Drag & Drop a URL from your browser into a playlist
  2. `File > Add location...` (`Ctrl+U`)
  3. `File > Add YouTube URL from Clipboard` (Recommended) or right-click `Add YouTube URL from Clipboard` (can be bound to `Ctrl+V` in `Preferences > Keyboard Shortcuts`)
  - When a track is selected in the playlist, new URLs are inserted **immediately before the selected track** (at the top if the first track is selected), or at the end if nothing is selected.
- **Single Videos vs. Playlists**:
  - Video page URLs (containing `watch?v=...`) add **only that single track**, even if the URL also includes a playlist parameter.
  - Dedicated playlist URLs (`/playlist?list=...`) expand all videos into the playlist (and start playing the first track automatically if `Auto-play on Add` is ON).
- **Progress Indicators in the Playlist**:
  - Adding a URL immediately shows `[QUERYING] Saving query...`, and the prefix before the track title updates as processing progresses:
    - `[QUERYING]`: Checking the URL / expanding a playlist
    - `[QUEUE]`: Waiting in the background queue
    - `[WAIT]` / `[WAIT5]`–`[WAIT1]`: Parsing info or waiting on a rate-limit countdown
    - `[ETA mm:ss NN%]`: Caching in progress (estimated remaining time and percentage)
    - `[ERROR]`: Fetch failed
- **Background Caching & Reuse**:
  - Even when adding multiple URLs, the track you want to play takes priority while remaining entries are cached in the background.
  - Re-adding a URL that is already cached plays directly from the local cache file without fetching it again.

### 2.4 Cache Management & Location
- **Default Cache Folder**: By default, cache files are placed directly inside the `WebM Cache` directory (`<foobar2000 profile>\foo_yt-dlp\youtube_cache` when blank). Cached files are not deleted automatically; please remove unneeded files yourself via the context menu (`Remove & Send to Recycle Bin` / `Remove & Delete Permanently`) or your file manager.
- **Optional Cache Placement Toggle**: The `yt-dlp ▶` context submenu also includes an optional toggle (OFF by default) to place temporary cache files in the same folder as the local track directly above the insertion point (safely falling back to the default cache folder when no local track is above it).
- **When Playback Starts**: When using standard foobar2000 output (WASAPI / DirectSound, etc.), an uncached track automatically switches to the local cache file and starts playing audio once caching completes. (Early 20-second head-start playback before full caching finishes is exclusive to the optional `playsound.exe` output bridge described in Section 4.)

---

## 3. Video & Media Audio Playback via FFmpeg

- **What It Does**: Once `ffmpeg.exe` is installed from Preferences, you can add video and broadcast container files that foobar2000 does not natively open (`.ts`, `.m2ts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.mov`, `.rmvb`, etc.) directly to playlists and play their audio tracks.
- **No Interference with Native Formats**: Standard foobar2000 formats (`mp3`, `flac`, `wav`, `mp4`, `mkv`, `webm`, etc.) continue to be handled by foobar2000's built-in decoders.
- **Seek & DSP Support**: Automatically reads track duration and audio format info so seeking and active DSP plugins (such as EQ) work just like standard audio files—both with standard foobar2000 output and **when playing WAVs via the external `playsound.exe` player** (files without an audio stream, or when `ffmpeg.exe` is not installed, are skipped).

---

## 4. Optional Feature: External Player (`playsound.exe`) Output Bridge

### 4.1 Preferences & Registry Synchronization
- **`Seekbar Delay (ms)`**: `0–999` ms (`0` ms when blank). Delays the virtual playback clock start on foobar2000 to compensate for network-audio playback lag.
- **`image.wav` Max Buffer Length**: Up to 360 min (21,600 s) on x64, and up to 120 min (7,200 s) on x86.
1. **WAV Output Directory**: Folder where `image.wav` is written (allows users who prefer specific playback storage setups to choose any drive or directory, such as an HDD, SSD, or RAM disk).
2. **Executable Paths & `ffmpeg.exe` Auto-Detection / Install**:
   - `playsound.exe`: Defaults to the bundled 32-bit `playsound.exe`; can be overridden with a custom path.
   - `ffmpeg.exe`: Auto-detected in order of configured path → plugin data folder → `PATH` → WinGet default location. If missing, can be auto-installed or browsed manually.
3. **CPU Core (`CPU Core (&h=mask)`)**: `0` (default) = `All CPU Cores` (passes the active process affinity mask from `GetProcessAffinityMask`), `1–32` = 1-based single core number (`Core #N`), `&h` (or `0x`) prefix = hexadecimal bitmask. If a specified core does not exist on the host, displays `All CPU Cores (core not found)` and falls back safely to all cores.
4. **Render / DSP Mode**: Selectable between `FFmpeg Direct` conversion and `foobar2000 Decoder + Active DSP Chain` (EQ, etc.).
5. **Windows Sound Alias Registry Synchronization (`Sync Registry`)**:
   - **Key**: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`
   - **Value**: `(Default)` (`REG_SZ`) set to the full path of the output WAV file (e.g., `C:\path\to\image.wav`).
   - **Behavior**: Takes effect immediately without rebooting or logging off. Click **`Sync Registry`** in Preferences on initial setup or whenever changing the output directory.
6. **Flying Overlap (ms)**: Pre-launch overlap time for switching from the first 20-second segment to the remainder during split playback (see Section 4.4; default **`210` ms**, range `0–1000` ms).

### 4.2 Two 24-bit WAV (`pcm_s24le`) Render Routes
1. **`ffmpeg` Direct Conversion Route**
   - Command pattern: `ffmpeg.exe -y [-ss <start>] [-to <end>] -i "<input>" [-t 60] -vn -acodec pcm_s24le "<output image.wav>"`
   - Special cases:
     - CUE sheets / embedded MKA/MKV chapters: Extracts only the target track range using `-ss` / `-to`.
     - Looping formats (`.spc`, `.vgm`, `.vgz`, etc.): Applies a default duration cap (`-t 60`) when duration is indefinite.
     - Archived tracks (`unpack://zip|...`): Handled via temporary extraction or stream piping.
     - **Note: Because extraction and WAV conversion take processing time, playback start or seeking may pause/hold silently for a few seconds before audio resumes; this is expected behavior by design.**
2. **fb2k Decoder + Active DSP Chain Render Route**
   - Pre-renders PCM output from fb2k's decoder and active DSP chain to `pcm_s24le` `image.wav` before launching `playsound.exe`.

### 4.3 Playback, Stop, Seek & Clock Synchronization State Machine
1. **Track Start**: Stops any running `playsound.exe`, renders the new track's `image.wav`, and triggers the OS sound playback API (`sndPlaySoundA`) via `playsound.exe` with the configured CPU core mask (waiting for completion via `WaitForSingleObject` at 0% idle CPU). The custom `output` advances the silent playback clock without opening an audio device to keep UI cursors synchronized.
2. **Seek**: Stops the running `playsound.exe` immediately on receiving target time `t`, re-renders `image.wav` from `t` (or `start + t` for CUE/chapter offsets) through track end, and triggers playback again.
3. **Stop / Pause**: Stop terminates `playsound.exe`. Pause stops `playsound.exe` and unpause resumes via the same offset-trimmed render flow from timestamp `t`.
4. **End of Track & Advancement**: Detects natural process exit of `playsound.exe` and advances according to fb2k's Playback Order.

### 4.4 20-Second Head-Start Split Playback & `Flying Overlap (ms)` (`playsound.exe` Output Only)
- When playing an uncached YouTube video through the `playsound.exe` output device, renders only the first **20 seconds** of `image.wav` and launches the first `playsound.exe` immediately without waiting for full caching to finish (videos under 20 seconds finish naturally on the first segment).
- While the first 20 seconds play, completes full caching and renders the remainder in the background, replacing `image.wav` before the 20-second mark (and seamlessly swapping the playlist item to the local file without interrupting playback).
- At **`Flying Overlap (ms)` (default `210` ms, range `0–1000` ms)** before segment 1 ends, launches the second `playsound.exe` ahead of time and hands off the playback clock while letting the first `playsound.exe` exit naturally (forced termination occurs only on Stop, Pause, Seek, Track Change, or Shutdown).
- Increase `Flying Overlap (ms)` if you hear a silent gap at the transition, or decrease it if audio overlaps. Because external process startup time depends on OS scheduling and system load and cannot be strictly controlled, perfectly seamless (sample-accurate gapless) transitions cannot be achieved by design.

---

## 5. Standalone `playsound.exe` Specification

### 5.1 Behavior & Arguments (`src/playsound.cpp`, 22 lines)
- **Entry Point**: `int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)`
- **CPU Affinity Mask Argument**:
  - `DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2);`
  - Accepts a **decimal** (e.g., `playsound.exe 2048`) or **hexadecimal** (e.g., `playsound.exe 0x800`) 32-bit unsigned mask as the first argument (`CPU#0` = `1` through `CPU#31` = `0x80000000`, including multi-core bitwise OR masks).
  - When omitted or `0`, falls back to **`CPU#1` (mask `2` = `1 << 1`, 0-based)** to avoid `CPU#0`.

### 5.2 Build Requirements
- **Target**: 32-bit (`Win32` / `x86`) (PE `Machine: 0x014C`)
- **Character Set**: ANSI / Multi-Byte (`_MBCS`) (`UNICODE` / `_UNICODE` undefined)
- **Runtime**: Static CRT (`/MT`) (no external VC++ redistributable required; imports only `WINMM.dll` and `KERNEL32.dll`)
- **Optimization**: Maximize speed + Whole Program Optimization (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`), no PGO, no `/Os`, no debug info (`/DEBUG:NONE`), `/OPT:REF /OPT:ICF`
- **Security Flags**: ASLR disabled (`/DYNAMICBASE:NO`), DEP disabled (`/NXCOMPAT:NO`) (PE `DllCharacteristics: 0x8000`)
- **Dedicated Build Script (`build_playsound.ps1`)**: The bundled `build_playsound.ps1` script builds `build\playsound.exe` from `src\playsound.cpp` with all of the options above (adjust the Visual Studio and Windows SDK paths at the top of the script to match your environment before running).
