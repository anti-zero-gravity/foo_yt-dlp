[English](spec.md) | [日本語](spec_ja.md)

# fb2k-snd Technical Specification (`spec.md`)

## 1. Background and Design Philosophy

### 1.1 Background and Goals
- Migrates the functionality of the legacy Python application (`music_manager_app`, PyQt6-based, ~3,560 lines) to a native C++ implementation to eliminate startup and UI rendering overhead.
- Developed as a practical **foobar2000 (fb2k) component** (initially prototyped as `fb2k-snd` / `foo_fb2k_playsound.dll`, finalized in Section 6 as **`YT-DLP Audio Bridge`** / **`foo_yt-dlp.dll`** / **`foo_yt-dlp.fb2k-component`**).
- **Target Version & Architecture**: Targets **foobar2000 v2.0+**, producing a dual-architecture **`x64` and `x86`** component package from a single C++ codebase (the bundled external `playsound.exe` remains a 32-bit binary as specified).
- **General Distribution**: Eliminates hardcoded local paths and exposes configurable Preferences along with automatic Windows Sound Alias registry synchronization.

### 1.2 Core Design Principles
1. **Reuse Standard fb2k UI and Existing Component Ecosystem**
   - Avoid reinventing custom UI panels. Playlists, Media Library, search, Waveform Seekbar, EQ, and other DSP components are used directly via standard fb2k APIs.
2. **Maintain Isolated Process Playback Bridge (`playsound.exe`) Specification**
   - When using the optional `playsound.exe` output device, instead of opening WASAPI / DirectSound directly inside fb2k, the component writes a **24-bit PCM WAV (`pcm_s24le`, default `image.wav`) and launches the isolated `playsound.exe` process**.
   - The use of the **ANSI API `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC)`** (rather than Unicode `PlaySoundW`) and the exact order/values of process/thread priority and boost API calls are preserved verbatim to maintain compatibility with the verified standalone implementation.
3. **Coexistence with CPU Isolation Environments (e.g., ATI)**
   - In setups running thread/process CPU affinity tools (such as `ATI`), fb2k threads and `playsound.exe` threads can be assigned to separate CPU cores.
   - This allows fb2k to run its silent playback clock, seekbar/waveform cursor updates, and DSP processing concurrently without CPU core contention against `playsound.exe`.

---

## 2. Standalone `playsound.exe` Core Specification (Implemented & Built)

### 2.1 Behavior & Arguments (`src/playsound.cpp`, 22 lines)
- **Entry Point**: `int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)`
- **CPU Affinity Mask Argument**:
  - `DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2);`
  - Accepts a **decimal** (e.g., `playsound.exe 2048`) or **hexadecimal** (e.g., `playsound.exe 0x800`) 32-bit unsigned mask as the first argument (`CPU#0` = `1` through `CPU#31` = `2147483648` / `0x80000000`, including multi-core bitwise OR masks).
  - When omitted or `0`, falls back to **`CPU#1` (mask `2` = `1 << 1`, 0-based)** to avoid `CPU#0`.
- **Fixed Priority & I/O Mode Sequence**:
  1. `SetProcessAffinityMask(hProcess, m ? m : 2);`
  2. `SetProcessPriorityBoost(hProcess, TRUE);` (disable priority boost)
  3. `SetThreadPriority(hThread, THREAD_PRIORITY_IDLE);` (thread CPU priority: idle)
  4. `SetThreadPriorityBoost(hThread, TRUE);`
  5. `SetPriorityClass(hProcess, PROCESS_MODE_BACKGROUND_BEGIN);` (process I/O priority: background)
  6. `SetThreadPriority(hThread, THREAD_MODE_BACKGROUND_BEGIN);` (thread I/O priority: background)
  7. `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC);` (blocks synchronously until playback finishes, then exits with `return 0`)

