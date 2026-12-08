[English](spec.md) | [日本語](spec_ja.md)

# yt-dlp Audio Bridge (`foo_yt-dlp`) 仕様書

## 1. 概要と基本設計

### 1.1 対象環境・コンポーネント構成
- **コンポーネント名**: `yt-dlp Audio Bridge`（DLL / パッケージ名：`foo_yt-dlp.dll` / `foo_yt-dlp.fb2k-component`）
- **対象バージョン・アーキテクチャ**: **foobar2000 v2.0 以上**（`x64` / `x86` 両対応パッケージ。同梱する外部再生用 `playsound.exe` は 32bit バイナリ固定）
- **設定画面**: `Preferences > Tools > yt-dlp Audio Bridge`
- **オプション出力デバイス**: `yt-dlp Audio Bridge (playsound.exe)`（通常の foobar2000 出力を使う場合は選択不要）
- **データフォルダ**: `<foobar2000 プロファイル>\foo_yt-dlp\`
  - `tools\`（`yt-dlp.exe` / `ffmpeg.exe`）
  - `youtube_cache\`（ローカルキャッシュの既定フォルダ）
- **汎用設計**: 特定環境へのパス固定を排し、Preferences 設定と Windows サウンドエイリアス自動設定（`Sync Registry`）を備える。

### 1.2 基本原則
1. **UI は fb2k 標準および既存プラグイン資産をそのまま使う**
   - カスタム UI パネルの再発明は行わず、プレイリスト・ライブラリ・検索・シークバー・EQ 等の DSP はすべて fb2k 標準および既存プラグインをそのまま活かす。
2. **独立プロセス再生ブリッジ（`playsound.exe`）の仕様維持**
   - オプションの `playsound.exe` 出力デバイスを使用する場合、fb2k 内蔵の WASAPI / DirectSound 出力を使わず、**24bit PCM WAV（`pcm_s24le`、既定名 `image.wav`）を書き出した上で、独立プロセス `playsound.exe` を起動して鳴らす**。
   - 初回利用時および WAV 出力ディレクトリ変更時は、Preferences 画面の **`Sync Registry`** ボタンを押して Windows サウンドエイリアス（`Notification.Looping.Call10\.Current`）へ出力 `image.wav` のパスを反映させる。
   - `playsound.exe` が Unicode 版 `PlaySoundW` ではなく **ANSI 専用 API `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC)`** を呼び出している点、およびプロセス／スレッド優先度・ブースト制御の順序と値は既存の動作確認済み実装を維持するため改変・省略しない。
3. **CPU コア分離ツールとの併用**
   - スレッド単位で実行 CPU コアを分離する支援ツール（`AudioThreadIsolator` 等）を併用する環境では、fb2k 本体のスレッドと `playsound.exe` のスレッドを別コアへ分離できる。
   - これにより、fb2k 本体が裏で無音再生状態（シークバーの進行や DSP 処理等）を動かしていても、`playsound.exe` 側の再生処理と CPU コア競合を起こさずに並走できる。

---

## 2. YouTube 連携・ローカルキャッシュ再生仕様

`foo_youtube` 等の外部コンポーネントに依存せず、`foo_yt-dlp.dll` 自体が `yt-dlp.exe`（nightly）を直接制御して YouTube 音声のローカルキャッシュ再生・早出し再生・進捗表示を行う（キャッシュファイルは自動削除されないため、ユーザー管理のもと随時削除する）。

### 2.1 `yt-dlp.exe`（nightly）自動管理
- データフォルダ（`<foobar2000 プロファイル>\foo_yt-dlp\tools\yt-dlp.exe`）の `yt-dlp.exe` を使用する（手動パス設定は不要）。
- 初回起動時に自動取得し、以降は foobar2000 起動時にバックグラウンド（`CREATE_NO_WINDOW`）で **`yt-dlp.exe -U --update-to nightly`** を自動実行して最新状態を維持する。

### 2.2 Preferences / メニュー設定項目
1. **YouTube Cache Directory（`WebM Cache`）**: ローカルキャッシュ用フォルダ（空欄時の既定は `<profile>\foo_yt-dlp\youtube_cache`、任意フォルダへ変更可能）。
2. **Flying Overlap (ms)**: 20秒先行分割再生における後半 WAV への先行切り替え時間（既定 **`210` ms**、範囲 `0–1000` ms）。
3. **Auto-play on Add**（チェック付きトグル、既定 **ON**）: `File` メニューおよびプレイリスト右クリックの `yt-dlp ▶` サブメニューに配置し、ON 時は URL 追加と同時に自動で再生を開始する。
4. **Open URL in Browser**: プレイリスト右クリックの `yt-dlp ▶` サブメニュー先頭に配置（ルート直下は `Add YouTube URL from Clipboard` と `yt-dlp ▶` の 2 行のみ）。選択中トラックの URL を指定ブラウザ（Preferences の `Browser` 欄が空欄の場合は Windows 既定ブラウザ）で開く（URL なし曲はグレーアウト）。
5. **リスト除去＋キャッシュ削除（複数ファイル対応、`yt-dlp ▶` 内セパレーター下に配置）**:
   - **`Remove & Send to Recycle Bin`**: 選択中の複数トラックをプレイリストから除去し、キャッシュファイルを Windows ごみ箱へ一括移動（再生中トラックを含む場合は先に停止）。
   - **`Remove & Delete Permanently`**: 確認ダイアログ承認後にプレイリストから除去し、キャッシュファイルを完全削除（再生中トラックを含む場合は先に停止）。
6. **`ffmpeg.exe` 自動導入**: Preferences の `Auto / Install` ボタンまたは未検出時ダイアログで、親ウィンドウ中央へ確認ダイアログ（導入先ディレクトリおよび約 200MB+ 容量を明示）を表示し、承認時のみ公式 essentials ZIP から **`tools\ffmpeg.exe` のみ**を抽出配置する。

### 2.3 URL 追加経路・進捗表示・再生優先クローラー
- **競合コンポーネント**: `foo_youtube` とは YouTube URL の処理が競合するため併用不可。
- **URL 追加の 3 経路と挿入位置**:
  1. ブラウザからの URL ドラッグ＆ドロップ
  2. `File > Add location...`（`Ctrl+U`）
  3. **`File > Add YouTube URL from Clipboard`**（`Preferences > Keyboard Shortcuts` で `Ctrl+V` 等へ割当可）および **プレイリスト右クリックメニュー `Add YouTube URL from Clipboard`**: いずれもトラック選択中は**選択範囲の最初のトラックの直前**へ挿入（先頭トラック選択時は一番上 `index 0` へ挿入）、未選択時はプレイリスト末尾へ挿入。
- **0ms 即時プレイリスト表示**:
  - 上記 3 経路のいずれでも操作直後（0ms）に **`[QUERYING] Saving query...`** 行をプレイリストへ挿入して受付完了を即座に示す。
  - `Auto-play on Add` が ON の単体動画 URL 追加時は事前のメタデータ事前照会を省略して直ちに再生を開始する。
- **単体 / プレイリスト展開ルール**:
  - `watch?v=<id>&list=<list>` のように `v=` を含む URL は **その 1 曲のみ** を追加する（`--no-playlist`）。
  - `/playlist?list=<list>` 形式の URL はプレイリスト内の全動画を展開し、仮行を全曲に置き換えたうえで `Auto-play on Add` が ON なら先頭曲を自動再生する。
  - 未キャッシュ動画は独自スキーム **`yt+https://www.youtube.com/watch?v=<video_id>`** として仮登録する。
