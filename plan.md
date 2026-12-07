# fb2k-snd 実装計画書 (`plan.md`)

## 1. Phase 1 開発スコープと基本方針
- **対象環境**: foobar2000 v2.0 以上（`FOOBAR2000_TARGET_VERSION = 81`）
- **対応アーキテクチャ**: 単一 C++ ソースによる **`x64`（先行検証）＋ `x86` 両対応**
  - パッケージ出力: `dist/foo_fb2k_playsound.fb2k-component`（ZIP 形式：ルートに 32bit `foo_fb2k_playsound.dll` および 32bit `playsound.exe`、`x64/` サブフォルダに 64bit `foo_fb2k_playsound.dll` および 32bit `playsound.exe` を配置し、どちらの環境でもそのまま動作可能にする）
- **コア原則の維持**:
  - 実音再生は必ず `pcm_s24le`（24bit PCM WAV）の `image.wav` を生成したうえで、32bit スタンドアロンバイナリ `playsound.exe <mask>` を別プロセス起動して鳴らす。
  - Windows レジストリ `HKCU\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current` の既定値へ出力 WAV フルパスを自動反映する。

---

## 2. ディレクトリ・モジュール設計（`src/plugin/`）
1. `guids.h`
   - コンポーネント固有 GUID 定義（Output デバイス GUID、Preferences ページ GUID、各 `cfg_var` 設定変数 GUID）
2. `config.h` / `config.cpp`
   - 設定変数（WAV 出力ディレクトリ、`playsound.exe` パス、`ffmpeg.exe` パス、CPU アフィニティマスク値、変換モード設定）
   - 同梱 `playsound.exe` のパス解決（DLL 自身の配置フォルダ直下の `playsound.exe` を既定フォールバックとして使用）
   - `ffmpeg.exe` 自動探索ロジック（設定値 → コンポーネント/プロファイル内 `tools` フォルダ → 環境変数 `Path` → WinGet Links）
   - `ffmpeg.exe` 未検出時のユーザー確認ダイアログ＆自動導入（`winget` または公式ビルド ZIP 取得・展開）処理
   - レジストリ `Notification.Looping.Call10\.Current` の読み書き・即時同期ヘルパー
3. `resource.h` / `foo_fb2k_playsound.rc` / `preferences.cpp`
   - Tools > `fb2k-snd` 設定ページ（v2.0 ダークモード `fb2k::CDarkModeHooks` 対応）
   - WAV 出力フォルダ参照、`playsound.exe` / `ffmpeg.exe` 参照、`ffmpeg` 自動検出・導入ボタン、CPU アフィニティマスク指定（10進/16進またはコア番号確認表示）、レジストリ即時テスト反映
4. `wav_renderer.h` / `wav_renderer.cpp`
   - トラック情報（ファイルパス、サブソング/CUE 開始・終了秒、開始オフセット秒）を受け取り、`ffmpeg.exe` で 24bit PCM WAV（`pcm_s24le`）の `image.wav` を非表示プロセスで高速生成する処理
   - `unpack://` やループ音源等の基本ハンドリング準備、および fb2k ストリームからの直接 24bit WAV 書き出しフォールバック/DSP ルート基盤
5. `playsound_runner.h` / `playsound_runner.cpp`
   - 実行中の `playsound.exe` の安全な停止、新規 `playsound.exe <mask>` の非表示起動（`CREATE_NO_WINDOW`）、待機スレッド（`WaitForSingleObject` による負荷 0% 終了検知）管理
6. `output_snd.cpp`
   - foobar2000 カスタム `output` サービス（Output デバイス一覧に **`fb2k-snd (playsound.exe)`** を登録）
   - オーディオデバイスを一切開かず、トラック開始（`open` / `process_samples`）で対象トラックの `image.wav` 生成と `playsound.exe` 起動を行い、実音再生開始に合わせて無音クロックで再生時間（シークバー / Waveform カーソル）を同期進行させる
   - 停止（`pause` / デストラクタ）・シーク（Phase 1 基本対応＋Phase 2 高精度化）・完奏時の自然な次曲遷移を制御
7. `main.cpp`
   - `DECLARE_COMPONENT_VERSION`、`VALIDATE_COMPONENT_FILENAME("foo_fb2k_playsound.dll")`、起動時初期化

---

## 3. ビルド基盤（`build_plugin.ps1`）
- **SDK ライブラリのビルド＆キャッシュ**:
  - 公式 SDK 内の各プロジェクト（`pfc`, `foobar2000_SDK`, `foobar2000_component_client`, `foobar2000_sdk_helpers`, `libPPUI`）を MSBuild（`W:\tool\VisualStudio\2022Community\MSBuild\Current\Bin\MSBuild.exe`）または `cl.exe` / `lib.exe` で `Release|x64` および `Release|Win32` ビルドし、`build/sdk_lib/{x64,x86}/` に静的ライブラリを出力（初回のみビルドし 2 回目以降は高速リンク）。
- **プラグイン本体のビルド**:
  - `rc.exe` でリソースコンパイル後、`cl.exe` / `link.exe` で `build/x64/foo_fb2k_playsound.dll` および `build/x86/foo_fb2k_playsound.dll` を生成。
- **パッケージング**:
  - `build/playsound.exe`（32bit 厳守ビルド済み）と両 DLL をまとめ、`dist/foo_fb2k_playsound.fb2k-component` を出力する。


---

## 4. 改修履歴・新旧コード対比ログ

### Rev.1: CUE シート 1曲目（`00:00:00` 開始）の `ffmpeg` 直接ルート維持・非 CUE チャプター分離
- **対象**: `src/plugin/wav_renderer.cpp` (`L773-L813`)
- **理由**: foobar2000 SDK の `cuesheet_index_list::to_infos` は `INDEX 01 00:00:00`（`base == 0`）のとき `referenced_offset` を省略するため、外部/内蔵 CUE 1曲目が `ffmpeg` 直接ルートから外れていた不整合を修正。

**旧コード**:
```cpp
if (can_use_ffmpeg && subsong > 0) {
    if (ref_offset && *ref_offset) {
        try {
            cue_base_sec = cuesheet_parse_index_time_e(ref_offset, std::strlen(ref_offset));
        } catch (...) {
            can_use_ffmpeg = false;
        }
    } else if (subsong > 1 || has_cue_extension_w(utf8_to_wide(native_u8.c_str()))) {
        can_use_ffmpeg = false;
    }
}
```

