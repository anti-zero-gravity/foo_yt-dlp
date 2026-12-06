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