- **リアルタイム進捗表示（`TITLE` 先頭）**:
  - 追加直後・クエリ展開中: **`[QUERYING] Saving query...`**
  - キュー順番待ち中: **`[QUEUE] 曲名`**
  - 処理着手・解析中: **`[WAIT] 曲名`**
  - サイト側要求のスリープ中: **`[WAIT5] 曲名`** → **`[WAIT4] 曲名`** → … → **`[WAIT1] 曲名`**
  - 取得中（1 秒周期で平滑化 ETA を算出）: **`[ETA mm:ss NN%] 曲名`**（完了時は `[ETA 00:00 100%]`）
  - 失敗時: **`[ERROR] 曲名`**
- **再生優先クローラーとキャッシュ再利用**:
  - プレイリスト挿入完了後からバックグラウンドのクローラー（通常 1 本）が順次キャッシュを作成する。
  - 20秒早出し再生中の動画は同時二重取得を回避し、先頭 20 秒準備の完了直後に最優先で本体キャッシュを開始する（別曲へ切り替え時は同時最大 3 本まで並行対応）。
  - 対象ディレクトリ内に該当 `video_id` のキャッシュ済みファイルが存在する場合は再取得せず即座にローカルファイルとして読み込み・再生する。

### 2.4 キャッシュ管理と完了時置換
- **キャッシュ配置**: `<YouTube Cache Directory>` 直下へフラット配置する（自動削除されないため、不要なキャッシュは右クリックメニュー等からユーザー管理のもと随時削除する）。
- **完了時置換**:
  - `youtube_cache` フォルダ内には一時 WAV ファイルを出力しない。取得中の中間ファイルは先頭ドット付きのステージング名（`.staging_...`）とし、完了後のファイルのみをキャッシュ済みとして扱うことで再生スレッドとのロック競合を防ぐ。
  - キャッシュ完了後、プレイリスト上の仮項目をローカルキャッシュファイル（`file://...`）へ自動差し替えする。差し替え対象が現在再生中であっても、外部再生プロセスを止めずに無停止で `Now Playing` をローカルファイル側へ切り替える。

