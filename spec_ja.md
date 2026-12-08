[English](spec.md) | [日本語](spec_ja.md)

# fb2k-snd 仕様書 (`spec_ja.md`)

## 1. 背景と設計フィロソフィー

### 1.1 背景と最終目標
- 旧 Python 製アプリ（`music_manager_app`：PyQt6 ベース、約 3,560 行）は起動や UI 描画にもっさり感があったため、C++ ネイティブ実装へ移行する。
- まず習作かつ実用プロダクトとして **foobar2000 (fb2k) コンポーネント（`fb2k-snd` / DLL 名 `foo_fb2k_playsound.dll` / パッケージ名 `foo_fb2k_playsound.fb2k-component`）** を開発する。
- **対象バージョン・アーキテクチャ**: **foobar2000 v2.0 以上** を対象とし、単一 C++ ソースから **`x64`（64bit 先行検証）および `x86`（32bit）の両対応パッケージ** を生成する（同梱・外部起動する `playsound.exe` は厳守条件通り 32bit バイナリ固定）。
- **最終目標は不特定多数への一般公開・配布** であり、特定環境へのパス固定を排し、オプション設定とレジストリ自動設定を備えた汎用プラグインとする。

### 1.2 絶対維持するコア原則
1. **UI は fb2k 標準および既存プラグイン資産をそのまま使う**
   - カスタム UI パネルの再発明は行わない。プレイリスト・ライブラリ・検索・Waveform Seekbar・EQ 等の DSP はすべて fb2k 標準および既存プラグインをそのまま活かす。
2. **独立プロセス再生ブリッジ（`playsound.exe`）の仕様維持**
   - 実音出力には fb2k 内蔵の WASAPI / DirectSound 出力を使わず、必ず **24bit PCM WAV（`pcm_s24le`、既定名 `image.wav`）を書き出した上で、独立プロセス `playsound.exe` を起動して鳴らす**。
   - `playsound.exe` が Unicode 版 `PlaySoundW` ではなく **ANSI 専用 API `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC)`** を呼び出している点、およびプロセス／スレッド優先度・ブースト制御の順序と値は既存の動作確認済み実装を維持するため、一切改変・省略しない。
3. **CPU アイソレーション環境（ATI 等）との共存**
   - 開発者環境では裏で支援アプリ 2 本（スレッド単位で実行 CPU コアを分離する自作アプリ `ATI` 等）が常駐しており、fb2k 本体のスレッドと `playsound.exe` のスレッドは別コアに分離される。
   - そのため、fb2k 本体が裏で無音再生状態（シークバーや Waveform カーソルの進行、DSP 処理等）を動かしていても `playsound.exe` 側の再生処理と CPU コア競合を起こさずに並走できる。

---

## 2. `playsound.exe` スタンドアロンコア仕様（実装・ビルド完了済み）

### 2.1 動作・引数仕様（`src/playsound.cpp` 全 22 行）
- **エントリポイント**: `int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)`
- **CPU アフィニティマスク引数**:
  - `DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2);`
  - 第 1 引数として **10 進数**（例: `playsound.exe 2048`）または **16 進数**（例: `playsound.exe 0x800`）を受け取る（32bit 符号なしのため `CPU#0` = `1` 〜 `CPU#31` = `2147483648` / `0x80000000`、および複数コアのビット OR に対応）。
  - 引数省略時（単体ダブルクリック起動等）または `0` 指定時は、OS 割り込みの多い `CPU#0` を避けた **`CPU#1`（マスク値 `2` = `1 << 1`、0 始まり基準）** にフォールバックする。
- **優先度・I/O モード設定順序（固定）**:
  1. `SetProcessAffinityMask(hProcess, m ? m : 2);`
  2. `SetProcessPriorityBoost(hProcess, TRUE);`（優先度ブースト無効化）
  3. `SetThreadPriority(hThread, THREAD_PRIORITY_IDLE);`（スレッド CPU 優先度：アイドル）
  4. `SetThreadPriorityBoost(hThread, TRUE);`
  5. `SetPriorityClass(hProcess, PROCESS_MODE_BACKGROUND_BEGIN);`（プロセス I/O 優先度：バックグラウンド最低）
  6. `SetThreadPriority(hThread, THREAD_MODE_BACKGROUND_BEGIN);`（スレッド I/O 優先度：バックグラウンド最低）
  7. `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC);`（完奏まで同期ブロック待機し、再生終了＝プロセス終了 `return 0`）