**新コード**:
```cpp
const char* cue_emb = has_info ? info.info_get("cue_embedded") : nullptr;
const bool was_cue_file = has_cue_extension_w(local_path);
const bool is_cue_track = was_cue_file || (cue_emb && _stricmp(cue_emb, "yes") == 0);
...
if (can_use_ffmpeg && subsong > 0) {
    if (ref_offset && *ref_offset) {
        try {
            cue_base_sec = cuesheet_parse_index_time_e(ref_offset, std::strlen(ref_offset));
        } catch (...) {
            can_use_ffmpeg = false;
        }
    } else if (is_cue_track) {
        // cuesheet_index_list::to_infos omits referenced_offset when INDEX 01 is 00:00:00 (base == 0)
        cue_base_sec = 0.0;
    } else {
        // Multi-chapter MKA / non-CUE subsong without CUE index -> let fb2k's native subsong decoder slice it accurately
        can_use_ffmpeg = false;
    }
}
```

---

### Rev.2: 停止時 UI/Output デッドロック・`IDLE` プロセス終了待ちハング解消 ＋ QPC 毎フレーム直接算出クロック化
- **対象**: `src/plugin/playsound_runner.cpp` (`L137-L228`), `src/plugin/output_snd.cpp` (`L386-L403`, `L776-L781`)
- **理由**:
  1. 停止操作時にメイン UI スレッド `on_playback_stop` が `bridge().mutex` を保持したままブロッキング停止処理を呼び、`~output_snd()` と競合していた問題を解消。
  2. `THREAD_PRIORITY_IDLE` + バックグラウンド I/O で動作する `playsound.exe` 終了時の APC 遅延で `watcher.join()` がハングしないよう、停止イベント `m_stop_event` と終了直前のみの `NORMAL_PRIORITY_CLASS` 復帰を導入。
  3. UI（Waveform）が 60/144fps で呼ぶ `get_latency_samples()` を `playsound.exe` 起動時刻 `m_play_start_qpc` からの QPC 直接算出へ変更し、コマ落ちと時間切り捨てドリフトを解消。

**旧コード（`output_snd.cpp` 停止通知・レイテンシ算出）**:
```cpp
t_size get_latency_samples() override {
    if (m_buffered_samples > 0) {
        return m_buffered_samples;
    }
    ...
}
...
void on_playback_stop(play_control::t_stop_reason p_reason) override {
    std::lock_guard<std::mutex> g(bridge().mutex);
    bridge().last_cb_track.release();
    if (bridge().active_output) {
        bridge().active_output->on_main_thread_stop(); // UIスレッド上でブロッキング停止・競合発生
    }
}
```

**新コード（`output_snd.cpp` 停止通知・レイテンシ算出 / `playsound_runner.cpp` 終了制御）**:
```cpp
t_size get_latency_samples() override {
    const uint64_t now = qpc_now();
    std::lock_guard<std::mutex> lk(m_clock_mutex);
    const uint64_t played = compute_played_samples_locked(now);
    const uint64_t remaining = (m_written_samples > played) ? (m_written_samples - played) : 0;
    if (remaining > 0) {
        return static_cast<t_size>(remaining);
    }
    ...
}
...
void on_playback_stop(play_control::t_stop_reason p_reason) override {
    // Never touch active_output from Main Thread on stop: foobar2000 destroys output_snd on Output Thread.
    (void)p_reason;
    std::lock_guard<std::mutex> g(bridge().mutex);
    bridge().last_cb_track.release();
}
```
```cpp
// playsound_runner.cpp: stop()
if (proc_to_kill) {
    SetPriorityClass(proc_to_kill, NORMAL_PRIORITY_CLASS);
    TerminateProcess(proc_to_kill, 0);
    DWORD waited = WaitForSingleObject(proc_to_kill, 250);
    ...
}
```

---

### Rev.3: 1曲丸ごとフルバッファ化・250ms 低頻度タイマー化・終了コードによる完奏／タスクキル識別
- **対象**: `src/plugin/output_snd.cpp` (`L16-L20`, `L80-L94`, `L308-L339`)
- **理由**: 曲開始・シーク直後の一瞬で 1曲全量のデコードを完了させ、`playsound.exe` 再生中は foobar2000 側のデコード CPU 負荷・ディスク読込を休止させるため。あわせて高頻度 `10ms` タイマーを `250ms` へ静音化し、タスクキル時（終了コード非 `0`）は次曲へ飛ばず停止するよう更新。

**旧コード**:
```cpp
constexpr double kMinVirtualBufferSec = 1.500;
constexpr double kMaxVirtualBufferSec = 10.000;
...
m_requested_buffer_sec = std::clamp(p_buffer_length, kMinVirtualBufferSec, kMaxVirtualBufferSec);
CreateTimerQueueTimer(&m_timer_handle, nullptr, &output_snd::timer_tick_proc, m_trigger_event, 10, 10, WT_EXECUTEINTIMERTHREAD);
...
const bool natural_eof = m_eos_signaled || m_has_pending_track || near_rendered_end;
```

**新コード**:
```cpp
constexpr double kFullTrackBufferSec = (sizeof(void*) >= 8) ? 3600.0 : 1200.0; // 60 min (x64) / 20 min (x86)
constexpr DWORD  kHeartbeatTimerMs   = 250;
...
m_requested_buffer_sec = kFullTrackBufferSec;
CreateTimerQueueTimer(&m_timer_handle, nullptr, &output_snd::timer_tick_proc, m_trigger_event, kHeartbeatTimerMs, kHeartbeatTimerMs, WT_EXECUTEINTIMERTHREAD);
...
const DWORD exit_code = m_runner.last_exit_code();
const double expected_dur = expected_segment_duration_sec();
const bool immediate_snd_failure = (expected_dur > 1.5) && (seg_elapsed < 0.5);
const bool natural_eof =
    m_runner.finished_naturally() &&
    (exit_code == 0) &&
    !immediate_snd_failure;
```

---

### Rev.4: 1曲フルバッファ時のシーク直後スキップ不具合修正
- **対象**: `src/plugin/output_snd.cpp` (`L153-L183`, `L405-L418`)
- **理由**: 1曲フルバッファにより曲開始直後に予約されていた次曲フラグ（`m_has_pending_track`）がシーク時 `on_flush()` でクリアされておらず、かつシーク直後の同一曲再オープン `hint_source()` も次曲扱いされて 0.5〜1.5 秒後に頭出し上書きが発生していた不具合を解消。

