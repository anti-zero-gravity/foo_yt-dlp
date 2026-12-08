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

### 1.2 Core Design Principles
1. **Reuse Standard fb2k UI and Existing Components**
   - Uses standard fb2k playlists, Media Library, search, seekbars, and DSP plugins (such as EQ) without reinventing custom UI panels.
2. **Maintain Isolated Process Playback Bridge (`playsound.exe`) Specification**
   - When using the optional `playsound.exe` output device, instead of opening WASAPI / DirectSound inside fb2k, the component writes a **24-bit PCM WAV (`pcm_s24le`, default `image.wav`) and launches the isolated `playsound.exe` process**.
   - On initial setup or whenever changing the WAV Output Directory, click **`Sync Registry`** in Preferences to write the output `image.wav` path to the Windows Sound Alias (`Notification.Looping.Call10\.Current`).
   - The use of the **ANSI API `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC)`** (rather than Unicode `PlaySoundW`) and the exact order/values of process/thread priority and boost calls are preserved verbatim to match the verified standalone implementation.
3. **Coexistence with CPU Isolation Tools**
   - In environments using thread-level CPU core isolation tools (such as `AudioThreadIsolator`), fb2k threads and `playsound.exe` threads can be assigned to separate CPU cores.
   - This allows fb2k to run its silent playback clock, seekbar updates, and DSP processing concurrently without CPU core contention against `playsound.exe`.

---

## 2. YouTube Integration & Local Cache Playback

Directly manages `yt-dlp.exe` (nightly) inside `foo_yt-dlp.dll` without depending on `foo_youtube` or other external YouTube plugins, providing local cache playback, fast head-start playback, and live progress reporting (cached files are not deleted automatically and should be removed by the user as needed).

### 2.1 Automatic `yt-dlp.exe` (nightly) Management
- Uses `<foobar2000 profile>\foo_yt-dlp\tools\yt-dlp.exe` (no manual path configuration required).
- Automatically downloaded on first launch, and updated silently in the background (`CREATE_NO_WINDOW`) on startup via **`yt-dlp.exe -U --update-to nightly`**.

### 2.2 Preferences & Menu Options
1. **YouTube Cache Directory (`WebM Cache`)**: Directory for local cache files (defaults to `<profile>\foo_yt-dlp\youtube_cache` when blank; customizable).
2. **Flying Overlap (ms)**: Pre-launch overlap before switching from the 20-second head-start segment to the remaining segment (default **`210` ms**, range `0–1000` ms).
3. **Auto-play on Add** (checkbox toggle, default **ON**): Available in `File` menu and playlist context submenu `yt-dlp ▶`. Automatically starts playback when a URL is added.
4. **Open URL in Browser**: First item in the `yt-dlp ▶` context submenu (root context menu stays compact at 2 rows: `Add YouTube URL from Clipboard` and `yt-dlp ▶`). Opens the selected track's source URL in the configured `Browser` executable (or Windows default browser if blank). Disabled when no URL is found.
5. **Remove & Delete Cache Files (Multi-Select, under separator in `yt-dlp ▶`)**:
   - **`Remove & Send to Recycle Bin`**: Removes selected tracks from the playlist and moves cache files to the Windows Recycle Bin (stops playback first if any selected track is playing).
   - **`Remove & Delete Permanently`**: Permanently deletes cache files and removes playlist entries after confirmation (stops playback first if playing).
6. **`ffmpeg.exe` Auto-Install**: Triggered via `Auto / Install` in Preferences or the missing-binary prompt. Shows a confirmation dialog centered on the parent window (displaying target folder and ~200 MB+ size), then extracts **only `tools\ffmpeg.exe`** from the official essentials ZIP.

### 2.3 URL Entry Paths, Live Progress & Playback-Priority Crawler
- **Conflicting Component**: Do not run alongside `foo_youtube` (both components handle YouTube URLs).
- **3 URL Entry Paths & Insertion Rules**:
  1. Browser Drag & Drop
  2. `File > Add location...` (`Ctrl+U`)
  3. **`File > Add YouTube URL from Clipboard`** (bindable to `Ctrl+V` in `Preferences > Keyboard Shortcuts`) and **playlist context menu `Add YouTube URL from Clipboard`**: Inserts **immediately before the first selected track** (`index 0` if top track is selected), or at the end of the playlist if nothing is selected.
- **0ms Immediate Playlist Feedback**:
  - Inserts a **`[QUERYING] Saving query...`** placeholder row immediately (0ms) upon URL submission.
  - When `Auto-play on Add` is ON for a single video URL, skips redundant metadata pre-querying and starts playback directly.
- **Single Video vs. Playlist Expansion**:
  - URLs containing `v=` (e.g., `watch?v=<id>&list=<list>`) add **only that single video** (`--no-playlist`).
  - `/playlist?list=<list>` URLs expand all entries in the playlist, replacing the placeholder and auto-playing the first track if `Auto-play on Add` is ON.
  - Uncached entries are registered temporarily under the custom scheme **`yt+https://www.youtube.com/watch?v=<video_id>`**.