### 2.5 20秒先行分割再生（早出し再生）と `Flying Overlap (ms)`
- 未キャッシュ動画の再生開始時、`yt-dlp` の出力を `ffmpeg` へパイプ直結し、先頭 **20 秒分** の `image.wav` のみを先行生成して 1 本目の `playsound.exe` で即再生開始する（20 秒未満の短い動画は 1 本目で自然終了）。
- 20 秒再生中に裏でキャッシュ作成と 20 秒以降の残り区間 WAV 生成を完了させ、**20 秒到達より前に `image.wav` を後半 WAV へ書き換えて待機**する。
- 第 1 セグメント終了の **`Flying Overlap (ms)`（既定 `210` ms、範囲 `0–1000` ms）手前** で、1 本目の `playsound.exe` を強制終了せず自然終了に任せたまま **2 本目の `playsound.exe` を起動して再生時計を引き継ぐ**（強制終了は停止・一時停止・シーク・曲変更・終了時のみ）。
- 繋ぎ目に無音ギャップが出る場合は `Flying Overlap (ms)` を増やし、音が重なる場合は減らして調整する。なお、外部プロセスの起動時間は OS スケジューリングや負荷状況に左右され制御不能（アンコントローラブル）であるため、仕組み上、完全なシームレス（サンプル単位のギャップレス）は達成できない。

---

## 3. FFmpeg による動画・各種メディアファイルの音声再生

- **できること**: 設定画面から `ffmpeg.exe` を導入しておくと、foobar2000 標準では開けない動画・放送ファイル（`.ts`, `.m2ts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.mov`, `.rmvb` 等）の音声トラックをそのままプレイリストへ追加して再生できる。
- **標準形式への影響なし**: `mp3`, `flac`, `wav`, `mp4`, `mkv`, `webm` などの foobar2000 標準対応形式は従来どおり標準デコーダに任せ、本機能は横取りしない。
- **シーク・DSP に対応**: 曲長や音声情報を自動で読み取り、通常の foobar2000 出力時はもちろん、**外部プレイヤー（`playsound.exe`）による WAV 再生時においても**、シーク操作や EQ などの DSP プラグインを通常の音楽ファイルと同様に利用できる（`ffmpeg.exe` 未導入時や音声トラックを含まないファイルは対象外となる）。