### 2.2 厳守ビルド条件（元 `playsound.vcxproj` `Release|Win32` 完全準拠）
- **ターゲット**: **32bit (`Win32` / `x86`)**（PE `Machine: 0x014C`）
- **文字セット**: **ANSI / マルチバイト (`_MBCS`)**（`UNICODE` / `_UNICODE` 非定義）
- **ランタイム**: **静的リンク (`/MT`)**（外部 VC++ 再頒布ランタイム不要。依存 DLL は `WINMM.dll` と `KERNEL32.dll` の 2 つのみ）
- **最適化**: **実行速度優先・プログラム全体最適化 (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`)**、PGO なし、サイズ圧縮 (`/Os`) なし、デバッグ情報なし (`/DEBUG:NONE`)、`/OPT:REF /OPT:ICF`
- **セキュリティフラグ**: **ASLR 無効 (`/DYNAMICBASE:NO`)**、**DEP 無効 (`/NXCOMPAT:NO`)**（PE `DllCharacteristics: 0x8000`）
- **ツールチェーン（ローカル環境）**:
  - MSVC: `W:\tool\VisualStudio\2022Community`（MSVC 14.44、`atlmfc` 同梱）
  - Windows SDK: `N:\Program Files (x86)\Windows Kits\10`（`10.0.26100.0`）

---

## 3. fb2k プラグイン本体（`fb2k-snd`）機能仕様

### 3.1 Preferences（設定画面）とレジストリ連動
一般公開向けに、ハードコードされたパスを持たず Preferences 画面で以下を設定可能とする：
1. **WAV 作業ディレクトリ**: `image.wav` を出力するフォルダパス（RAM ディスク等の任意ディレクトリを選択可能）。
2. **実行ファイルパスと `ffmpeg.exe` 自動検出・自動導入**:
   - `playsound.exe`: 既定はプラグイン（`.fb2k-component`）同梱の 32bit `playsound.exe` を自動参照し、任意パスへの変更も可能とする。
   - `ffmpeg.exe`: 設定値 → プラグイン管理フォルダ → 環境変数 `Path` → WinGet 標準配置先の順で自動検出する。未検出時はユーザーへ確認ダイアログを表示し、承認された場合は自動取得（`winget` または公式リリースビルド取得）してパスを自動設定できる機能（および手動参照ボタン）を備える。
3. **CPU コア設定（`CPU Core (&h=mask)`）**: `0`（既定）＝ `All CPU Cores`（`GetProcessAffinityMask` で取得した実行環境の実全コアマスクを `playsound.exe` へ渡す）、`1〜32` ＝ 1 始まりの単一コア番号（`Core #N`）、`&h`（または `0x`）付き ＝ 16 進ビットマスク。実環境に存在しないコア指定時は `All CPU Cores (core not found)` と表示し全コアへ安全フォールバックする。
4. **変換・DSP モード設定**: `ffmpeg` 直接変換を優先するか、fb2k の DSP（EQ 等）通過後ストリームのレンダリングを有効にするかの設定（必要に応じて切替または自動判定）。
5. **システムサウンド・レジストリの自動書き換え**:
   - **キー**: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`
   - **値**: `(既定)`（Default 値、`REG_SZ`）に出力 WAV ファイルのフルパス（例: `Y:\M\playsound\image.wav`）を設定する。
   - **挙動**: 値の変更は Windows 再起動やログオフなしで即時反映されることを確認済み。設定保存時および再生開始前のパス検証時に自動反映する。

### 3.2 パイプライン統合範囲（Output 層 ＋ Playback Callback 層）
特定の UI パネルだけを個別フックするのではなく、**fb2k 標準再生パイプラインの最下流（カスタム `output` サービスおよび `play_callback`）** として統合する。これにより以下の全操作が共通動作する：
- fb2k 標準の再生 / 停止 / 一時停止 / 次曲 / 前曲ボタン、プレイリストのダブルクリック、キーボードショートカット、リピート・シャッフル順制御
- Waveform Seekbar 等の波形クリックによるシーク、標準シークバー操作
- EQ（イコライザー）等の DSP プラグインを通した音声波形の再生

### 3.3 24bit WAV（`pcm_s24le`）生成の 2 ルート
1. **`ffmpeg` ダイレクト変換ルート（全フォーマット対応・区間切り出し）**
   - 基本コマンド相当: `ffmpeg.exe -y [-ss <開始秒>] [-to <終了秒>] -i "<入力パス>" [-t 60] -vn -acodec pcm_s24le "<出力image.wav>"`
   - 特徴: `ffmpeg` が対応するあらゆる音声・動画フォーマットを再生可能。
   - 区間・特殊対応（旧 Python 版から継承）:
     - CUE シート / MKA・MKV 内蔵チャプター: トラック開始秒（`-ss`）・終了秒（`-to`）を指定して該当トラック分のみ切り出す。
     - APE キャッシュ（任意）: 単一 `.ape`＋CUE の場合、必要に応じて WAV キャッシュを併用可能。
     - ループ音源（`.spc`, `.vgm`, `.vgz` 等）: 終了時間未定時はデフォルト制限（例: `-t 60`）を付与。
     - アーカイブ内音源（`unpack://zip|...`）: 一時展開またはストリーム渡しで対応。
     - fb2k 未対応の動画拡張子等（`.m2ts`, `.avi`, `.wmv` 等）: プレイリスト登録で弾かれないよう、必要に応じて薄い `input` スタブを同梱する。
2. **fb2k デコード＋DSP（EQ 等）通過レンダリングルート**
   - `ffmpeg` で元ファイルを直接 WAV 化すると fb2k 内の DSP（EQ 等）を素通りするため、DSP 適用後の波形を鳴らす場合は fb2k のデコード＋アクティブ DSP チェーンを通過した PCM ストリームを高速先行レンダリングして `pcm_s24le` の `image.wav` を書き出し、`playsound.exe` に渡す（上流で未知フォーマットを `ffmpeg` 読込補助すれば全フォーマット＋DSP 適用も両立可能）。

### 3.4 再生・停止・シーク・時計同期の動作遷移
1. **トラック再生開始**
   - 実行中の `playsound.exe` があれば停止し、出力先の旧 `image.wav` を更新して新トラックの `image.wav`（`pcm_s24le`）を生成する。
   - 生成完了後、非表示プロセスとして `playsound.exe <mask>` を起動し、監視ワーカースレッドが `WaitForSingleObject(hProcess, INFINITE)` で終了を待機する（待機中の CPU 負荷 0%）。
   - カスタム `output` はオーディオデバイスを一切開かず無音で再生時計を進め、`playsound.exe` の実際の再生開始タイミングと Waveform / シークバーのカーソル進行を同期させる。
2. **シーク操作（Waveform 波形クリック / シークバー移動）**
   - シークイベント（トラック内目標秒数 `t`）を受信したら、実行中の `playsound.exe` を即停止する。
   - シーク位置 `t`（CUE 等で元ファイル内オフセット `start` がある場合は `start + t`）からトラック終端までの残り区間のみを `image.wav` として高速切り出し再生成する。
   - 生成完了と同時に `playsound.exe <mask>` を再起動し、その位置から再生と時計進行を再開する。
3. **手動停止 / 一時停止**
   - 停止時: `playsound.exe` プロセスを終了させ、待機スレッドを閉じる。
   - 一時停止（Pause）→ 再開（Unpause）時: 一時停止時点で `playsound.exe` を止め、再開時は停止していた秒数 `t` からのシーク切り出しと同じ手順で再開可能。
4. **完奏と次曲遷移**
   - `playsound.exe` が最後まで鳴り切って自然終了したことを検知（または無音 `output` の終端到達と同期）し、fb2k 標準の Playback Order に従って次曲（またはリピート）へ進む。

---

## 4. 実装ステップ（進行状況）
1. **ターゲット fb2k 環境（確定済み）**: foobar2000 v2.0 以上、`x64` 先行検証（テスト環境: `D:\music\foobar2000` ポータブル版 v2.25）＋ `x86` 両対応ビルド。
2. **foobar2000 SDK の配置**: 公式最新 `SDK-2026-12-03.7z`（および必要に応じた WTL ヘッダ）を `sdk/` へ展開し、コマンドライン両対応ビルドスクリプト `build_plugin.ps1` を構築。
3. **Phase 1 実装（実装・ビルド完了済み）**:
   - Preferences 画面（出力フォルダ・パス・CPU マスク設定・変換モード・`ffmpeg.exe` 自動検出/導入）＋ レジストリ `Notification.Looping.Call10\.Current` 更新処理
   - カスタム `output`（`fb2k-snd (playsound.exe)` 出力デバイス）＋ 基本の WAV 生成（`ffmpeg` 直接変換＋fb2k デコーダ/DSP ルート基盤）→ `playsound.exe <mask>` 起動・停止・シーク・一時停止・完奏順送りパイプライン
   - `x64` / `x86` 両対応ビルド（`build/x64/foo_fb2k_playsound.dll`, `build/x86/foo_fb2k_playsound.dll`）および `dist/foo_fb2k_playsound.fb2k-component` パッケージ生成
4. **Phase 2 実装**:
   - シークバー / Waveform クリックシーク（途中位置からの WAV 再切り出し再生）の高精度化および EQ 等 DSP 通過レンダリング対応、CUE / チャプター / アーカイブ等の境界検証

---

## 5. YouTube 直接連携・20秒先行分割再生仕様（`fb2k-playsound` Phase A / Phase B）

`foo_youtube` 等の外部コンポーネントに依存せず、`foo_fb2k_playsound.dll` 自体が `yt-dlp.exe`（nightly）を直接制御してローカル保存・早出し再生・進捗表示を行う。

### 5.1 名称・管理フォルダの統一
- プロジェクト名は `fb2k-snd`、プラグイン名・UI 表示名・プロファイル内管理フォルダ名は **`fb2k-playsound`** に統一する。
  - Preferences ページ / Output デバイス名: `Tools > fb2k-playsound`（ダイアログ寸法 `332 × 288` DLU 固定）/ `fb2k-playsound (playsound.exe)`
  - プロファイル内管理フォルダ: `<profile>\fb2k-playsound\`
    - `tools\yt-dlp.exe`（nightly 版）
    - `youtube_cache\`（YouTube 音声の既定保存先）

### 5.2 `yt-dlp.exe`（nightly）管理
- プラグイン管理フォルダ（`<profile>\foo_yt-dlp\tools\yt-dlp.exe`）の `yt-dlp.exe` を使用する（UI 設定オプションは設けない）。
- foobar2000 起動時にバックグラウンド（`CREATE_NO_WINDOW`）で **`yt-dlp.exe -U --update-to nightly`** を自動実行し、常に最新状態を維持する。

### 5.3 Preferences / メニュー設定項目
1. **YouTube Cache Directory（`WebM Cache`）**: ダウンロードした音声ファイルの保存先フォルダ（空欄時の既定は `<profile>\foo_yt-dlp\youtube_cache`、任意フォルダへ変更可能）。
2. **Flying Overlap (ms)**: 20秒先行分割再生における後半 WAV への先行切り替え時間（既定 **`210` ms**、範囲 `0–1000` ms）。
3. **Auto-play on Add**（チェック付きトグル、既定 **ON**）: `File` メニューおよびプレイリスト右クリックの `YT-DLP ▶` サブメニューに配置し、ON 時は URL 追加と同時に自動で再生（20秒早出し再生）を開始する。
4. **Save to Above Track's Folder**（チェック付きトグル、既定 **OFF**）: `File` メニューおよびプレイリスト右クリックの `YT-DLP ▶` サブメニューに配置（常に切替可能）。ON 時は挿入位置の直上トラック（`insert_pos - 1`）がローカル実体ファイルであれば、その親フォルダへダウンロード音声を保存する（二重ダウンロード防止のため直上フォルダ＋既定 `WebM Cache` の両方を探索）。先頭行（`index 0`）等で直上ローカルフォルダが存在しない場合は既定 `WebM Cache` フォルダへ安全フォールバックする。
5. **Open URL in Browser**: プレイリスト右クリックの `YT-DLP ▶` サブメニュー先頭に配置（ルート直下は `Add YouTube URL from Clipboard` と `YT-DLP ▶` の 2 行のみ）。選択中トラックの URL（パス → 埋め込みタグ `PURL`/`COMMENT`/`WWW`/`URL`/`WEBPAGE` → キャッシュファイル名 `[video_id]` の順で解決）を指定ブラウザ（Preferences の `Browser` 欄が空欄の場合は Windows 既定ブラウザ）で開く（URL なし曲はグレーアウト）。
6. **リスト除去＋実ファイル削除（複数ファイル対応、`YT-DLP ▶` 内セパレーター下に配置）**:
   - **`Remove & Send to Recycle Bin`**: 選択中の複数トラックをプレイリストから除去し、ローカル実ファイルを Windows ごみ箱へ一括移動（再生中トラックを含む場合は先に停止）。
   - **`Remove & Delete Permanently`**: 確認ダイアログ承認後にプレイリストから除去し、ローカル実ファイルを完全削除（再生中トラックを含む場合は先に停止）。
7. **`ffmpeg.exe` 自動導入**: Preferences の `Auto / Install` ボタンまたは未検出時ダイアログで、親ウィンドウ（Preferences 等）中央へ短い英語の確認ダイアログ（導入先ディレクトリおよび約 200MB+ 容量を明示）を表示し、承認時のみ公式 essentials ZIP から **`tools\ffmpeg.exe` のみ**を抽出配置する。

### 5.4 URL 追加経路・0ms 即時表示・進捗遷移・再生優先クローラー
- **競合コンポーネント**: `foo_youtube` とは YouTube URL の処理が競合するため併用不可（公開時も無効化・削除を案内）。
- **URL 追加の 3 経路と挿入位置**:
  1. ブラウザからの URL ドラッグ＆ドロップ（`youtube_playlist_loader` の `text/html` インターセプト ＋ HTTP 403 時フォールバック用 `youtube_link_resolver`）
  2. `File > Add location...`（`Ctrl+U`）
  3. **`File > Add YouTube URL from Clipboard`**（ショートカット経由含む）および **プレイリスト右クリックメニュー `Add YouTube URL from Clipboard`**: いずれもトラック選択中は**選択範囲の最初のトラックの直前**へ挿入（先頭トラック選択時はプレイリスト先頭 `index 0` へ挿入）、未選択時はプレイリスト末尾へ挿入。
- **0ms 即時プレイリスト表示（保存クエリ進行中）**:
  - 上記 3 経路のいずれでも操作直後（0ms）にまず **`[QUERYING] Saving query...`** 行をプレイリストへ1行挿入して受付完了を即座に示す。
  - `Auto-play on Add` が ON の単体動画 URL 追加時は事前の `yt-dlp -J` 二重起動を省略して直ちに 20秒早出し再生を開始する。
- **単体 / プレイリスト展開ルール**:
  - `watch?v=<id>&list=<list>` のように `v=` を含む URL は **その 1 曲のみ** を追加する（`--no-playlist`）。
  - `/playlist?list=<list>` 形式の URL は `yt-dlp -J --flat-playlist --no-warnings` で全動画を展開し、仮行を全曲に置き換えたうえで `Auto-play on Add` が ON なら先頭曲を自動再生する。
  - 未キャッシュ動画は独自スキーム **`yt+https://www.youtube.com/watch?v=<video_id>`**（展開中仮行は `yt+https://www.youtube.com/yt_query?q=<token>`）として仮登録し、`youtube_input`（単曲 `input`）が引き受ける。
- **リアルタイム進捗表示（`TITLE` 先頭）**:
  - 追加直後・クエリ展開中: **`[QUERYING] Saving query...`**
  - キュー順番待ち中: **`[QUEUE] 曲名`**
  - 処理着手・JSON/JS 解析中（秒数なし）: **`[WAIT] 曲名`**
  - サイト側要求のスリープ中（`[download] Sleeping X.XX seconds...`）: **`[WAIT5] 曲名`** → **`[WAIT4] 曲名`** → … → **`[WAIT1] 曲名`**
  - ダウンロード中（`yt-dlp --newline` の `%` と経過時間から 1 秒周期で平滑化 ETA を算出）: **`[ETA mm:ss NN%] 曲名`**（100% 完了時は `[ETA 00:00 100%]`）
  - 失敗時: **`[ERROR] 曲名`**
  - `t_filestats` タイムスタンプ更新＋`metadb_io::dispatch_refresh` により、非再生中でもリアルタイムで画面再描画する。
- **再生優先クローラー**:
  - プレイリスト挿入完了後からバックグラウンドのクローラー（通常 1 本）が順次ダウンロードを実行する。
  - 20秒早出し再生中の `video_id` はストリームリースにより同時二重叩きを回避し、20秒 WAV 完了直後に最優先で全量保存を開始する（別曲へ切り替え時は同時最大 3 本まで並行対応）。
- **既存キャッシュヒット時**:
  - 保存先ディレクトリ内に該当 `video_id` の完了済み音声ファイル（`[<video_id>]` または旧形式 `<video_id>[`）が存在する場合は再ダウンロードせず即座にローカルファイル（`file://...`）として登録・再生する。

### 5.5 保存形式・ファイル命名規則・タグ仕様・Waveform Minibar 連動
- **保存先**: `<YouTube Cache Directory>` 直下へフラット保存（後のプレイリスト再編成と矛盾させないためサブフォルダ分けしない）。
- **ファイル名形式**:
  - **`{YYMMDD_HHMMSS}_[{video_id}][{uploader}][{title}][{m}m{ss}s][{acodec}][{asr}][{abr}].<ext>`**
  - `{YYMMDD_HHMMSS}`: ダウンロード時刻（2桁年）。Explorer 上でドロップ・DL 順に並ぶように先頭に配置。
  - `[{m}m{ss}s]`: 再生時間（1時間以上でも `h` 表記は使わず `86m12s` のように総分数で表す）。
  - `.<ext>`: `yt-dlp -f bestaudio` の元コンテナ拡張子（`.webm`, `.m4a` 等）。
- **埋め込みタグ（`--add-metadata --parse-metadata "uploader:%(album)s" --ffmpeg-location ...`）**:
  - `TITLE`: 動画タイトル（`title`）
  - `ARTIST`: チャンネル名（`uploader`）
  - `ALBUM`: チャンネル名（`uploader`）
  - `DATE`: 投稿日（`YYYYMMDD`）
  - `COMMENT` / `PURL`: 動画 URL
- **完了時置換と Waveform Minibar / Spectrum Analyzer 連動**:
  - `youtube_cache` フォルダ内には一時 WAV ファイル（`.head20_*.wav` 等）を一切出力しない。ダウンロード中の中間ファイルは先頭ドット付きのステージング名（`.staging_...`）とし、リネーム完了後の正式命名ファイル（`][` を含む）のみをキャッシュ完了品として扱うことで、早出し再生の後半準備スレッドとのロック競合を防ぐ。
  - 未キャッシュ状態の `yt+https://...` に対する再生以外の波形スキャン呼び出し（`input_flag_playback` なし）はダミー無音を返さず即座に例外で拒否し、`minibar.db` への無音キャッシュ汚染を防ぐ。
  - ダウンロード完了後、ローカルファイルのタグ・長さを同期的に `metadb` へ取り込んだうえで `playlist_manager::playlist_replace_item` でローカル実体ファイル（`file://...`）へ差し替え、選択・フォーカス通知を再発火する。
  - 差し替え対象の `video_id` が `yt+https://...` として現在再生中である場合、`output_snd` 側で無停止アップグレード（`arm_seamless_local_track_upgrade`）をセットしたうえで `playlist_execute_default_action` ＋現在位置への `playback_seek` を実行する。`output_snd` はこの切替に伴う `on_flush_changing_track` / `on_flush` / シーク通知を吸収して稼働中の `playsound.exe` および 20 秒後半準備スレッドを維持したまま、foobar2000 側の `Now Playing` のみを実ローカル `.webm` ファイルへ切り替える（これにより Waveform Minibar の高速ネイティブ波形描画および Enhanced Spectrum Analyzer の実音声デコードが即座に開始される）。

### 5.6 段階実装（Phase A / Phase B — 両フェーズ実装済み）
- **Phase A**: 上記 5.1〜5.5（URL 追加 3 経路・0ms `[QUERYING]` 表示・`[QUEUE]`/`[WAIT]`/`[WAITn]`/`[ETA mm:ss]` 遷移・`yt-dlp` nightly 自動更新・再生優先クローラー・完了即ローカル置換＆波形自動更新・Preferences / メニュートグル）。
- **Phase B（20秒先行分割再生 / 早出し再生）**:
  - 未キャッシュ動画の再生開始時、`yt-dlp -f bestaudio --no-playlist -o -` の標準出力を `ffmpeg -i pipe:0 [-ss <offset>] -t 20.000 -vn -acodec pcm_s24le` へパイプ直結（`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` による単一ハンドル継承）し、先頭 **20 秒分** の `image.wav` のみを先行生成して 1 本目 `playsound.exe` で即再生開始する（20 秒未満の短い動画は 1 本目で自然終了）。
  - 20 秒再生中に裏で全量キャッシュ保存（`.webm` 等）と `offset + 20s` 以降の残り区間 WAV 生成を完了させ、**20 秒到達より前に `image.wav` を後半 WAV へ書き換えて待機**する。
  - 第 1 セグメント終了の **Flying Overlap（既定 `210` ms）手前** 時点では、1 本目の `playsound.exe` を強制終了せず自然終了（exit code 0）に任せたまま、**2 本目の `playsound.exe` を起動して QPC 時計を引き継ぐのみ**とする（`playsound.exe` の強制終了は停止・一時停止・シーク・曲変更・終了時のみ）。

---

## 6. コンポーネント名称（`YT-DLP Audio Bridge` / `foo_yt-dlp`）および FFmpeg メディア音声デコーダ（`ffmpeg_media_input`）
- **コンポーネント名・配布パッケージ**: 画面表示名 **`YT-DLP Audio Bridge`**（Components 一覧・Preferences `Tools > YT-DLP Audio Bridge`・出力デバイス名 `YT-DLP Audio Bridge (playsound.exe)`）、DLL / パッケージ名 **`foo_yt-dlp.dll` / `dist/foo_yt-dlp.fb2k-component`**、プロファイル内データフォルダ **`<profile>\foo_yt-dlp`**（`youtube_cache` / `tools`）へ統一。
- **FFmpeg メディア音声デコーダ（`ffmpeg_media_input`）**:
  - foobar2000 標準デコーダが非対応の動画・放送コンテナ拡張子（`.ts`, `.m2ts`, `.mts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.asf`, `.mov`, `.m4v`, `.3gp`, `.ogv`, `.rm`, `.rmvb`, `.mxf`, `.wtv`, `.dvr-ms`, `.nut` 等）を引き受ける単曲 `input` サービス（`mp3`/`flac`/`wav`/`mp4`/`mkv`/`webm` 等の標準形式は横取りしない）。
  - `open()` / `get_info()` で `ffmpeg.exe -nostdin -hide_banner -i <path>` によるヘッダプローブを行い、曲長・音声コーデック・サンプリングレート・チャンネル数・ビットレート・メタデータを取得（音声ストリーム無しや `ffmpeg.exe` 未導入時は `exception_io_unsupported_format`）。
  - `decode_run()` / `decode_seek()` で `ffmpeg.exe [-ss <pos>] -i <path> -vn -f f32le pipe:1` から実音声 float32 PCM を供給し、`WAV Render Mode`（`FFmpeg Direct` / `foobar2000 Decoder + Active DSP Chain`）のどちらでもシーク・Waveform Minibar・Spectrum Analyzer・DSP 適用が動作する。