- **Live Progress Prefix (`TITLE`)**:
  - Querying / expanding: **`[QUERYING] Saving query...`**
  - Queued: **`[QUEUE] <title>`**
  - Initializing / parsing: **`[WAIT] <title>`**
  - Rate-limit sleep: **`[WAIT5] <title>`** → **`[WAIT4] <title>`** → … → **`[WAIT1] <title>`**
  - Fetching (1 Hz smoothed ETA): **`[ETA mm:ss NN%] <title>`** (`[ETA 00:00 100%]` on completion)
  - Failure: **`[ERROR] <title>`**
- **Playback-Priority Crawler & Cache Reuse**:
  - A background crawler (1 worker normally) populates cache files sequentially after insertion.
  - A video currently in 20-second head-start playback avoids duplicate requests and takes top priority for full caching right after the head-start segment finishes (up to 3 concurrent workers when switching tracks).
  - If a cached file for the `video_id` already exists in the target directory, it is loaded and played directly without re-fetching.

### 2.4 Cache Management & Completion Swap
- **Cache Layout**: Stored flat inside `<YouTube Cache Directory>` (cached files are not deleted automatically; users remove unneeded files via the context menu or file manager).
- **Completion Swap**:
  - No temporary WAV files are written inside `youtube_cache`. In-progress fetches use dot-prefixed staging names (`.staging_...`), and only finalized files are treated as complete, preventing lock contention with playback threads.
  - Upon completion, the playlist entry swaps automatically to the local cache file (`file://...`). If the track is currently playing, `Now Playing` switches to the local file without interrupting the active external playback process.

### 2.5 20-Second Head-Start Split Playback & `Flying Overlap (ms)`
- On starting playback of an uncached video, pipes `yt-dlp` output directly into `ffmpeg` to render only the first **20 seconds** of `image.wav` and launch the first `playsound.exe` immediately (videos under 20s finish naturally on the first segment).
- While the first 20 seconds play, completes full caching and renders the remainder in the background, replacing `image.wav` before the 20-second mark.
- At **`Flying Overlap (ms)` (default `210` ms, range `0–1000` ms)** before segment 1 ends, launches the second `playsound.exe` and hands off the playback clock while letting the first `playsound.exe` exit naturally (forced termination occurs only on Stop, Pause, Seek, Track Change, or Shutdown).
- Increase `Flying Overlap (ms)` if you hear a silent gap at the transition, or decrease it if audio overlaps. Because external process startup time depends on OS scheduling and system load and cannot be strictly controlled, perfectly seamless (sample-accurate gapless) transitions cannot be achieved by design.

---

## 3. Video & Media Audio Playback via FFmpeg

- **What It Does**: Once `ffmpeg.exe` is installed from Preferences, you can add video and broadcast container files that foobar2000 does not natively open (`.ts`, `.m2ts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.mov`, `.rmvb`, etc.) directly to playlists and play their audio tracks.
- **No Interference with Native Formats**: Standard foobar2000 formats (`mp3`, `flac`, `wav`, `mp4`, `mkv`, `webm`, etc.) continue to be handled by foobar2000's built-in decoders.
- **Seek & DSP Support**: Automatically reads track duration and audio format info so seeking and active DSP plugins (such as EQ) work just like standard audio files—both with standard foobar2000 output and **when playing WAVs via the external `playsound.exe` player** (files without an audio stream, or when `ffmpeg.exe` is not installed, are skipped).

---

## 4. Optional Feature: External Player (`playsound.exe`) Output Bridge

### 4.1 Preferences & Registry Synchronization
1. **WAV Output Directory**: Folder where `image.wav` is written (supports RAM disks or any local folder).
2. **Executable Paths & `ffmpeg.exe` Auto-Detection / Install**:
   - `playsound.exe`: Defaults to the bundled 32-bit `playsound.exe`; can be overridden with a custom path.
   - `ffmpeg.exe`: Auto-detected in order of configured path → plugin data folder → `PATH` → WinGet default location. If missing, can be auto-installed or browsed manually.