---

## 4. オプション機能：外部プレイヤー（`playsound.exe`）出力ブリッジ

### 4.1 Preferences（設定画面）とレジストリ連動
1. **WAV Output Directory**: `image.wav` を出力するフォルダパス（RAM ディスク等の任意ディレクトリを選択可能）。
2. **実行ファイルパスと `ffmpeg.exe` 自動検出・自動導入**:
   - `playsound.exe`: 既定はプラグイン同梱の 32bit `playsound.exe` を自動参照し、任意パスへの変更も可能。
   - `ffmpeg.exe`: 設定値 → プラグインデータフォルダ → 環境変数 `Path` → WinGet 標準配置先の順で自動検出する。未検出時は確認ダイアログ経由で自動導入または手動参照が可能。
3. **CPU コア設定（`CPU Core (&h=mask)`）**: `0`（既定）＝ `All CPU Cores`（`GetProcessAffinityMask` で取得した実行環境の実全コアマスクを `playsound.exe` へ渡す）、`1〜32` ＝ 1 始まりの単一コア番号（`Core #N`）、`&h`（または `0x`）付き ＝ 16 進ビットマスク。実環境に存在しないコア指定時は `All CPU Cores (core not found)` と表示し全コアへ安全フォールバックする。
4. **変換・DSP モード設定**: `FFmpeg Direct`（直接変換）と `foobar2000 Decoder + Active DSP Chain`（EQ 等の DSP 通過後レンダリング）を選択可能。
5. **システムサウンド・レジストリの同期（`Sync Registry`）**:
   - **キー**: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`
   - **値**: `(既定)`（`REG_SZ`）に出力 WAV ファイルのフルパス（例: `C:\path\to\image.wav`）を設定する。
   - **挙動**: Windows 再起動やログオフなしで即時反映される。初回設定時および出力先変更時は Preferences の **`Sync Registry`** ボタンを押して反映する。

### 4.2 パイプライン統合範囲（Output 層 ＋ Playback Callback 層）
fb2k 標準再生パイプラインの最下流（カスタム `output` サービスおよび `play_callback`）として統合するため、以下の標準操作がそのまま動作する：
- 再生 / 停止 / 一時停止 / 次曲 / 前曲、プレイリストのダブルクリック、キーボードショートカット、Playback Order（リピート・シャッフル）
- シークバー操作および波形プラグインからのクリックシーク
- EQ（イコライザー）等の DSP プラグインを通した音声再生

### 4.3 24bit WAV（`pcm_s24le`）生成の 2 ルート
1. **`ffmpeg` ダイレクト変換ルート**
   - 基本コマンド相当: `ffmpeg.exe -y [-ss <開始秒>] [-to <終了秒>] -i "<入力パス>" [-t 60] -vn -acodec pcm_s24le "<出力image.wav>"`
   - 区間・特殊対応:
     - CUE シート / MKA・MKV 内蔵チャプター: トラック開始秒（`-ss`）・終了秒（`-to`）を指定して該当トラック分のみ切り出す。
     - ループ音源（`.spc`, `.vgm`, `.vgz` 等）: 終了時間未定時はデフォルト制限（`-t 60`）を付与。
     - アーカイブ内音源（`unpack://zip|...`）: 一時展開またはストリーム渡しで対応。
2. **fb2k デコード＋DSP（EQ 等）通過レンダリングルート**
   - fb2k のデコード＋アクティブ DSP チェーンを通過した PCM ストリームを先行レンダリングして `pcm_s24le` の `image.wav` を書き出し、`playsound.exe` に渡す。

