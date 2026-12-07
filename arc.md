# fb2k-snd Architecture & Context Document (`arc.md`)

## 1. プロジェクト概要・最終目標
- **目的**: 旧 Python 製音楽管理アプリ（`music_manager_app`）で培った高音質再生パイプラインを C++ で刷新し、まずは習作かつ実用プロダクトとして **foobar2000 v2.0+ プラグイン（`foo_fb2k_playsound.dll` / `fb2k-snd`、`x64`・`x86` 両対応）** を構築する。
- **最終目標（一般公開・配布対応）**: 個人環境専用にとどめず、**不特定多数のユーザーへ公開・配布できる汎用 fb2k コンポーネント** とする。
  - 作業ディレクトリ（WAV 書き出し先：RAM ディスク等の任意フォルダ）や外部実行ファイルのパスはハードコードせず、**fb2k の Preferences（設定画面）からユーザーが選択・設定可能** にする。
  - 設定された WAV ファイルパスに合わせて、Windows レジストリのサウンドイベント定義を自動更新する機能を備える。

---

## 2. コア・フィロソフィー（絶対維持する仕組み）
1. **UI は fb2k 標準および既存エコシステムをそのまま活かす**
   - 独自のプレイリスト UI 再発明は行わず、fb2k 本体の高速な UI・ライブラリ・プレイリスト・Waveform Seekbar・DSP（EQ 等）をそのまま利用する。
2. **最高音質ネイティブ再生コア（`playsound.exe`）の厳守**
   - 実音の再生は fb2k 標準の WASAPI / DirectSound 出力ではなく、必ず **24bit PCM WAV (`pcm_s24le`) ファイル（既定名 `image.wav`）を生成した上で、自作ネイティブコア `playsound.exe`（ANSI 専用 API `PlaySoundA` による同期再生）を起動して鳴らす**。
   - `PlaySoundW` ではなく `PlaySoundA` を使用している点を含め、`playsound.exe` 側のネイティブ実装には全て音質上の明確な意図があるため改変・省略しない。