**旧コード**:
```cpp
void hint_source(fb2k::objRef audioSource) override {
    ...
    if (m_state == PlayState::Idle || m_awaiting_track_after_flush) {
        ...
        begin_prepare(track, 0.0, false);
    } else {
        m_pending_track = track;
        m_has_pending_track = true;
        m_pending_since_qpc = 0;
    }
}
...
void on_flush() override {
    const double cur_pos = current_track_pos_sec(qpc_now());
    cancel_prepare_and_stop_audio();
    reset_clock_stream(false);
    m_eos_signaled = false;
    m_active_offset_sec = cur_pos;
    m_flush_qpc = qpc_now();
    m_state = PlayState::WaitingSeekTime;
}
```

**新コード**:
```cpp
void hint_source(fb2k::objRef audioSource) override {
    ...
    if (m_state == PlayState::Idle || m_awaiting_track_after_flush) {
        m_awaiting_track_after_flush = false;
        m_has_pending_track = false;
        m_pending_track.release();
        begin_prepare(track, 0.0, false);
        return;
    }
    if (m_state == PlayState::WaitingSeekTime) {
        m_current_track = track;
        return;
    }
    if (total_written_samples() == 0 && m_current_track.is_valid() && track == m_current_track) {
        return;
    }
    m_pending_track = track;
    m_has_pending_track = true;
    m_pending_since_qpc = 0;
}
...
void on_flush() override {
    const double cur_pos = current_track_pos_sec(qpc_now());
    cancel_prepare_and_stop_audio();
    reset_clock_stream(false);
    m_eos_signaled = false;
    m_has_pending_track = false;
    m_pending_track.release();
    m_pending_since_qpc = 0;
    m_active_offset_sec = cur_pos;
    m_flush_qpc = qpc_now();
    m_state = PlayState::WaitingSeekTime;
}
```

---

### Rev.5: 連続スキップ・シーク・別プレイリスト移動時の `Idle` デッドロック解消 ＆ `ffmpeg` ハンドル非継承化
- **対象**:
  - `src/plugin/output_snd.cpp` (`L153-L183`, `L214-L260`, `L363-L377`, `L420-L435`)
  - `src/plugin/wav_renderer.h` (`L16`), `src/plugin/wav_renderer.cpp` (`L145-L235`)
  - `src/plugin/playsound_runner.cpp` (`L205-L220`)
- **理由**:
  1. 1曲フルバッファ環境では再生開始直後に次曲が先読みオープン（`hint_source` 発火済み）されるため、手動スキップや別プレイリスト移動で `on_flush_changing_track()` が呼ばれた後に 2 回目の `hint_source` が来ないケースがある。旧実装は `Idle` 中に `can_write_samples()` が `0` を返し、かつ `!m_saw_hint_source` で `on_playback_new_track` も無効化していたため、2〜3曲の操作後に `Idle` で永久停止していた。
  2. `render_wav_with_ffmpeg` が `CreatePipe` + `bInheritHandles = TRUE` で起動して `pipe_reader.join()` を待っていたため、高速切替時に別プロセスへパイプが継承されると `m_prep_thread` が終了待ちで固まるリスクがあった。

**旧コード（`output_snd.cpp`）**:
```cpp
if (!m_saw_hint_source && m_latest_cb_track_seq != m_consumed_cb_track_seq) {
    m_consumed_cb_track_seq = m_latest_cb_track_seq;
    cb_track = m_fallback_track;
    has_cb_track = cb_track.is_valid();
}
if (has_cb_track && !m_saw_hint_source) {
    if (m_state == PlayState::Idle || m_awaiting_track_after_flush) {
        m_awaiting_track_after_flush = false;
        begin_prepare(cb_track, 0.0, false);
    } ...
}
...
t_size can_write_samples() override {
    if (!m_spec.is_valid() || m_paused) return 0;
    if (m_has_pending_track) return 0;
    if (m_state != PlayState::Preparing &&
        m_state != PlayState::Playing &&
        m_state != PlayState::Failed) {
        return 0; // Idle で 0 を返し続けパイプラインがロック
    }
    ...
}
...
void on_flush_changing_track() override {
    cancel_prepare_and_stop_audio();
    reset_clock_stream(false);
    m_eos_signaled = false;
    m_has_pending_track = false;
    m_pending_track.release();
    m_active_offset_sec = 0.0;
    m_awaiting_track_after_flush = true;
    m_state = PlayState::Idle;
}
```

**新コード（`output_snd.cpp`）**:
```cpp
if (m_latest_cb_track_seq != m_consumed_cb_track_seq) {
    m_consumed_cb_track_seq = m_latest_cb_track_seq;
    cb_track = m_fallback_track;
    has_cb_track = cb_track.is_valid();
}
if (has_cb_track) {
    const bool was_idle_or_flushed = (m_state == PlayState::Idle || m_awaiting_track_after_flush);
    const bool is_unexpected_track_switch =
        !was_idle_or_flushed && m_current_track.is_valid() &&
        (cb_track != m_current_track) && !(m_has_pending_track && m_pending_track == cb_track);
    if (was_idle_or_flushed || is_unexpected_track_switch) {
        m_awaiting_track_after_flush = false;
        m_queried_now_playing_fallback = false;
        m_has_pending_track = false;
        m_pending_track.release();
        begin_prepare(cb_track, 0.0, was_idle_or_flushed);
    } else if (!m_saw_hint_source) {
        m_pending_track = cb_track;
        m_has_pending_track = true;
        m_pending_since_qpc = 0;
    }
}
...
t_size can_write_samples() override {
    if (!m_spec.is_valid() || m_paused) return 0;
    if (m_has_pending_track) return 0;
    // Allow sample intake in Idle / awaiting_track_after_flush so foobar2000 never deadlocks
    if (m_state == PlayState::WaitingSeekTime) {
        return 0;
    }
    ...
}
...
void on_flush_changing_track() override {
    cancel_prepare_and_stop_audio();
    this->on_need_reopen();
    reset_clock_stream(false);
    m_current_track.release();
    m_eos_signaled = false;
    m_has_pending_track = false;
    m_pending_track.release();
    m_pending_since_qpc = 0;
    m_active_offset_sec = 0.0;
    m_awaiting_track_after_flush = true;
    m_flush_track_qpc = qpc_now();
    m_queried_now_playing_fallback = false;
    m_state = PlayState::Idle;
}
```