### 4.4 再生・停止・シーク・時計同期の動作遷移
1. **トラック再生開始**: 実行中の `playsound.exe` を停止し、新トラックの `image.wav` を生成後、非表示プロセスとして `playsound.exe <mask>` を起動する（終了待機は `WaitForSingleObject` で CPU 負荷 0%）。カスタム `output` はオーディオデバイスを開かず無音で再生時計を進め、UI カーソルと同期させる。
2. **シーク操作**: 目標秒数 `t` を受信したら実行中の `playsound.exe` を即停止し、`t`（CUE 等のオフセットがある場合は `start + t`）から終端までの残り区間のみを `image.wav` として再生成して再起動する。
3. **停止 / 一時停止**: 停止時は `playsound.exe` を終了する。一時停止時はプロセスを止め、再開時は停止位置 `t` からのシーク切り出しと同じ手順で再開する。
4. **完奏と次曲遷移**: `playsound.exe` の自然終了を検知して fb2k 標準の Playback Order に従い次曲（またはリピート）へ進む。
5. **分割再生時のセグメント切替と `Flying Overlap (ms)`**: 20秒先行分割再生（2.5 参照）の前半→後半切替では、`playsound.exe` 起動時のプロセス生成・WAV 読み込み遅延を見込んで **`Flying Overlap (ms)`**（既定 `210` ms、範囲 `0–1000` ms）手前で次プロセスを先行起動する。無音ギャップが出る場合は値を増やし、音が重なる場合は値を減らして調整する。なお、外部プロセス起動に要する時間は OS スケジューリングや負荷状況に左右され制御不能（アンコントローラブル）であるため、仕組み上、完全なシームレス（サンプル単位のギャップレス）は達成できない。

---

## 5. `playsound.exe` スタンドアロン仕様

### 5.1 動作・引数仕様（`src/playsound.cpp` 全 22 行）
- **エントリポイント**: `int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)`
- **CPU アフィニティマスク引数**:
  - `DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2);`
  - 第 1 引数として **10 進数**（例: `playsound.exe 2048`）または **16 進数**（例: `playsound.exe 0x800`）を受け取る（`CPU#0` = `1` 〜 `CPU#31` = `0x80000000`、複数コアのビット OR 対応）。
  - 引数省略時または `0` 指定時は `CPU#0` を避けた **`CPU#1`（マスク値 `2` = `1 << 1`、0 始まり基準）** にフォールバックする。
- **優先度・I/O モード設定順序（固定）**:
  1. `SetProcessAffinityMask(hProcess, m ? m : 2);`
  2. `SetProcessPriorityBoost(hProcess, TRUE);`（プロセス優先度ブースト無効化）
  3. `SetThreadPriority(hThread, THREAD_PRIORITY_IDLE);`（スレッド CPU 優先度：アイドル）
  4. `SetThreadPriorityBoost(hThread, TRUE);`（スレッド優先度ブースト無効化）
  5. `SetPriorityClass(hProcess, PROCESS_MODE_BACKGROUND_BEGIN);`（プロセス I/O 優先度：バックグラウンド）
  6. `SetThreadPriority(hThread, THREAD_MODE_BACKGROUND_BEGIN);`（スレッド I/O 優先度：バックグラウンド）
  7. `sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC);`（完奏まで同期ブロック待機し、再生終了＝プロセス終了 `return 0`）

### 5.2 ビルド条件
- **ターゲット**: 32bit (`Win32` / `x86`)（PE `Machine: 0x014C`）
- **文字セット**: ANSI / マルチバイト (`_MBCS`)（`UNICODE` / `_UNICODE` 非定義）
- **ランタイム**: 静的リンク (`/MT`)（外部 VC++ 再頒布ランタイム不要。依存 DLL は `WINMM.dll` と `KERNEL32.dll` の 2 つのみ）
- **最適化**: 実行速度優先・プログラム全体最適化 (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`)、PGO なし、`/Os` なし、デバッグ情報なし (`/DEBUG:NONE`)、`/OPT:REF /OPT:ICF`
- **セキュリティフラグ**: ASLR 無効 (`/DYNAMICBASE:NO`)、DEP 無効 (`/NXCOMPAT:NO`)（PE `DllCharacteristics: 0x8000`）