3. **レジストリ連動（サウンドエイリアス即時反映）**
   - 対象キー: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current` の `(既定)` 値（Default 値）
   - 役割: ユーザーがオプションで指定した出力 WAV パス（例: `D:\ramdisk\image.wav`）へ書き換える（レジストリ書き換えは OS 再起動等なしで即時反映されることを確認済み）。
4. **スレッド・CPU アイソレーション環境との共存**
   - 開発者環境では裏で支援アプリ 2 本（スレッド単位で実行 CPU コアを分離する自作アプリ `ATI` 等）が稼働しており、fb2k 本体のスレッドと `playsound.exe` のスレッドは分離可能である（一般公開時も余計な負荷を抑えたクリーンなプロセス・スレッド設計とする）。

---

## 3. プラグイン・アーキテクチャ方針

### 用語整理：「広い範囲でのフック」＝ **「fb2k 標準パイプライン最下流（Output 層 ＋ Playback Callback 層）への統合」**
特定の UI パネル（Waveform のクリックイベント等）だけを個別にフックするのではなく、**fb2k 正規の再生パイプライン（`output` サービスおよび `play_callback`）として統合** する。これにより以下のすべてが自動的に連動する：
- 標準の再生 / 停止 / 次曲 / 前曲ボタン、キーボードショートカット、プレイリストのダブルクリック
- Waveform Seekbar 等の波形クリックシーク、標準シークバー操作
- イコライザー（EQ）等の **DSP チェーン適用後の音声波形** の出力

### 再生・変換の2系統（段階的実装とハイブリッド構成）
`image.wav`（`pcm_s24le`）を生成するルートとして、以下の2系統を見据える：

1. **ルートA：`ffmpeg` ダイレクト変換モード（全フォーマット対応・高速切り出し）**
   - 元ファイル（および CUE / チャプターの開始秒 `-ss`・終了秒 `-to`、またはシーク秒数 `-ss`）を `ffmpeg.exe` に渡して `image.wav`（`pcm_s24le`）を生成し、`playsound.exe` を起動する。
   - fb2k 標準デコーダが未対応の動画・特殊コンテナ等も `ffmpeg` で幅広く再生可能（必要に応じてプレイリスト登録用の薄い `input` スタブを同梱）。
2. **ルートB：fb2k デコード＋DSP（EQ 等）通過後の高速 WAV レンダリングモード**
   - EQ 等の DSP を掛けた音を鳴らしたい場合、`ffmpeg` で元ファイルを直変換すると fb2k 内の DSP をバイパスしてしまう。
   - そのため、fb2k のデコーダ＋アクティブな DSP チェーン（`dsp_manager`）をメモリ／ファイルへ先行高速レンダリングして DSP 適用済みの `image.wav`（`pcm_s24le`）を書き出し、`playsound.exe` で再生する（または上流の未知フォーマット読込に `ffmpeg` を使い、中流の fb2k DSP を通して下流で WAV 化する）。

### シーク・時計同期の仕組み（Phase 2 拡張含む）
- **再生中**: カスタム `output` がオーディオデバイスを占有せず無音で再生時計（カーソル）を進め、`playsound.exe` の実音進行と Waveform / シークバー表示を同期させる（WAV 書き出し完了〜`playsound.exe` 起動まで時計進行を待機させることで目視波形と出音のズレを防ぐ）。
- **シーク発火時**: 再生ボタン操作や Waveform クリック等でシークが発生したら、実行中の `playsound.exe` を即停止 → シーク位置（秒）から始まる残り区間の `image.wav` を再生成 → `playsound.exe` を再起動してその位置から再生を再開する。

---

## 4. 開発フェーズ案（引っ越し後の検討たたき台）
- **Phase 1（最小習作コア）**:
  - Preferences 設定画面（出力ディレクトリ、`playsound.exe` / `ffmpeg.exe` パス設定）＋ レジストリ `Notification.Looping.Call10\.Current` 自動反映
  - 基本再生・停止・完奏時の自動次曲送り（`image.wav` 生成 → `playsound.exe` 起動・終了監視）
- **Phase 2（パイプライン完全統合・シーク・DSP 対応）**:
  - カスタム `output` 統合によるシークバー / Waveform クリックシーク（途中位置からの WAV 再切り出し再生）
  - EQ 等 DSP 適用後ストリームの WAV 書き出し対応
  - CUE / MKA チャプター / `unpack://` (ZIP) 等の境界検証
- **Phase 3（拡張機能・公開整備）**:
  - 必要に応じた未対応拡張子用 `input` 補助や YouTube 連携検討、エラーハンドリング・配布パッケージ（`.fb2k-component`）整備

---

## 5. 参照パス・旧プロジェクト行数マップ（ベタ読み防止用）

### コア・ビルド環境・支援ツール参照パス
- **`playsound.exe` ネイティブコア元ソース・元 Visual Studio プロジェクト**:
  - `Y:\Z\desktop\des\Audio\MCI\ビルド用playsound\ビルド用playsound\修正案.txt`（`core.txt` 元ファイル）
  - `Y:\Z\desktop\des\Audio\MCI\playsound\playsound\playsound.vcxproj`（`Release|Win32` ビルド設定原本）
- **ローカル MSVC / Windows SDK ツールチェーン配置先**:
  - Visual Studio 2022 (MSVC 14.44, `atlmfc` 含む): `W:\tool\VisualStudio\2022Community`
  - Windows 10/11 SDK (`10.0.26100.0` 等): `N:\Program Files (x86)\Windows Kits\10`