**旧コード（`wav_renderer.cpp` FFmpeg 起動部）**:
```cpp
CreatePipe(&hErrRead, &hErrWrite, &sa, 0);
...
BOOL started = CreateProcessW(
    req.ffmpeg_exe.c_str(), mutable_cmd.data(),
    nullptr, nullptr, TRUE /* bInheritHandles */, CREATE_NO_WINDOW,
    nullptr, nullptr, &si, &pi);
...
std::thread pipe_reader([hErrRead, &stderr_bytes]() { ... });
...
if (pipe_reader.joinable()) pipe_reader.join();
```

**新コード（`wav_renderer.cpp` FFmpeg 起動部）**:
```cpp
STARTUPINFOW si{};
si.cb = sizeof(si);
si.dwFlags = STARTF_USESHOWWINDOW;
si.wShowWindow = SW_HIDE;

BOOL started = CreateProcessW(
    req.ffmpeg_exe.c_str(), mutable_cmd.data(),
    nullptr, nullptr, FALSE /* bInheritHandles = FALSE: 子プロセスへのハンドル漏洩・joinハング根絶 */,
    CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
```


---

### Rev.6: `fb2k-playsound` 名称統一 ＆ YouTube 直接連携 Phase A（`yt-dlp` nightly・URL 追加 3 経路・進捗表示・再生優先クローラー・完了即置換）
- **対象（変更）**:
  - `src/plugin/guids.h` (`L12-L84`), `src/plugin/config.h` (`L72-L89`), `src/plugin/config.cpp` (`L15-L18`, `L228-L237`, `L570-L619`)
  - `src/plugin/resource.h` (`L27-L33`), `src/plugin/foo_fb2k_playsound.rc` (`L8`, `L35-L47`), `src/plugin/preferences.cpp` (`L27-L352`)
  - `src/plugin/output_snd.cpp` (`L65-L72`, `L131-L139`, `L356`, `L666-L714`), `src/plugin/wav_renderer.cpp` (`L5-L12`, `L700-L760`), `src/plugin/main.cpp` (`L1-L45`)
  - `build_plugin.ps1` (`L106-L115`), `run_tests.ps1` (`L30-L36`), `tests/test_core.cpp` (`L418-L533`)
- **対象（新規）**:
  - `src/plugin/youtube_utils.h` / `src/plugin/youtube_utils.cpp`（URL 判定・ID 抽出・`{YYMMDD_HHMMSS}_[{id}]...` 命名・`{m}m{ss}s` 整形・キャッシュ検索・`Sleeping`/`ETA` 行パース・軽量 JSON パーサ）
  - `src/plugin/youtube_manager.h` / `src/plugin/youtube_manager.cpp`（`yt-dlp` nightly 自動取得/更新、`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 厳格継承パイプ、再生優先クローラー最大 3 並列、`[QUEUE]`/`[WAIT5..1]`/`[ETA mm:ss]` 動的ヒント反映、完了時 `playlist_replace_item` 置換、Phase B 用空フック `on_partial_threshold_reached`）
  - `src/plugin/youtube_input.cpp`（`youtube_input`、`youtube_playlist_loader`、`youtube_link_resolver`、`File` / プレイリスト右クリック用 `Add YouTube URL from Clipboard` コマンド）

**旧コード（`wav_renderer.cpp`: `render_track_to_wav` 冒頭）**:
```cpp
if (mode == RenderMode::Fb2kDsp) {
    return render_via_fb2k_decoder(
        track, seek_offset_sec, true, output_wav_path, cancel_flag, out_rendered_duration_sec, out_error);
}
const char* raw_fb2k_path = track->get_path();
```

**新コード（`wav_renderer.cpp`: YouTube 優先 DL 待機 → ローカル変換ルート）**:
```cpp
const char* raw_fb2k_path = track->get_path();
...
if (raw_fb2k_path && is_youtube_url(raw_fb2k_path)) {
    std::wstring yt_local_path;
    std::wstring yt_err;
    if (!YoutubeManager::instance().wait_for_local_file(raw_fb2k_path, cancel_flag, yt_local_path, &yt_err)) {
        if (out_error) *out_error = yt_err.empty() ? L"YouTube download failed." : yt_err;
        return false;
    }
    if (mode == RenderMode::FfmpegDirect && !ffmpeg_exe.empty() && file_exists_w(ffmpeg_exe)) {
        // Slice yt_local_path directly with ffmpeg (pcm_s24le)
        ...
    }
    // DSP mode or FFmpeg fallback: decode downloaded local file via foobar2000 decoder (+ DSP)
    ...
}
```

**旧コード（`main.cpp`・`output_snd.cpp`・`preferences.cpp`: プラグイン名・プロファイルフォルダ）**:
```cpp
DECLARE_COMPONENT_VERSION("fb2k-snd", "0.1.0", ...);
// Output device: "fb2k-snd (playsound.exe)", Preferences: "fb2k-snd", dir: <profile>\fb2k-snd
```

**新コード（`main.cpp`・`output_snd.cpp`・`preferences.cpp`・`config.cpp`）**:
```cpp
DECLARE_COMPONENT_VERSION("fb2k-playsound", "0.2.0", ...);
// Output device: "fb2k-playsound (playsound.exe)", Preferences: "fb2k-playsound", dir: <profile>\fb2k-playsound
// on_init(): YoutubeManager::instance().on_init_main_thread();
// on_quit(): YoutubeManager::instance().shutdown();
```

---

## 9. 改修履歴（Rev.7: Preferences `332×288` 化・0ms `[QUERYING]`・`[WAIT]` 状態・`Auto-play on Add`・選択行直後挿入・20秒早出し分割再生・Waveform Minibar 自動波形更新）

**旧コード（`foo_fb2k_playsound.rc`: ホスト枠 288 DLU を超過して下部見切れ）**:
```rc
IDD_PREFS_FB2K_PLAYSOUND DIALOGEX 0, 0, 332, 356
...
    GROUPBOX        "YouTube Direct Integration (yt-dlp nightly auto-updated)",IDC_STATIC,6,284,320,66
```

**新コード（`foo_fb2k_playsound.rc`: `332 × 288` DLU 内に全6グループ収容）**:
```rc
IDD_PREFS_FB2K_PLAYSOUND DIALOGEX 0, 0, 332, 288
...
    GROUPBOX        "YouTube Direct Integration (yt-dlp nightly auto-updated)",IDC_STATIC,6,223,320,61