### 2.2 Build Requirements (Exact Match to `playsound.vcxproj` `Release|Win32`)
- **Target**: **32-bit (`Win32` / `x86`)** (PE `Machine: 0x014C`)
- **Character Set**: **ANSI / Multi-Byte (`_MBCS`)** (`UNICODE` / `_UNICODE` undefined)
- **Runtime**: **Static CRT (`/MT`)** (no external VC++ redistributable required; imports only `WINMM.dll` and `KERNEL32.dll`)
- **Optimization**: **Maximize speed + Whole Program Optimization (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`)**, no PGO, no `/Os`, no debug info (`/DEBUG:NONE`), `/OPT:REF /OPT:ICF`
- **Security Flags**: **ASLR disabled (`/DYNAMICBASE:NO`)**, **DEP disabled (`/NXCOMPAT:NO`)** (PE `DllCharacteristics: 0x8000`)
- **Toolchain (Local Build Environment)**:
  - MSVC: `W:\tool\VisualStudio\2022Community` (MSVC 14.44 with `atlmfc`)
  - Windows SDK: `N:\Program Files (x86)\Windows Kits\10` (`10.0.26100.0`)

---

## 3. foobar2000 Component Core Specification

### 3.1 Preferences & Registry Synchronization
All paths are configurable via Preferences without hardcoded locations:
1. **WAV Output Directory**: Folder where `image.wav` is written (supports RAM disks or any local folder).
2. **Executable Paths & `ffmpeg.exe` Auto-Detection / Install**:
   - `playsound.exe`: Defaults to the bundled 32-bit `playsound.exe` inside the component package; can be overridden with a custom path.
   - `ffmpeg.exe`: Auto-detected in order of configured path → plugin data folder → `PATH` → WinGet default location. If not found, prompts the user with a confirmation dialog to automatically fetch and configure it (manual browse also available).
3. **CPU Core (`CPU Core (&h=mask)`)**: `0` (default) = `All CPU Cores` (passes the active process affinity mask from `GetProcessAffinityMask` to `playsound.exe`), `1–32` = 1-based single core number (`Core #N`), `&h` (or `0x`) prefix = hexadecimal bitmask. If a specified core does not exist on the host, displays `All CPU Cores (core not found)` and falls back safely to all cores.
4. **Render / DSP Mode**: Selectable between `FFmpeg Direct` conversion and rendering through the `foobar2000 Decoder + Active DSP Chain` (EQ, etc.).
5. **Windows Sound Alias Registry Synchronization**:
   - **Key**: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`
   - **Value**: `(Default)` (`REG_SZ`) set to the full path of the output WAV file (e.g., `Y:\M\playsound\image.wav`).
   - **Behavior**: Takes effect immediately without rebooting or logging off; synchronized when saving Preferences and validated before playback starts.

### 3.2 Pipeline Integration Scope (Output Layer + Playback Callback Layer)
Integrates at the bottom of the standard fb2k playback pipeline (custom `output` service + `play_callback`) rather than hooking individual UI panels, supporting:
- Standard Play / Stop / Pause / Next / Previous controls, playlist double-click, keyboard shortcuts, and Playback Order (Repeat / Shuffle)
- Seeking via Waveform Seekbar / Waveform Minibar and standard seekbar
- Playback through active DSP plugins such as Equalizer

### 3.3 Two 24-bit WAV (`pcm_s24le`) Render Routes
1. **`ffmpeg` Direct Conversion Route (All Formats & Segment Trimming)**
   - Command pattern: `ffmpeg.exe -y [-ss <start>] [-to <end>] -i "<input>" [-t 60] -vn -acodec pcm_s24le "<output image.wav>"`
   - Supports any audio/video container decodable by `ffmpeg`.
   - Special cases:
     - CUE sheets / embedded MKA/MKV chapters: Extracts only the target track range using `-ss` / `-to`.
     - Single `.ape` + CUE: Optional WAV caching where needed.
     - Looping formats (`.spc`, `.vgm`, `.vgz`, etc.): Applies a default duration cap (e.g., `-t 60`) when duration is indefinite.
     - Archived tracks (`unpack://zip|...`): Handled via temporary extraction or stream piping.
     - Non-native video extensions (`.m2ts`, `.avi`, `.wmv`, etc.): Handled via the bundled `ffmpeg_media_input` decoder (Section 6).
2. **fb2k Decoder + Active DSP Chain Render Route**
   - Because direct `ffmpeg` conversion bypasses fb2k DSPs, this route pre-renders PCM output from fb2k's decoder and active DSP chain to `pcm_s24le` `image.wav` before launching `playsound.exe`.

### 3.4 Playback, Stop, Seek & Clock Synchronization State Machine
1. **Track Start**
   - Stops any running `playsound.exe`, generates the new track's `image.wav` (`pcm_s24le`), and launches `playsound.exe <mask>` hidden while a watcher thread waits via `WaitForSingleObject(hProcess, INFINITE)` (0% idle CPU).
   - The custom `output` advances the silent playback clock without opening an audio device, synchronizing the seekbar/waveform cursor with `playsound.exe`.
2. **Seek (Waveform Click / Seekbar Drag)**
   - Stops the running `playsound.exe` immediately on receiving target time `t`.
   - Re-renders `image.wav` starting from `t` (or `start + t` for CUE/chapter offsets) through track end, then restarts `playsound.exe <mask>` and resumes clock progression.
3. **Stop / Pause**
   - Stop: Terminates `playsound.exe` and closes the watcher thread.
   - Pause → Unpause: Stops `playsound.exe` on pause; resumes via the same offset-trimmed render flow from timestamp `t`.
4. **End of Track & Advancement**
   - Detects natural process exit of `playsound.exe` (synchronized with silent `output` end-of-stream) and advances according to fb2k's Playback Order.

---

## 4. Implementation Milestones (Status)
1. **Target fb2k Environment**: foobar2000 v2.0+, verified on `x64` (portable v2.25) with dual `x64` / `x86` builds.
2. **foobar2000 SDK Setup**: Extracted `SDK-2026-12-03.7z` (and WTL headers) into `sdk/` with automated CLI build script `build_plugin.ps1`.
3. **Phase 1 (Completed)**: Preferences UI, registry sync, custom `output` (`playsound.exe` bridge), dual WAV render routes, and `x64`/`x86` `.fb2k-component` packaging.
4. **Phase 2 (Completed)**: Precision seek re-rendering, active DSP chain rendering, and CUE / chapter / archive edge-case handling.

---

## 5. Direct YouTube Integration & 20-Second Head-Start Split Playback (Phase A / Phase B)

Directly manages `yt-dlp.exe` (nightly) inside the component without depending on `foo_youtube` or other external YouTube plugins, providing local caching, fast head-start playback, and live progress reporting.

### 5.1 Naming & Profile Data Layout (Legacy Baseline; Updated in Section 6)
- Initial prototype used `fb2k-playsound`; finalized in Section 6 as **`YT-DLP Audio Bridge`** / **`<profile>\foo_yt-dlp\`** containing:
  - `tools\yt-dlp.exe` (nightly build)
  - `youtube_cache\` (default local cache directory)

### 5.2 `yt-dlp.exe` (nightly) Management
- Uses `<profile>\foo_yt-dlp\tools\yt-dlp.exe` (no manual UI path setting required).
- On foobar2000 startup, runs **`yt-dlp.exe -U --update-to nightly`** silently in the background (`CREATE_NO_WINDOW`) to stay up to date.

### 5.3 Preferences & Context Menu Options
1. **YouTube Cache Directory (`WebM Cache`)**: Directory for cached audio files (defaults to `<profile>\foo_yt-dlp\youtube_cache` when blank; customizable).
2. **Flying Overlap (ms)**: Pre-launch overlap before switching from the 20-second head-start segment to the remaining segment (default **`210` ms**, range `0–1000` ms).
3. **Auto-play on Add** (checkbox toggle, default **ON**): Available in `File` menu and playlist context submenu `yt-dlp ▶`. Automatically starts playback immediately when a URL is added.
4. **Save to Above Track's Folder** (checkbox toggle, default **OFF**): Available in `File` menu and `yt-dlp ▶`. When enabled, if the track immediately above the insertion position (`insert_pos - 1`) is a local file, stores the cached audio in that folder (checks both that folder and the default `WebM Cache` to avoid duplicates). Safely falls back to `WebM Cache` at `index 0` or when no local parent folder exists.
5. **Open URL in Browser**: First item in the `yt-dlp ▶` context submenu (root context menu stays compact at 2 rows: `Add YouTube URL from Clipboard` and `yt-dlp ▶`). Resolves the selected track's URL (path → embedded tags `PURL`/`COMMENT`/`WWW`/`URL`/`WEBPAGE` → cache filename `[video_id]`) and opens it in the configured `Browser` executable (or Windows default browser if blank). Disabled when no URL is found.
6. **Remove & Delete Local Files (Multi-Select, under separator in `yt-dlp ▶`)**:
   - **`Remove & Send to Recycle Bin`**: Removes selected tracks from the playlist and moves local files to the Windows Recycle Bin (stops playback first if any selected track is playing).
   - **`Remove & Delete Permanently`**: Permanently deletes local files and removes playlist entries after confirmation (stops playback first if playing).
7. **`ffmpeg.exe` Auto-Install**: Triggered via `Auto / Install` in Preferences or the missing-binary prompt. Displays a concise English confirmation dialog centered on the parent window (showing target folder and ~200 MB+ size), then extracts **only `tools\ffmpeg.exe`** from the official essentials ZIP.

### 5.4 URL Entry Paths, 0ms Feedback, Progress States & Playback-Priority Crawler
- **Conflicting Component**: Do not run alongside `foo_youtube` (both components handle YouTube URLs).
- **3 URL Entry Paths & Insertion Rules**:
  1. Browser Drag & Drop (`youtube_playlist_loader` `text/html` intercept + `youtube_link_resolver` HTTP 403 fallback)
  2. `File > Add location...` (`Ctrl+U`)
  3. **`File > Add YouTube URL from Clipboard`** (shortcut-bindable) and **playlist context menu `Add YouTube URL from Clipboard`**: Inserts **immediately before the first selected track** (`index 0` if top track is selected), or at the end of the playlist if nothing is selected.
- **0ms Immediate Playlist Feedback**:
  - Inserts a **`[QUERYING] Saving query...`** placeholder row immediately (0ms) upon URL submission.
  - When `Auto-play on Add` is ON for a single video URL, skips redundant `yt-dlp -J` pre-querying and starts 20-second head-start playback directly.
- **Single Video vs. Playlist Expansion**:
  - URLs containing `v=` (e.g., `watch?v=<id>&list=<list>`) add **only that single video** (`--no-playlist`).
  - `/playlist?list=<list>` URLs expand via `yt-dlp -J --flat-playlist --no-warnings`, replacing the placeholder with all entries and auto-playing the first entry if `Auto-play on Add` is ON.
  - Uncached entries are registered under the custom scheme **`yt+https://www.youtube.com/watch?v=<video_id>`** (placeholder: `yt+https://www.youtube.com/yt_query?q=<token>`) and handled by `youtube_input`.
- **Live Progress Prefix (`TITLE`)**:
  - Querying / expanding: **`[QUERYING] Saving query...`**
  - Queued: **`[QUEUE] <title>`**
  - Initializing / parsing metadata: **`[WAIT] <title>`**
  - Rate-limit sleep (`[download] Sleeping X.XX seconds...`): **`[WAIT5] <title>`** → **`[WAIT4] <title>`** → … → **`[WAIT1] <title>`**
  - Downloading (1 Hz smoothed ETA from `yt-dlp --newline` `%` and elapsed time): **`[ETA mm:ss NN%] <title>`** (`[ETA 00:00 100%]` at completion)
  - Failure: **`[ERROR] <title>`**
  - Refreshes UI in real time even when not playing via `t_filestats` timestamp updates and `metadb_io::dispatch_refresh`.
- **Playback-Priority Crawler**:
  - Background crawler (1 worker normally) processes queued entries sequentially after insertion.
  - A `video_id` currently in 20-second head-start playback uses a stream lease to prevent duplicate requests and immediately takes top priority for full caching once the 20-second WAV finishes (up to 3 concurrent workers when switching tracks).
- **Cache Hit**:
  - If a completed file matching `[<video_id>]` (or legacy `<video_id>[`) already exists in the target directory, loads and plays the local `file://...` directly without re-downloading.

### 5.5 Cache Format, Naming Convention, Tagging & Waveform Minibar Integration
- **Storage Layout**: Saved flat directly inside `<YouTube Cache Directory>` (no subfolders).
- **Filename Pattern**:
  - **`{YYMMDD_HHMMSS}_[{video_id}][{uploader}][{title}][{m}m{ss}s][{acodec}][{asr}][{abr}].<ext>`**
  - `{YYMMDD_HHMMSS}`: Download timestamp (2-digit year) for chronological sorting.
  - `[{m}m{ss}s]`: Total duration in minutes and seconds (e.g., `86m12s` even for videos over 1 hour).
  - `.<ext>`: Original container extension from `yt-dlp -f bestaudio` (`.webm`, `.m4a`, etc.).
- **Embedded Metadata Tags (`--add-metadata --parse-metadata "uploader:%(album)s" --ffmpeg-location ...`)**:
  - `TITLE`: Video title (`title`)
  - `ARTIST`: Channel name (`uploader`)
  - `ALBUM`: Channel name (`uploader`)
  - `DATE`: Upload date (`YYYYMMDD`)
  - `COMMENT` / `PURL`: Video URL
- **Completion Replacement & Waveform Minibar / Spectrum Analyzer Integration**:
  - No temporary WAV files (e.g., `.head20_*.wav`) are ever written inside `youtube_cache`. Active downloads use dot-prefixed staging names (`.staging_...`), and only renamed final files (containing `][`) are treated as complete, preventing lock contention with playback threads.
  - Non-playback waveform scan requests (`input_flag_playback` unset) on uncached `yt+https://...` items fail immediately via exception instead of returning silence, avoiding silent-waveform pollution in `minibar.db`.
  - Upon completion, imports local file tags/duration into `metadb` synchronously, swaps the playlist entry to the local `file://...` via `playlist_manager::playlist_replace_item`, and re-fires selection/focus notifications.
  - If the completed `video_id` is currently playing as `yt+https://...`, `output_snd` arms a seamless upgrade (`arm_seamless_local_track_upgrade`) and executes `playlist_execute_default_action` + deferred `playback_seek` to the current position. `output_snd` absorbs the transition flush/seek callbacks to keep `playsound.exe` and the second-segment thread uninterrupted while switching foobar2000's `Now Playing` to the real local `.webm` file (enabling immediate native Waveform Minibar drawing and Enhanced Spectrum Analyzer decoding).

### 5.6 Phased Implementation (Phase A & Phase B — Both Completed)
- **Phase A**: Sections 5.1–5.5 (3 URL entry paths, 0ms `[QUERYING]`, live progress prefixes, `yt-dlp` nightly auto-update, playback-priority crawler, seamless local replacement, Preferences & menu toggles).
- **Phase B (20-Second Head-Start Split Playback)**:
  - On starting playback of an uncached video, pipes `yt-dlp -f bestaudio --no-playlist -o -` stdout directly into `ffmpeg -i pipe:0 [-ss <offset>] -t 20.000 -vn -acodec pcm_s24le` (single-handle inheritance via `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`) to render only the first **20 seconds** of `image.wav` and launch the first `playsound.exe` immediately (videos under 20s finish naturally on the first segment).
  - While the first 20 seconds play, completes full caching (`.webm`, etc.) and renders the remainder (`offset + 20s` onward) in the background, replacing `image.wav` before the 20-second mark.
  - At **Flying Overlap (default `210` ms)** before segment 1 ends, launches the second `playsound.exe` and hands off the QPC clock while letting the first `playsound.exe` exit naturally (`exit code 0`). Forced termination occurs only on Stop, Pause, Seek, Track Change, or Shutdown.

---

## 6. Component Branding (`YT-DLP Audio Bridge` / `foo_yt-dlp`) & FFmpeg Media Audio Decoder (`ffmpeg_media_input`)
- **Component Name & Package**: Display name **`YT-DLP Audio Bridge`** (Components list, Preferences `Tools > YT-DLP Audio Bridge`, output device `YT-DLP Audio Bridge (playsound.exe)`), DLL / package **`foo_yt-dlp.dll` / `dist/foo_yt-dlp.fb2k-component`**, and profile data folder **`<profile>\foo_yt-dlp`** (`youtube_cache` / `tools`).
- **FFmpeg Media Audio Decoder (`ffmpeg_media_input`)**:
  - Single-track `input` service handling video and broadcast container extensions not natively opened by foobar2000 (`.ts`, `.m2ts`, `.mts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.asf`, `.mov`, `.m4v`, `.3gp`, `.ogv`, `.rm`, `.rmvb`, `.mxf`, `.wtv`, `.dvr-ms`, `.nut`, etc.), without hijacking native audio/container formats (`mp3`, `flac`, `wav`, `mp4`, `mkv`, `webm`, etc.).
  - `open()` / `get_info()` probes headers via `ffmpeg.exe -nostdin -hide_banner -i <path>` to extract duration, audio codec, sample rate, channel count, bitrate, and metadata (throws `exception_io_unsupported_format` if no audio stream exists or `ffmpeg.exe` is unavailable).
  - `decode_run()` / `decode_seek()` streams decoded float32 PCM from `ffmpeg.exe [-ss <pos>] -i <path> -vn -f f32le pipe:1`, enabling seeking, Waveform Minibar, Spectrum Analyzer, and active DSP processing under both `WAV Render Mode` options (`FFmpeg Direct` and `foobar2000 Decoder + Active DSP Chain`).