- **`playsound.exe` 厳守ビルド条件（`Release|Win32` 準拠）**:
  - 32bit (`x86`, `Machine: 0x014C`) / ANSI (`_MBCS`) / 静的ランタイム (`/MT`)
  - 実行速度優先・全体最適化 (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`, PGO なし) / デバッグ情報なし (`/DEBUG:NONE`)
  - DEP 無効 (`/NXCOMPAT:NO`) / ASLR 無効 (`/DYNAMICBASE:NO`)（`DllCharacteristics: 0x8000`）
  - アフィニティマスク引数: `playsound.exe <mask>`（`strtoul(lpCmdLine, 0, 0)` により 10進・16進両対応、未指定または `0` 時は `CPU#1` = マスク `2` にフォールバック）
- **現行の実行バイナリ・出力先・検証環境（個人環境）**:
  - テスト用 foobar2000 (`x64`, Portable v2.25): `D:\music\foobar2000`
  - ローカル `ffmpeg.exe`: `D:\utility\ffmpeg\bin\ffmpeg.exe`（環境変数 `Path` 登録済み）
  - `Y:\M\playsound\playsound.exe`
  - `Y:\M\playsound\image.wav`
- **サウンドイベント対象レジストリ**:
  - `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`（既定値に出力 WAV フルパスを設定）
- **スレッド分離支援アプリ**:
  - `c:\Users\YK-PC\.gemini\antigravity-ide\scratch\ATI`

### 旧 Python 版ワークスペース（仕様参照用）
ルート: `c:\Users\YK-PC\.gemini\antigravity-ide\scratch\music_manager_app`
※参照時はベタ読みせず、以下の行範囲または `rg -n` でピンポイントに読むこと。

- `SPECIFICATION.md` (`L1-L155`): 旧アプリの全体仕様一覧
- `main.py` (全 3,560 行):
  - `L64-L88`: 定数定義（パス・対応拡張子一覧）
  - `L189-L248`: `get_ape_wav_cache`（APE → WAV キャッシュ処理）
  - `L249-L267`: `PlaybackMonitor`（`playsound.exe` の `SND_SYNC` 終了待機）
  - `L913-L1080`: `get_embedded_chapters`（MKA 等チャプター取得）・`CueParser`
  - `L2610-L2748`: `play_music`（`unpack://` 展開、CUE `-ss`/`-to`、ループ音源 `-t 60`、`ffmpeg` `pcm_s24le` 変換、`playsound.exe` 起動）
  - `L2749-L2937`: `play_youtube`（`fy+` YouTube キャッシュ再生フロー）
  - `L3115-L3131`: `stop_music` / `stop_music_process`（停止制御）
- `archive_utils.py` (`L1-L160`): `unpack://zip|...` 解析と一時展開
- `youtube_utils.py` (`L1-L440`): `yt-dlp` 連携・キャッシュ命名規則

---

## 6. `fb2k-snd` ファイル構成マップ
- `arc.md`: アーキテクチャ・設計背景・ビルド条件・参照マップ
- `spec.md`: 詳細機能仕様書（コア原則・`playsound.exe` 仕様・Preferences/レジストリ・パイプライン/シーク/DSP 仕様・進行ステップ）
- `plan.md`: Phase 1 実装計画書（SDK 構成・ビルド基盤・プラグイン内部モジュール設計）
- `.agents/rules/AGENTS.md`: 常時適用プロジェクト行動規範（`trigger: always_on`）
- `core.txt`: 改修前のオリジナル `playsound` コアコード控え
- `src/playsound.cpp`: アフィニティマスク引数対応版 `playsound` ネイティブコアソース
- `build_playsound.ps1`: 元 `playsound.vcxproj` (`Release|Win32`) 完全準拠のビルド＆PEヘッダ検証スクリプト
- `build/playsound.exe`: ビルド済み 32bit スタンドアロン実行バイナリ
- `sdk/`: 公式 foobar2000 SDK および WTL ヘッダ展開先
- `src/plugin/`: `foo_fb2k_playsound.dll` 用 C++ ソース・リソース一式
  - `stdafx.h` (全 28 行): 共通 Win32 / WTL / foobar2000 SDK ヘッダ
  - `guids.h` (全 144 行): Output・Preferences・各 `cfg_var`（YouTube キャッシュ先・Browser パス・Flying Overlap・`Auto-play on Add`・`Save to Above Track's Folder` 含む）・YouTube / FFmpeg Media Input / `YT-DLP` サブメニュー用 GUID 定義
  - `resource.h` (全 35 行) / `foo_fb2k_playsound.rc` (全 50 行): Preferences ダイアログリソース定義（`332 × 288` DLU 収容・2段目 `Sync Registry`・`YouTube` / `WebM Cache:` / `Browser:` / Flying Overlap 既定 `210` ms 含む）
  - `config.h` (全 108 行) / `config.cpp` (全 785 行):
    - `L18-L148`: UTF-8/UTF-16 変換・パス正規化・DLL モジュールディレクトリ取得ヘルパー
    - `L149-L205`: `resolve_playsound_exe_path`（設定パス → DLL 直下・親フォルダ同梱 `playsound.exe` 解決）
    - `L206-L329`: `resolve_ffmpeg_exe_path`（設定値 → `tools/` → `Path` → WinGet / Scoop / Choco 自動探索）
    - `L330-L475`: `show_centered_messagebox`（`WH_CBT` フックによる親ウィンドウ中央表示）・`install_ffmpeg_interactive`（短い英語確認ダイアログ＆公式 ZIP から `tools\ffmpeg.exe` のみ単体抽出配置）
    - `L476-L540`: `format_affinity_summary` / `format_affinity_arg_for_playsound`（10進/16進 CPU マスク解析・既定 `2` フォールバック）
    - `L541-L625`: `read_sound_alias_registry` / `sync_sound_alias_registry`（`Notification.Looping.Call10\.Current` 読み書き・差分更新）
    - `L626-L720`: foobar2000 `cfg_var` 実効パス解決ラッパー群（`open_url_in_browser`, `get_effective_browser_exe_w`, `get_next_wav_path_w`, `get_effective_youtube_dir_w`, `get_ytdlp_exe_path_w`, `get_effective_flying_overlap_ms` 既定 `210` ms 含む）
  - `preferences.cpp` (全 376 行):
    - `L11-L95`: `CFb2kPlaysoundPreferences`（`get_state`, `apply`, `reset`）
    - `L96-L150`: メッセージマップ・`OnInitDialog`（`CDarkModeHooks` 適用・初期値ロード・Browser 欄キューバナー設定）
    - `L151-L358`: フォルダ/EXE 参照（YouTube Cache Dir・Browser EXE 含む）・`ffmpeg` 自動検出/導入（親ウィンドウ中央ダイアログ）・レジストリ即時同期・プレビュー表示・`ParseFlyingOverlapMs`（既定 `210` ms）
    - `L359-L377`: `preferences_page_fb2k_playsound` サービス登録（`Tools > YT-DLP Audio Bridge`）
  - `playsound_runner.h` (全 45 行) / `playsound_runner.cpp` (全 247 行):
    - `L27-L40`: `assign_to_kill_on_close_job`（親異常終了時の孤児プロセス防止 Job Object）
    - `L41-L175`: `PlaysoundRunner::start`（`CREATE_NO_WINDOW` 非表示起動・`WaitForMultipleObjects(INFINITE)` 0% 負荷待機＆停止イベント連動）
    - `L177-L247`: `PlaysoundRunner::stop`（終了直前のみの `NORMAL_PRIORITY_CLASS` 復帰・`50` ms 上限同期回収＋超過分の非同期回収）/ 状態照会
  - `wav_renderer.h` (全 99 行) / `wav_renderer.cpp` (全 1,302 行):
    - `L16-L110`: リトライ付き削除（1000ms 上限）・ループ音源判定・Win32 引数クォート・`build_ffmpeg_command_line`
    - `L111-L410`: `render_wav_with_ffmpeg`（`bInheritHandles=FALSE`）・`read_wav_duration_seconds`・`read_wav_all_samples_float`（16/24bit PCM 一括 float 読取）
    - `L411-L690`: `WavExtensible24Header` / `Pcm24WavWriter`（24bit PCM WAV ストリーミング書き出し）
    - `L691-L876`: `dsp_cfg_listener` / `render_via_fb2k_decoder`（fb2k デコード＋アクティブ DSP チェーン通過レンダリング）
    - `L877-L1088`: `render_youtube_early_head_to_wav`（`yt-dlp -o - | ffmpeg -t 20.000` 20秒早出し WAV 生成；`image.wav` のみ出力）
    - `L1089-L1302`: `render_track_to_wav`（YouTube キャッシュ即再生／20秒早出し分岐・FFmpeg 直接ルート・CUE 先頭/区間計算・MKA チャプター/`unpack://` 自動フォールバック統合）
  - `youtube_utils.h` (全 62 行) / `youtube_utils.cpp` (全 781 行):
    - `L90-L340`: UTF-8 サロゲートペア対応軽量 JSON パーサ（`JsonParser`）
    - `L345-L505`: URL 判定・仮クエリ URL（`is_yt_query_placeholder_url` / `extract_yt_query_token`）・動画 ID 抽出・クリップボード複数 URL 抽出
    - `L506-L625`: サニタイズ・`{m}m{ss}s` 時間整形・`{YYMMDD_HHMMSS}_[{id}]...` キャッシュファイル名構築
    - `L626-L781`: キャッシュディレクトリ走査（`][` 必須判定による中間名除外）・`Sleeping`/`ETA`（100%完了行 `00:00` 含む）行パーサ・`parse_ytdlp_flat_json`
  - `youtube_manager.h` (全 174 行) / `youtube_manager.cpp` (全 1,701 行):
    - `L75-L195`: ライフサイクル（`on_init_main_thread`/`shutdown`・旧 `.head20_*.wav` 残骸自動掃除）・直上ローカルフォルダ解決ヘルパー・子プロセス追跡
    - `L196-L328`: `run_ytdlp_capture`（`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 厳格継承パイプ実行）
    - `L329-L535`: `yt-dlp` nightly 自動取得/起動時更新・URL 展開・`try_get_cached_local_file`（直上フォルダ＋既定キャッシュ両対応）・`has_valid_above_track_dir_for_active_selection`
    - `L536-L960`: 早出しストリームリース管理・再生優先クローラー（`target_save_dir` 対応・`.staging_` 一時出力名・リトライ付き `MoveFileExW` 最終リネーム・完了時ヒント更新）
    - `L961-L1300`: 動的メタ情報生成・`push_live_info_hint_async`・`replace_playlist_items_async`（再生中 `yt+` トラックのローカル `.webm` 無停止アップグレード連動）・起動時復元・`wait_for_local_file`（20ms 応答周期）
    - `L1301-L1701`: 0ms `[QUERYING]` 行即時挿入・選択曲直前挿入・`Save to Above Track's Folder` 解決＆フォールバック・`Auto-play on Add` 自動再生・仮行非同期展開置換
  - `youtube_input.cpp` (全 749 行):
    - `L16-L49`: クリップボード UTF-8 読取・追加トリガ（選択曲直前挿入統一）
    - `L52-L206`: `youtube_input`（キャッシュ済み委譲／再生中ダミー無音供給／未キャッシュ非再生スキャン即拒否）
    - `L209-L262`: `youtube_playlist_loader`（0ms `[QUERYING]` 仮行返却＋非同期展開）
    - `L265-L295`: `youtube_link_resolver`（HTTP 403 時フォールバック）
    - `L298-L749`: `File` メニュー（3 項目）＋右クリックルート `Add YouTube URL from Clipboard` ＋ `YT-DLP ▶` サブメニュー（`Open URL in Browser` / `Auto-play on Add` / `Save to Above Track's Folder` ＋セパレーター下 `Remove & Send to Recycle Bin` / `Remove & Delete Permanently` 複数ファイル対応）
  - `ffmpeg_media_input.h` (全 34 行) / `ffmpeg_media_input.cpp` (全 602 行):
    - `L118-L145`: `is_ffmpeg_media_extension`（`.ts`, `.m2ts`, `.avi`, `.flv`, `.mov`, `.wmv`, `.vob`, `.rmvb` 等の非標準コンテナ判定）
    - `L147-L295`: `parse_ffmpeg_probe_stderr` / `probe_media_with_ffmpeg`（`ffmpeg -i` ヘッダプローブ解析）
    - `L314-L602`: `ffmpeg_media_input`（`input_singletrack_factory_t`・`ffmpeg -f f32le pipe:1` リアルタイム PCM 供給・端数バイト保護・シーク対応）
  - `output_snd.cpp` (全 1,219 行):
    - `L38-L96`: `move_file_replace_with_retry` / `SharedPlaybackBridge` / `maybe_offer_ffmpeg_install_async`
    - `L97-L250`: `output_snd` 構築/破棄・デバイス列挙（`YT-DLP Audio Bridge (playsound.exe)`）・`hint_source`・非ブロッキング通知受信・`arm_seamless_upgrade`
    - `L251-L610`: `open` / `on_update`（無停止アップグレード初回シーク吸収・独立タイマーによる 20秒ハンドオフでの 2本目 `playsound.exe` 起動）/ `can_write_samples` / `write` / `get_latency_samples`
    - `L611-L700`: `on_flush`・`on_flush_changing_track`（無停止アップグレード時の `playsound.exe` / `m_seam_thread` 維持ガード）・`on_force_play`・`pause`
    - `L730-L975`: QPC 経過サンプル計算・時計開始/凍結・`start_seam_prepare_async`（20秒到達前に後半 WAV で `image.wav` を事前書換待機＋ミリ秒精度ウェイクアップ）
    - `L976-L1085`: `begin_prepare`（非同期 WAV 生成・20秒早出し判定 → レジストリ同期 → `playsound.exe <mask>` 起動）
    - `L1160-L1219`: `playback_bridge_callback`・`shutdown_active_output_on_quit`・`arm_seamless_local_track_upgrade`
  - `main.cpp` (全 45 行): `DECLARE_COMPONENT_VERSION("YT-DLP Audio Bridge", "0.2.0", ...)`・`VALIDATE_COMPONENT_FILENAME("foo_yt-dlp.dll")`・`initquit`（`YoutubeManager` 起動/終了連携）
- `build_plugin.ps1` (全 214 行): SDK 静的ライブラリキャッシュビルド＋ `x64` / `x86` 両 `foo_yt-dlp.dll` ビルド＆ `dist/foo_yt-dlp.fb2k-component` パッケージ生成スクリプト
- `tests/test_core.cpp` (全 641 行) / `run_tests.ps1` (全 65 行):
  - `L39-L102`: PE エクスポートテーブル検証ヘルパー
  - `L103-L204`: CPU アフィニティマスク解析・パス解決・隔離レジストリ同期テスト
  - `L205-L336`: `Pcm24WavWriter` バイナリ検証・`ffmpeg` `pcm_s24le` 生成テスト
  - `L337-L641`: `PlaysoundRunner` ライフサイクル、`youtube_utils`、`ffmpeg_media_input`（拡張子判定・MPEG-TS プローブ解析・既定 210ms）、および `x64`/`x86` `foo_yt-dlp.dll` エクスポート・ロード検証

## 6. 将来メモ：コンポーネント更新配信（`Get updates` 対応方針）
- `foo_yt-dlp.fb2k-component`（x86 ルート＋`x64/` マルチアーキテクチャ構成、`VALIDATE_COMPONENT_FILENAME("foo_yt-dlp.dll")`、`DECLARE_COMPONENT_VERSION`）は既に foobar2000 公式パッケージ規格に準拠済み。
- コンポーネント本体のアップデート配信については、今後以下の**どちらか**で対応予定：
  1. **foobar2000.org 公式コンポーネントリポジトリへ登録**し、foobar2000 標準の `Preferences > Components > Get updates` に乗せる。
  2. **GitHub Releases API（`releases/latest`）をプラグイン側から独自照会**し、新バージョン検知時に通知・ダウンロードページを開く仕組みを実装する。