```

**旧コード（`youtube_manager.cpp`: 展開完了まで無挿入・取り出し即 `Downloading("--:--")`・選択通知未再発火）**:
```cpp
it->second.state = YoutubeDownloadState::Downloading;
it->second.eta_text = "--:--";
...
hints->add_hint_forced(handle, info, filestats_invalid, true);
hints->on_done();
...
pm->playlist_replace_item(pl, idx, local_handle);
...
pm->playlist_insert_items(pl, pfc_infinite, handles, pfc::bit_array_false());
```

**新コード（`youtube_manager.cpp` / `youtube_input.cpp`: 0ms `[QUERYING]` 即時挿入・選択行直後挿入・`Preparing("[WAIT] ")`・`dispatch_refresh`・選択再通知・`Auto-play on Add`）**:
```cpp
// crawler_worker_proc: 解析待ちフェーズは [WAIT]（秒数なし）
it->second.state = YoutubeDownloadState::Preparing;

// push_live_info_hint_async: 単調増加タイムスタンプ + dispatch_refresh
hints->add_hint_forced(handle, info, stats, true);
hints->on_done();
metadb_io::get()->dispatch_refresh(refresh_list);

// replace_playlist_items_async: 同期タグ読込 + 選択/フォーカス再通知（Waveform Minibar 自動スキャン）
pm->playlist_replace_item(pl, idx, local_handle);
if (was_selected || was_focused) {
    if (was_selected) pm->playlist_set_selection_single(pl, idx, false);
    if (was_focused)  pm->playlist_set_focus_item(pl, pfc_infinite);
    if (was_selected) pm->playlist_set_selection_single(pl, idx, true);
    if (was_focused)  pm->playlist_set_focus_item(pl, idx);
}

// add_urls_to_active_playlist_async: 右クリック時は last_sel + 1 へ 0ms 挿入、Auto-play ON なら即再生
t_size inserted = pm->playlist_insert_items(pl, insert_pos, single, pfc::bit_array_false());
if (want_autoplay && !autoplay_consumed && inserted != pfc_infinite) {
    pm->playlist_execute_default_action(pl, inserted);
}
```

**旧コード（`wav_renderer.cpp` / `output_snd.cpp`: 未キャッシュ YouTube は全量 DL 完了まで再生待機）**:
```cpp
if (raw_fb2k_path && is_youtube_url(raw_fb2k_path)) {
    if (!YoutubeManager::instance().wait_for_local_file(raw_fb2k_path, cancel_flag, yt_local_path, &yt_err)) {
        return false;
    }
    // Render full local file
}
```

**新コード（`wav_renderer.cpp` / `output_snd.cpp`: 20秒パイプ早出し再生 ＋ `20s - Flying Overlap` 時点の `MoveFileExW` 置換＋2本目 `playsound.exe` 起動）**:
```cpp
// wav_renderer.cpp: 未キャッシュ時は yt-dlp -o - | ffmpeg -t 20.000 で先頭20秒のみ先行 WAV 化
if (!vid.empty() && !YoutubeManager::instance().try_get_cached_local_file(vid, yt_local_path)) {
    if (render_youtube_early_head_to_wav(vid, make_watch_url(vid), seek_offset_sec, mode,
            ffmpeg_exe, output_wav_path, cancel_flag, out_rendered_duration_sec, out_is_partial_head, &early_err)) {
        return true;
    }
}