3. **CPU Core (`CPU Core (&h=mask)`)**: `0` (default) = `All CPU Cores` (passes the active process affinity mask from `GetProcessAffinityMask`), `1–32` = 1-based single core number (`Core #N`), `&h` (or `0x`) prefix = hexadecimal bitmask. If a specified core does not exist on the host, displays `All CPU Cores (core not found)` and falls back safely to all cores.
4. **Render / DSP Mode**: Selectable between `FFmpeg Direct` conversion and `foobar2000 Decoder + Active DSP Chain` (EQ, etc.).
5. **Windows Sound Alias Registry Synchronization (`Sync Registry`)**:
   - **Key**: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`
   - **Value**: `(Default)` (`REG_SZ`) set to the full path of the output WAV file (e.g., `C:\path\to\image.wav`).
   - **Behavior**: Takes effect immediately without rebooting or logging off. Click **`Sync Registry`** in Preferences on initial setup or whenever changing the output directory.

### 4.2 Pipeline Integration Scope (Output Layer + Playback Callback Layer)
Integrates at the bottom of the standard fb2k playback pipeline (custom `output` service + `play_callback`), supporting:
- Standard Play / Stop / Pause / Next / Previous controls, playlist double-click, keyboard shortcuts, and Playback Order (Repeat / Shuffle)
- Standard seekbar and waveform plugin click-seeking
- Playback through active DSP plugins such as Equalizer

### 4.3 Two 24-bit WAV (`pcm_s24le`) Render Routes
1. **`ffmpeg` Direct Conversion Route**
   - Command pattern: `ffmpeg.exe -y [-ss <start>] [-to <end>] -i "<input>" [-t 60] -vn -acodec pcm_s24le "<output image.wav>"`
   - Special cases:
     - CUE sheets / embedded MKA/MKV chapters: Extracts only the target track range using `-ss` / `-to`.
     - Looping formats (`.spc`, `.vgm`, `.vgz`, etc.): Applies a default duration cap (`-t 60`) when duration is indefinite.
     - Archived tracks (`unpack://zip|...`): Handled via temporary extraction or stream piping.
2. **fb2k Decoder + Active DSP Chain Render Route**
   - Pre-renders PCM output from fb2k's decoder and active DSP chain to `pcm_s24le` `image.wav` before launching `playsound.exe`.

### 4.4 Playback, Stop, Seek & Clock Synchronization State Machine
1. **Track Start**: Stops any running `playsound.exe`, renders the new track's `image.wav`, and launches `playsound.exe <mask>` hidden while a watcher thread waits via `WaitForSingleObject` (0% idle CPU). The custom `output` advances the silent playback clock without opening an audio device to keep UI cursors synchronized.
2. **Seek**: Stops the running `playsound.exe` immediately on receiving target time `t`, re-renders `image.wav` from `t` (or `start + t` for CUE/chapter offsets) through track end, and restarts `playsound.exe <mask>`.
3. **Stop / Pause**: Stop terminates `playsound.exe`. Pause stops `playsound.exe` and unpause resumes via the same offset-trimmed render flow from timestamp `t`.
4. **End of Track & Advancement**: Detects natural process exit of `playsound.exe` and advances according to fb2k's Playback Order.
5. **Split-Playback Segment Handover & `Flying Overlap (ms)`**: When transitioning from the first 20-second segment to the remainder (see Section 2.5), **`Flying Overlap (ms)`** (default `210` ms, range `0–1000` ms) launches the next `playsound.exe` ahead of time to absorb process-creation and WAV-loading latency. Increase the value if you hear a silent gap, or decrease it if audio overlaps. Because external process startup time depends on OS scheduling and system load and cannot be strictly controlled, perfectly seamless (sample-accurate gapless) transitions cannot be achieved by design.

---

## 5. Standalone `playsound.exe` Specification

### 5.1 Behavior & Arguments (`src/playsound.cpp`, 22 lines)
- **Entry Point**: `int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)`
- **CPU Affinity Mask Argument**:
  - `DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2);`
  - Accepts a **decimal** (e.g., `playsound.exe 2048`) or **hexadecimal** (e.g., `playsound.exe 0x800`) 32-bit unsigned mask as the first argument (`CPU#0` = `1` through `CPU#31` = `0x80000000`, including multi-core bitwise OR masks).
  - When omitted or `0`, falls back to **`CPU#1` (mask `2` = `1 << 1`, 0-based)** to avoid `CPU#0`.
- **Fixed Priority & I/O Mode Sequence**:
  1. `SetProcessAffinityMask(hProcess, m ? m : 2);`
  2. `SetProcessPriorityBoost(hProcess, TRUE);` (disable process priority boost)
  3. `SetThreadPriority(hThread, THREAD_PRIORITY_IDLE);` (thread CPU priority: idle)
  4. `SetThreadPriorityBoost(hThread, TRUE);` (disable thread priority boost)
  5. `SetPriorityClass(hProcess, PROCESS_MODE_BACKGROUND_BEGIN);` (process I/O priority: background)
  6. `SetThreadPriority(hThread, THREAD_MODE_BACKGROUND_BEGIN);` (thread I/O priority: background)
  7. `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC);` (blocks synchronously until playback finishes, then exits with `return 0`)

### 5.2 Build Requirements
- **Target**: 32-bit (`Win32` / `x86`) (PE `Machine: 0x014C`)
- **Character Set**: ANSI / Multi-Byte (`_MBCS`) (`UNICODE` / `_UNICODE` undefined)
- **Runtime**: Static CRT (`/MT`) (no external VC++ redistributable required; imports only `WINMM.dll` and `KERNEL32.dll`)
- **Optimization**: Maximize speed + Whole Program Optimization (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`), no PGO, no `/Os`, no debug info (`/DEBUG:NONE`), `/OPT:REF /OPT:ICF`
- **Security Flags**: ASLR disabled (`/DYNAMICBASE:NO`), DEP disabled (`/NXCOMPAT:NO`) (PE `DllCharacteristics: 0x8000`)
