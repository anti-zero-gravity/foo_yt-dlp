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
  - `guids.h` (全 54 行): Output・Preferences・各 `cfg_var` 用 GUID 定義
  - `resource.h` (全 28 行) / `foo_fb2k_playsound.rc` (全 39 行): Preferences ダイアログリソース定義
  - `config.h` (全 86 行) / `config.cpp` (全 596 行):
    - `L18-L144`: UTF-8/UTF-16 変換・パス正規化・DLL モジュールディレクトリ取得ヘルパー
    - `L145-L201`: `resolve_playsound_exe_path`（設定パス → DLL 直下・親フォルダ同梱 `playsound.exe` 解決）
    - `L202-L322`: `resolve_ffmpeg_exe_path`（設定値 → `tools/` → `Path` → WinGet / Scoop / Choco 自動探索）
    - `L323-L421`: `install_ffmpeg_interactive`（未検出時の確認ダイアログ＆ `winget` / 公式 ZIP 自動導入）
    - `L422-L457`: `format_affinity_summary` / `format_affinity_arg_for_playsound`（10進/16進 CPU マスク解析・既定 `2` フォールバック）
    - `L458-L544`: `read_sound_alias_registry` / `sync_sound_alias_registry`（`Notification.Looping.Call10\.Current` 読み書き・差分更新）
    - `L545-L596`: foobar2000 `cfg_var` 実効パス解決ラッパー群
  - `preferences.cpp` (全 304 行):
    - `L11-L74`: `CFb2kPlaysoundPreferences`（`get_state`, `apply`, `reset`）
    - `L75-L123`: メッセージマップ・`OnInitDialog`（`CDarkModeHooks` 適用・初期値ロード）
    - `L124-L287`: フォルダ/EXE 参照・`ffmpeg` 自動検出/導入・レジストリ即時同期ハンドラ・プレビュー表示更新
    - `L288-L304`: `preferences_page_fb2k_playsound` サービス登録（`Tools > fb2k-snd`）
  - `playsound_runner.h` (全 45 行) / `playsound_runner.cpp` (全 247 行):
    - `L27-L40`: `assign_to_kill_on_close_job`（親異常終了時の孤児プロセス防止 Job Object）
    - `L41-L175`: `PlaysoundRunner::start`（`CREATE_NO_WINDOW` 非表示起動・`WaitForMultipleObjects(INFINITE)` 0% 負荷待機＆停止イベント連動）
    - `L177-L247`: `PlaysoundRunner::stop`（終了直前のみの `NORMAL_PRIORITY_CLASS` 復帰による `IDLE` 終了ハング防止・非ブロッキング回収）/ 状態照会
  - `wav_renderer.h` (全 89 行) / `wav_renderer.cpp` (全 852 行):
    - `L16-L110`: リトライ付き削除・ループ音源判定・Win32 引数クォート・`build_ffmpeg_command_line`
    - `L111-L270`: `render_wav_with_ffmpeg`（キャンセル中断対応 `pcm_s24le` 直接変換プロセス実行）
    - `L272-L543`: `WavExtensible24Header` / `Pcm24WavWriter`（24bit PCM WAV ストリーミング書き出し）
    - `L545-L727`: `dsp_cfg_listener` / `render_via_fb2k_decoder`（fb2k デコード＋アクティブ DSP チェーン通過レンダリング）
    - `L728-L852`: `render_track_to_wav`（FFmpeg 直接ルート・CUE 先頭/区間計算・MKA チャプター/`unpack://` 自動フォールバック統合）
  - `output_snd.cpp` (全 800 行):
    - `L38-L75`: `SharedPlaybackBridge` / `maybe_offer_ffmpeg_install_async`
    - `L77-L201`: `output_snd` 構築/破棄（1曲フルバッファ容量・250ms 低頻度ハートビート）・デバイス列挙（`fb2k-snd (playsound.exe)`）・`hint_source`（シーク直後の同一曲再オープン通知除外）・非ブロッキング通知受信
    - `L204-L403`: `open` / `on_update` / `can_write_samples` / `write` / `get_latency_samples`（1曲一括先読み＋ `playsound.exe` 起動時刻基準の QPC 60/144fps 直接算出クロック・終了コード/経過時間による完奏/タスクキル識別）
    - `L405-L468`: `on_flush`（シーク時の次曲先読み予約リセット）・`on_flush_changing_track`・`on_force_play`・`pause`（バッファ保持再開対応）
    - `L491-L597`: QPC 経過サンプル計算・期待再生長計算・時計開始/凍結ヘルパー・ワーカースレッド合流制御
    - `L599-L695`: `begin_prepare`（非同期 WAV 生成 → レジストリ同期 → `playsound.exe <mask>` 起動＆起動 QPC 記録）
    - `L750-L800`: `playback_bridge_callback`（UI スレッド非ブロッキング `on_playback_new_track` / `on_playback_seek` / `on_playback_stop`）
  - `main.cpp` (全 41 行): `DECLARE_COMPONENT_VERSION`・`VALIDATE_COMPONENT_FILENAME("foo_fb2k_playsound.dll")`・`initquit`
- `build_plugin.ps1` (全 210 行): SDK 静的ライブラリキャッシュビルド＋ `x64` / `x86` 両 DLL ビルド＆ `dist/foo_fb2k_playsound.fb2k-component` パッケージ生成スクリプト
- `tests/test_core.cpp` (全 450 行) / `run_tests.ps1` (全 63 行):
  - `L39-L102`: PE エクスポートテーブル検証ヘルパー
  - `L103-L204`: CPU アフィニティマスク解析・パス解決・隔離レジストリ同期テスト
  - `L205-L336`: `Pcm24WavWriter` バイナリ検証・`ffmpeg` `pcm_s24le` 生成テスト
  - `L337-L450`: `PlaysoundRunner` ライフサイクルおよび `x64` / `x86` `foo_fb2k_playsound.dll` エクスポート・ロード検証