// output_snd.cpp: 後半 image_next.wav を裏生成し、(20s - Flying Overlap) で 0ms MoveFileExW 置換＋2本目起動
if (seg_elapsed >= trigger_sec || !ps_running) {
    if (seam_state == 1) {
        freeze_clock_at(switch_qpc);
        m_runner.stop();
        if (move_file_replace_with_retry(m_seam_next_wav_path, target_wav, 40, 10)) {
            m_runner.start(m_seam_playsound_exe, m_seam_affinity_arg, ...);
            m_active_offset_sec = m_seam_next_offset_sec;
            m_rendered_duration_sec = m_seam_rendered_dur.load(std::memory_order_acquire);
            start_clock_at(qpc_now());
        }
    }
}
```

---

## 10. 改修履歴（Rev.8: キャッシュ命名リネーム競合修正 ＆ 再生中 Waveform Minibar 波形自動描画対応）

**旧コード（`youtube_manager.cpp` / `youtube_utils.cpp`: リネーム前の中間ファイル名に `[id]` が含まれ、後半準備スレッドがロックして `MoveFileExW` が失敗）**:
```cpp
// youtube_manager.cpp
const std::wstring out_tpl = join_path_w(cache_dir, ts + L"_[%(id)s].%(ext)s");
...
if (MoveFileExW(downloaded_path.c_str(), target_full.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    final_path = target_full;
} else {
    final_path = downloaded_path;
}

// youtube_utils.cpp (find_cached_youtube_audio)
if (!matches_id) continue;
```

**新コード（`youtube_manager.cpp` / `youtube_utils.cpp`: `.staging_` 一時名・`][` 判定・リトライ付き `MoveFileExW`）**:
```cpp
// youtube_manager.cpp
const std::wstring out_tpl = join_path_w(cache_dir, L".staging_" + ts + L"_" + utf8_to_wide(video_id) + L".%(ext)s");
...
bool moved = false;
for (int attempt = 0; attempt < 20; ++attempt) {
    if (MoveFileExW(downloaded_path.c_str(), target_full.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        moved = true;
        break;
    }
    Sleep(25);
}
if (moved) final_path = target_full; else DeleteFileW(downloaded_path.c_str());

// youtube_utils.cpp (find_cached_youtube_audio)
if (!matches_id) continue;
if (fname.find(L"][") == std::wstring::npos) continue;
```

**旧コード（`youtube_input.cpp`: 未キャッシュ時に Waveform Minibar 等のスキャナへもダミー無音を即返し）**:
```cpp
void decode_initialize(unsigned p_flags, abort_callback& p_abort) {
    ...
    if (!m_is_placeholder && !m_video_id.empty()) {
        if (YoutubeManager::instance().try_get_cached_local_file(m_video_id, local_path)) {
            // open delegate
        }
    }
    // Always fell through to silence dummy for both playback and waveform scanner
}
```

**新コード（`youtube_input.cpp` / `youtube_manager.cpp`: `input_flag_playback` 判定でスキャナはキャッシュ完了待機 → 実デコーダ委譲）**:
```cpp
const bool is_playback = (p_flags & input_flag_playback) != 0;
if (!m_video_id.empty()) {
    std::wstring local_path;
    if (YoutubeManager::instance().try_get_cached_local_file(m_video_id, local_path)) {
        if (open_delegate(local_path)) return;
    } else if (!is_playback) {
        if (YoutubeManager::instance().wait_for_local_file_for_scanner(m_video_id, p_abort, local_path) &&
            open_delegate(local_path)) {
            return;
        }
        throw exception_io_data("YouTube audio cache unavailable for waveform scan");
    }
}
```

---

## 11. 改修履歴（Rev.9: 20秒到達前の事前 `image.wav` 書換＆強制終了廃止 ＋ 先頭20秒一括チャンク先行供給による再生中全体波形表示）

**旧コード（`output_snd.cpp`: 20秒切り替え時点で 1本目を `m_runner.stop()` で強制終了してから `MoveFileExW` していた）**:
```cpp
m_runner.stop();
if (move_file_replace_with_retry(m_seam_next_wav_path, target_wav, 40, 10)) {
    m_runner.start(m_seam_playsound_exe, m_seam_affinity_arg, ...);
}
```

**新コード（`output_snd.cpp`: 準備スレッド内で 20秒より前に `image.wav` を書き換え済み待機、切り替え時は 1本目を自然終了に任せて 2本目を実行するのみ）**:
```cpp
// start_seam_prepare_async (before 20s):
while (!m_cancel_seam.load() && qpc_elapsed_sec(head_start_qpc, qpc_now()) < 0.5) Sleep(20);
move_file_replace_with_retry(next_wav, target_wav, 40, 10);
m_seam_ready.store(1, std::memory_order_release);

// on_update (at 20s - Flying Overlap):
m_retiring_runner = std::move(m_runner); // no stop(): let 1st exit naturally with code 0
m_runner = std::make_unique<PlaysoundRunner>();
m_runner->start(m_seam_playsound_exe, m_seam_affinity_arg, ...);
```

**旧コード（`youtube_input.cpp`: 全量 `.webm` 完成まで 0 チャンクのままブロック待機し、スキャン側 1.0x 速度下限で中断）**:
```cpp
if (YoutubeManager::instance().wait_for_local_file_for_scanner(m_video_id, p_abort, local_path) &&
    open_delegate(local_path)) {
    return;
}
```

**新コード（`wav_renderer.cpp` / `youtube_manager.cpp` / `youtube_input.cpp`: 先頭 20秒 WAV を 1チャンク目に一括供給 → 全量 `.webm` の 20秒目以降へ連結して EOF）**:
```cpp
// decode_run: 1st chunk = full 20s head WAV (~4x+ speed > 1.0x)
if (m_head_chunk_pending) {
    m_head_chunk_pending = false;
    p_chunk.set_data_floatingpoint_ex(m_head_samples.data(), m_head_samples.size() * sizeof(float),
        m_head_srate, m_head_channels, 32, audio_chunk::FLAG_LITTLE_ENDIAN, ch_cfg);
    return true;
}
// 2nd chunk onward = wait for full .webm, seek(m_head_dur_sec), stream to EOF
if (m_need_tail_after_head) {
    m_need_tail_after_head = false;
    YoutubeManager::instance().wait_for_local_file_for_scanner(m_video_id, p_abort, full_local);
    ...
    m_delegate->seek(m_head_dur_sec, p_abort);
    return m_delegate->run(p_chunk, p_abort);
}
```

---

## 12. 改修履歴（Rev.10: `.head20_*.wav` 出力廃止 ＋ 再生中ローカル `.webm` 無停止アップグレード）

### 12.1 `youtube_cache` への一時 `.head20_*.wav` 生成およびダミー波形連結の廃止
**旧コード（`wav_renderer.cpp` / `youtube_input.cpp`: `.head20_<id>.wav` をキャッシュへコピーし、スキャナへ連結供給）**:
```cpp
// wav_renderer.cpp
const std::wstring head_copy = join_path_w(cache_dir, L".head20_" + utf8_to_wide(video_id) + L".wav");
if (CopyFileW(pipe_out_wav.c_str(), head_copy.c_str(), FALSE)) {
    YoutubeManager::instance().notify_early_head_wav_ready(video_id, head_copy, actual_dur);
}

// youtube_input.cpp
if (!is_playback) {
    if (YoutubeManager::instance().wait_for_early_head_or_full_for_scanner(...)) { ... }
}
```

**新コード（`wav_renderer.cpp` / `youtube_input.cpp`: `.head20` 出力を全廃し、未キャッシュ非再生スキャンは即拒否）**:
```cpp
// wav_renderer.cpp: pipe_out_wav -> output_wav_path (image.wav) のみへ移動（youtube_cache へ一切 WAV を書かない）

// youtube_input.cpp: 未キャッシュ非再生スキャンは minibar.db を無音汚染しないよう即例外終了
if (!is_playback) {
    throw exception_io_data("YouTube audio not yet cached");
}
```

### 12.2 全量 `.webm` 完了時の再生中トラック無停止アップグレード（Waveform Minibar / Spectrum Analyzer ネイティブ連動）
**旧コード（`youtube_manager.cpp` / `output_snd.cpp`: プレイリスト行だけ置換し、`Now Playing` は `yt+https://...` のまま継続）**:
```cpp
// youtube_manager.cpp: replace_playlist_items_async
pm->playlist_replace_item(pl, idx, local_handle);
metadb_io::get()->dispatch_refresh(local_handle);
// Now Playing は yt+https://... のまま残る
```

**新コード（`youtube_manager.cpp` / `output_snd.cpp`: `playsound.exe` と 20秒ハンドオフスレッドを止めずに `Now Playing` を実 `.webm` へ切替＆位置同期）**:
```cpp
// youtube_manager.cpp: replace_playlist_items_async
if (pc->is_playing() && !pc->is_paused() && pc->get_now_playing(now_playing) &&
    is_youtube_url(np_path) && extract_video_id(np_path) == video_id) {
    double resume_sec = 0.0;
    if (arm_seamless_local_track_upgrade(local_handle, &resume_sec)) {
        pm->playlist_execute_default_action(replaced_pl, replaced_idx);
        if (resume_sec > 0.05) {
            pc->playback_seek(resume_sec);
        }
    }
}

// output_snd.cpp: on_flush_changing_track / on_flush / on_update
// arm_seamless_upgrade() 発火中の track 切替＋初回 seek を吸収し、cancel_prepare_and_stop_audio() をスキップ。
// 20秒ハンドオフは m_head_segment_start_qpc / m_head_segment_dur_sec で独立計時し、
// m_upgraded_during_head 時は fb2k 側クロックを巻き戻さず 2本目 playsound.exe のみを起動。
```

---

## 13. 改修履歴（Rev.11: シーク時の `playsound.exe` 終了待機・キャンセル応答の高速化）

### 13.1 `PlaysoundRunner::stop()` の同期終了待ち上限短縮（1000ms → 20ms）
**旧コード（`playsound_runner.cpp`: ドライバ解放に 0.3〜0.5s かかる環境で `on_flush()` を同期待機ブロック）**:
```cpp
TerminateProcess(proc_to_kill, 0);
DWORD waited = WaitForSingleObject(proc_to_kill, 1000);
```

**新コード（`playsound_runner.cpp`: 20ms で打ち切り、残りは非同期回収スレッドへ逃がして即復帰）**:
```cpp
TerminateProcess(proc_to_kill, 0);
DWORD waited = WaitForSingleObject(proc_to_kill, 20);
```

### 13.2 `YoutubeManager::wait_for_local_file()` のキャンセル監視周期短縮（100ms → 20ms）
**旧コード（`youtube_manager.cpp`: 20秒早出し中のシーク時に最大 100ms 待機）**:
```cpp
m_cv.wait_for(lk, std::chrono::milliseconds(100));
```

**新コード（`youtube_manager.cpp`: 20ms 周期で即キャンセル応答）**:
```cpp
m_cv.wait_for(lk, std::chrono::milliseconds(20));
```

---

## 14. 改修履歴（Rev.12: `foo_yt-dlp` 改名・既定 210ms・50ms 終了待ち・選択曲直前挿入・`ffmpeg.exe` 単体導入＆中央ダイアログ・`ffmpeg_media_input` 追加）

### 14.1 `PlaysoundRunner::stop()` 待機調整（20ms → 50ms）＆選択曲の直前挿入統一
**旧コード（`playsound_runner.cpp` / `youtube_manager.cpp` / `youtube_input.cpp`）**:
```cpp
// playsound_runner.cpp
DWORD waited = WaitForSingleObject(proc_to_kill, 20);

// youtube_manager.cpp: 選択末尾の直後へ挿入
if (last_sel != pfc_infinite) insert_pos = last_sel + 1;

// youtube_input.cpp: mainmenu (File / ショートカット) は末尾固定
trigger_add_from_clipboard(false);
```

**新コード（`playsound_runner.cpp` / `youtube_manager.cpp` / `youtube_input.cpp`）**:
```cpp
// playsound_runner.cpp
DWORD waited = WaitForSingleObject(proc_to_kill, 50);

// youtube_manager.cpp: 選択先頭の直前（先頭選択時は index 0）へ挿入
for (t_size i = 0; i < item_count; ++i) {
    if (sel_mask[i]) { insert_pos = i; break; }
}

// youtube_input.cpp: mainmenu / contextmenu ともに直前挿入へ統一
trigger_add_from_clipboard(true);
```

### 14.2 既定オーバーラップ 210ms・`ffmpeg.exe` 単体抽出・親ウィンドウ中央ダイアログ・`foo_yt-dlp` 改名
**旧コード（`config.cpp` / `main.cpp` / `build_plugin.ps1`）**:
```cpp
cfg_uint cfg_flying_overlap_ms(guid_cfg_flying_overlap_ms, 80);
// winget 優先 + ZIP 全展開 + 画面中央 MessageBoxW
VALIDATE_COMPONENT_FILENAME("foo_fb2k_playsound.dll");
```

**新コード（`config.h` / `config.cpp` / `main.cpp` / `build_plugin.ps1`）**:
```cpp
constexpr uint32_t kDefaultFlyingOverlapMs = 210u;
// WH_CBT フックで親ウィンドウ（Preferences）中央に "Install ffmpeg.exe (~200MB+) to:\n<dir>\n\nContinue?" を表示
// tar.exe "*/bin/ffmpeg.exe" で tools\ffmpeg.exe のみ抽出配置し、一時フォルダごと削除
VALIDATE_COMPONENT_FILENAME("foo_yt-dlp.dll");
```

### 14.3 FFmpeg メディア音声デコーダ（`ffmpeg_media_input.h` / `ffmpeg_media_input.cpp`）新設
**旧構成**: `.ts` / `.m2ts` / `.avi` / `.flv` / `.mov` 等の動画コンテナを受ける `input_entry` が無く、再生前段で `Unsupported format` エラー。

**新構成（`ffmpeg_media_input.cpp`）**:
```cpp
// is_ffmpeg_media_extension() で非標準動画コンテナのみ受理（mp3/flac/mp4/mkv/webm 等は標準デコーダへ委譲）
// probe_media_with_ffmpeg(): ffmpeg -nostdin -hide_banner -i <path> で Duration / Audio / Metadata 取得
// decode_run() / decode_seek(): ffmpeg [-ss <sec>] -i <path> -vn -f f32le -ac <ch> -ar <sr> pipe:1 から float32 PCM 供給
static input_singletrack_factory_t<ffmpeg_media_input> g_ffmpeg_media_input_factory;
```

---

## 15. 改修履歴（Rev.13: 右クリックメニュー `Open URL in Browser` ＋ Preferences ブラウザ指定欄追加）

**旧コード（`youtube_input.cpp` / `foo_fb2k_playsound.rc`: 右クリック 2 項目のみ・ブラウザ指定なし）**:
```cpp
unsigned get_num_items() override { return 2; } // 0: Add YouTube URL, 1: Auto-play on Add
```

**新コード（`config.cpp` / `preferences.cpp` / `youtube_input.cpp`: 3 項目化・URL 3 段階解決・指定/既定ブラウザ起動）**:
```cpp
// config.cpp: cfg_browser_path が空欄なら既定ブラウザ、指定時は該当 EXE で URL 起動
open_url_in_browser(utf8_to_wide(url), get_effective_browser_exe_w());

// youtube_input.cpp: 0: Add YouTube URL from Clipboard / 1: Open URL in Browser / 2: Auto-play on Add
// resolve_track_browser_url(): path -> PURL/COMMENT/WWW/URL/WEBPAGE tags -> cached filename [video_id]
```

---

## 16. 改修履歴（Rev.14: `CPU Core (&h=mask)` 入力仕様刷新 — `0` = All CPU Cores、`1..32` = コア番号、`&h` = 16進ビットマスク、実コア存在チェック）

**旧コード（`config.cpp` / `foo_fb2k_playsound.rc`: 10進数も常にビットマスク扱い・既定 `"2"`）**:
```cpp
cfg_string cfg_affinity_mask(guid_cfg_affinity_mask, "2");
unsigned long long val = std::strtoull(text, &end_ptr, 0); // 11 -> 0xB (CPU #0, #1, #3)
```

**新コード（`config.cpp` / `foo_fb2k_playsound.rc`: `0` = All CPU Cores、`1..32` = Core #N、`&h`/`0x` = 16進マスク、`GetProcessAffinityMask` 存在照合）**:
```cpp
cfg_string cfg_affinity_mask(guid_cfg_affinity_mask, "0");
// 0 -> All CPU Cores (playsound.exe へ GetProcessAffinityMask の実全コアマスクを渡す)
// 1..32 -> 1u << (val - 1) -> "Core #N (0x...)"
// &h... / 0x... -> 16進ビットマスク -> "Cores #... (0x...)"
// 実システムに存在しないコア指定時 -> "All CPU Cores (core not found)" + 全コアへ安全フォールバック
```

---

## 17. 改修履歴（Rev.15: 表示名 `YT-DLP Audio Bridge`・プロファイル `profile\foo_yt-dlp` 統一・Preferences 2段目 `Sync Registry` 移動＆`WebM Cache` ラベル化）

**旧コード（`main.cpp` / `preferences.cpp` / `config.cpp` / `foo_fb2k_playsound.rc`）**:
- 表示名 `foo_yt-dlp`、プロファイル `profile\fb2k-playsound`、`Sync Registry` が 5 段目、`YouTube Direct Integration (yt-dlp nightly auto-updated)` 直下のキャッシュ欄にラベル無し。

**新コード（`main.cpp` / `preferences.cpp` / `output_snd.cpp` / `config.cpp` / `foo_fb2k_playsound.rc`）**:
- 表示名を **`YT-DLP Audio Bridge`**（出力デバイス `YT-DLP Audio Bridge (playsound.exe)`）、プロファイル既定フォルダを **`profile\foo_yt-dlp`**（`tools` / `youtube_cache`）へ統一。
- `Windows Sound Alias Registry`（`Sync Registry`）を 2 段目（`WAV Output Directory` 直下）へ移動し、最下段見出しを **`YouTube`**、1行目を **`WebM Cache:`**（キューバナー `YouTube WebM cache directory (blank = default)`）へ整理。

---

## 18. 改修履歴（Rev.16: 右クリック `YT-DLP ▶` サブメニュー化 ＋ `Save to Above Track's Folder` 実装）

**旧コード（`youtube_input.cpp` / `youtube_manager.cpp`: ルート直下 3 行、保存先は既定 `WebM Cache` 固定）**:
- `youtube_clipboard_contextmenu`: ルート直下に 3 項目を並列配置。
- `run_download_for_id()`: 常に `get_effective_youtube_dir_w()` へ保存。

**新コード（`youtube_input.cpp` / `youtube_manager.cpp` / `config.cpp`）**:
- ルート直下は `Add YouTube URL from Clipboard` と `YT-DLP ▶`（`contextmenu_group_popup_factory`）の 2 行へスリム化し、`YT-DLP ▶` 配下に `Open URL in Browser` / `Auto-play on Add` / `Save to Above Track's Folder`（直上ローカル曲無し時は `FLAG_DISABLED_GRAYED`）を配置。
- `EntryRecord::target_save_dir` を追加し、`cfg_save_to_above_dir` が ON かつ `insert_pos - 1` がローカル実体ファイルならその親フォルダへ保存（不可時は既定 `WebM Cache` へ安全フォールバック、キャッシュ探索は両フォルダ対応）。

---

## 19. 改修履歴（Rev.17: 波形無停止アップグレード競合＆再入クラッシュ修正・長時間動画 ETA 平滑化・セパレーター付き削除 2 コマンド追加）

- **波形アップグレード競合＆再入クラッシュ修正（`output_snd.cpp` / `youtube_manager.cpp`）**:
  - `playlist_execute_default_action` 直後の即時 `playback_seek` を廃止し、`on_playback_new_track(local_handle)` で検知後に `fb2k::inMainThread` へ遅延シーク（`uBugCheck` 再入クラッシュ解消）。
  - `PlayState::Preparing` 中の高速完了を保留して `Playing` 遷移直後に自動発火、`has_cb_track` のガード追加、`add_hint_forced(local_handle, info, stats, true)` による曲長即時確定。
- **長時間動画 ETA パカパカ解消（`youtube_manager.cpp`）**:
  - 進捗更新を `200ms` → `1000ms`（1 Hz）へ抑制し、単調進捗 `%`＋累積経過時間 EMA 平滑化による `[ETA mm:ss NN%]` 表示へ変更。
- **リスト除去＋実ファイル削除 2 コマンド（`guids.h` / `youtube_input.cpp`）**:
  - `YT-DLP ▶` 内に `contextmenu_group_factory` サブグループ（セパレーター）を設け、`Remove & Send to Recycle Bin`（`SHFileOperationW` + `FOF_ALLOWUNDO`）および `Remove & Delete Permanently`（中央確認ダイアログ＋`DeleteFileW`）を複数ファイル対応で実装。`Save to Above Track's Folder` のグレーアウトを解除。

---

## 20. 改修履歴（Rev.18: KISS / DRY / YAGNI に基づく未使用コード削除・重複ヘルパー共通化）

- **YAGNI（未使用関数・冗長処理の削除）**:
  - `wav_renderer.h` / `wav_renderer.cpp` / `tests/test_core.cpp`: 本番コードで未使用だった `read_wav_all_samples_float()`（130行）を削除。
  - `youtube_manager.h` / `youtube_manager.cpp`: 呼び出し元ゼロの `has_valid_above_track_dir_for_active_selection()`・空フック `on_partial_threshold_reached()`・`shutdown()` の重複 `cleanup_temp_head_wavs()` を削除。
- **DRY（重複ロジックの共通化）**:
  - `config.h` / `config.cpp`: `fb2k_location_to_local_native_path_w()` を新設し、`ffmpeg_media_input.cpp`・`youtube_manager.cpp`・`youtube_input.cpp` に重複していた `file://` → Windows ネイティブパス解決＋非ローカルスキーム除外処理を 1 箇所へ統合。
