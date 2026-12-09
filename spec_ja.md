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

### 1.2 独立プロセス再生（`playsound.exe`）と CPU コア分離
- オプションの `playsound.exe` 出力デバイスを使用する場合、fb2k 内蔵の WASAPI / DirectSound 出力を使わず、**24bit PCM WAV（`pcm_s24le`、`image.wav`）を書き出した上で、UI（ウィンドウ）を持たない独立プロセス `playsound.exe` 経由で Windows 3.1 時代から続くレガシー WinMM API（`sndPlaySoundA`）を呼び出して再生する**。
- プラグインから直接 `sndPlaySoundA` を叩かず独立プロセスへ分離している理由は、Process Lasso などのアフィニティ管理ツールを用いて fb2k 本体と再生プロセスそのものである `playsound.exe` を別々の CPU コアへ分離できるようにするためであり、これに合わせて Preferences に `CPU Core` 設定を設けている。
- これにより、Chromium が音声出力（`AudioService`）を専用の子プロセスへ隔離するのと同様のプロセス分離構成を実現しつつ、Windows の Job Object（`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`）連携により foobar2000 終了時には `playsound.exe` も確実に終了する設計となっている。
- さらに高度な構成として、スレッド単位で CPU コアを分離する支援ツール（[AudioThreadIsolator](https://github.com/anti-zero-gravity/AudioThreadIsolator)）も併用可能であり、併用時は fb2k 本体へオーディオ再生用ではない CPU コア番号を指定する。
- 初回利用時および WAV 出力ディレクトリ変更時は、Preferences 画面の **`Sync Registry`** ボタンを押して Windows サウンドエイリアス（`Notification.Looping.Call10\.Current`）へ出力 `image.wav` のパスを反映させる。

---

## 2. YouTube 連携・ローカルキャッシュ再生仕様

> **ご注意**: `foo_youtube` 等の YouTube 連携コンポーネントとは URL 処理が競合するため、併用しないでください。

`foo_yt-dlp.dll` は `yt-dlp.exe`（nightly）へ URL を渡し、`bestaudio` オプションで取得した音声キャッシュ（`ffmpeg.exe` 利用可能時はサムネイル埋め込みの `.opus` / `.m4a`、`[<abr>kbps][<asr>k(<format_id>)].<ext>` 形式）をプレイリストへ登録します。このキャッシュファイルは自動削除されないため、ユーザー管理のもと随時削除してください。

### 2.1 `yt-dlp.exe`（nightly）自動管理
- データフォルダ（`<foobar2000 プロファイル>\foo_yt-dlp\tools\yt-dlp.exe`）の `yt-dlp.exe` を使用する（手動パス設定は不要）。
- 初回起動時に自動取得し、以降は foobar2000 起動時にバックグラウンド（`CREATE_NO_WINDOW`）で **`yt-dlp.exe -U --update-to nightly`** を自動実行して最新状態を維持する。

### 2.2 Preferences / メニュー設定項目
1. **YouTube Cache Directory（`WebM Cache`）**: ローカルキャッシュ用フォルダ（空欄時の既定は `<profile>\foo_yt-dlp\youtube_cache`、任意フォルダへ変更可能）。
2. **Auto-play on Add**（チェック付きトグル、既定 **ON**）: `File` メニューおよびプレイリスト右クリックの `yt-dlp ▶` サブメニューに配置し、ON 時は URL 追加と同時に自動で再生を開始する。
3. **Open URL in Browser**: プレイリスト右クリックの `yt-dlp ▶` サブメニュー先頭に配置（ルート直下は `Add YouTube URL from Clipboard` と `yt-dlp ▶` の 2 行のみ）。選択中トラックの URL を指定ブラウザ（Preferences の `Browser` 欄が空欄の場合は Windows 既定ブラウザ）で開く（URL なし曲はグレーアウト）。
4. **リスト除去＋キャッシュ削除（複数ファイル対応、`yt-dlp ▶` 内セパレーター下に配置）**:
   - **`Remove & Send to Recycle Bin`**: 選択中の複数トラックをプレイリストから除去し、キャッシュファイルを Windows ごみ箱へ一括移動（再生中トラックを含む場合は先に停止）。
   - **`Remove & Delete Permanently`**: 確認ダイアログ承認後にプレイリストから除去し、キャッシュファイルを完全削除（再生中トラックを含む場合は先に停止）。
5. **`ffmpeg.exe` 自動導入**: Preferences の `Auto / Install` ボタンまたは未検出時ダイアログで、親ウィンドウ中央へ確認ダイアログ（導入先ディレクトリおよび約 200MB+ 容量を明示）を表示し、承認時のみ公式 essentials ZIP から **`tools\ffmpeg.exe` のみ**を抽出配置する。

### 2.3 URL の追加方法と再生・進捗の見方
- **URL の追加方法（3 通り）**:
  1. ブラウザからプレイリストへ URL をドラッグ＆ドロップ
  2. `File > Add location...`（`Ctrl+U`）
  3. `File > Add YouTube URL from Clipboard`（推奨） またはプレイリスト右クリックの `Add YouTube URL from Clipboard`（`Preferences > Keyboard Shortcuts` で `Ctrl+V` 等へ割り当て可能）
  - プレイリスト上で曲を選択している場合は**選択中の曲の直前**（一番上の曲を選択中なら先頭）へ挿入され、未選択の場合は末尾へ追加されます。
- **単体動画とプレイリストの扱い**:
  - 動画ページの URL（`watch?v=...` を含む URL）は、URL にプレイリスト情報が付いていても**その 1 曲のみ**を追加します。
  - プレイリスト専用 URL（`/playlist?list=...`）を追加すると、含まれる全曲がプレイリストへ展開されます（`Auto-play on Add` が ON なら先頭曲から自動で再生が始まります）。
- **プレイリスト上の進捗表示**:
  - URL を追加するとすぐに `[QUERYING] Saving query...` と表示され、処理状況に応じて曲名の先頭表示が切り替わります：
    - `[QUERYING]`：URL の確認・プレイリスト展開中
    - `[QUEUE]`：処理の順番待ち中
    - `[WAIT]` / `[WAIT5]`〜`[WAIT1]`：解析中、またはサイト側の待機カウントダウン中
    - `[ETA mm:ss NN%]`：キャッシュ取得中（残り目安時間と進捗率）
    - `[ERROR]`：取得失敗
- **バックグラウンド処理とキャッシュの再利用**:
  - 複数曲を追加した場合も、今再生したい曲を優先しながら裏で順番にキャッシュを準備します。
  - すでにキャッシュ済みの動画 URL を再度追加した場合は、再取得せずそのままローカルのキャッシュファイルからすぐ再生されます。

### 2.4 キャッシュ管理と配置先
- **既定のキャッシュ先**: 既定では `WebM Cache` で指定したフォルダ（空欄時は `<foobar2000 プロファイル>\foo_yt-dlp\youtube_cache`）直下にキャッシュが作成されます。自動削除はされないため、不要になったキャッシュは右クリックメニュー（`Remove & Send to Recycle Bin` / `Remove & Delete Permanently`）等からご自身の管理下で随時削除してください。
- **キャッシュ配置先の補助オプション**: 右クリックメニュー（`yt-dlp ▶`）には、挿入位置の直上にあるローカル曲と同じフォルダへ一時キャッシュを配置する切替オプション（既定 OFF、直上にローカルファイルが無い場合は自動で既定キャッシュフォルダへフォールバック）も用意されています。
- **再生開始のタイミング**: 通常の foobar2000 出力（WASAPI / DirectSound 等）使用時は、未キャッシュ動画のキャッシュ準備が完了したタイミングで自動的にローカルキャッシュへ切り替わり、実音声の再生が始まります（キャッシュ完了を待たずに先頭 20 秒から先行再生する機能は、第 4 節の `playsound.exe` 出力ブリッジ使用時限定です）。

---

## 3. FFmpeg による動画・各種メディアファイルの音声再生

- **できること**: 設定画面から `ffmpeg.exe` を導入しておくと、foobar2000 標準では開けない動画・放送ファイル（`.ts`, `.m2ts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.mov`, `.rmvb` 等）の音声トラックをそのままプレイリストへ追加して再生できる。
- **標準形式への影響なし**: `mp3`, `flac`, `wav`, `mp4`, `mkv`, `webm` などの foobar2000 標準対応形式は従来どおり標準デコーダに任せ、本機能は横取りしない。
- **シーク・DSP に対応**: 曲長や音声情報を自動で読み取り、通常の foobar2000 出力時はもちろん、**外部プレイヤー（`playsound.exe`）による WAV 再生時においても**、シーク操作や EQ などの DSP プラグインを通常の音楽ファイルと同様に利用できる（`ffmpeg.exe` 未導入時や音声トラックを含まないファイルは対象外となる）。

---

## 4. オプション機能：外部プレイヤー（`playsound.exe`）出力ブリッジ

### 4.1 Preferences（設定画面）とレジストリ連動
- **`Seekbar Delay (ms)`**: `0–999` ms（空欄時 `0` ms）の遅延設定。ネットワークオーディオ再生時のラグに合わせて、foobar2000 側の仮想再生クロック開始を遅らせる。
- **`image.wav` 最大バッファ長**: x64 版は最大 360 分（21600 秒）、x86 版は最大 120 分（7200 秒）。
1. **WAV Output Directory**: `image.wav` を出力するフォルダパス（再生用ストレージにこだわりたいユーザー向けに、HDD・SSD・RAM ディスクなど任意のドライブ／ディレクトリを選択可能）。
2. **実行ファイルパスと `ffmpeg.exe` 自動検出・自動導入**:
   - `playsound.exe`: 既定はプラグイン同梱の 32bit `playsound.exe` を自動参照し、任意パスへの変更も可能。
   - `ffmpeg.exe`: 設定値 → プラグインデータフォルダ → 環境変数 `Path` → WinGet 標準配置先の順で自動検出する。未検出時は確認ダイアログ経由で自動導入または手動参照が可能。
3. **CPU コア設定（`CPU Core (&h=mask)`）**: `0`（既定）＝ `All CPU Cores`（`GetProcessAffinityMask` で取得した実行環境の実全コアマスクを `playsound.exe` へ渡す）、`1〜32` ＝ 1 始まりの単一コア番号（`Core #N`）、`&h`（または `0x`）付き ＝ 16 進ビットマスク。実環境に存在しないコア指定時は `All CPU Cores (core not found)` と表示し全コアへ安全フォールバックする。
4. **変換・DSP モード設定**: `FFmpeg Direct`（直接変換）と `foobar2000 Decoder + Active DSP Chain`（EQ 等の DSP 通過後レンダリング）を選択可能。
5. **システムサウンド・レジストリの同期（`Sync Registry`）**:
   - **キー**: `HKEY_CURRENT_USER\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`
   - **値**: `(既定)`（`REG_SZ`）に出力 WAV ファイルのフルパス（例: `C:\path\to\image.wav`）を設定する。
   - **挙動**: Windows 再起動やログオフなしで即時反映される。初回設定時および出力先変更時は Preferences の **`Sync Registry`** ボタンを押して反映する。
6. **Flying Overlap (ms)**: 20秒先行分割再生（4.4 参照）における後半 WAV への先行起動時間（既定 **`210` ms**、範囲 `0–1000` ms）。

### 4.2 24bit WAV（`pcm_s24le`）生成の 2 ルート
1. **`ffmpeg` ダイレクト変換ルート**
   - 基本コマンド相当: `ffmpeg.exe -y [-ss <開始秒>] [-to <終了秒>] -i "<入力パス>" [-t 60] -vn -acodec pcm_s24le "<出力image.wav>"`
   - 区間・特殊対応:
     - CUE シート / MKA・MKV 内蔵チャプター: トラック開始秒（`-ss`）・終了秒（`-to`）を指定して該当トラック分のみ切り出す。
     - ループ音源（`.spc`, `.vgm`, `.vgz` 等）: 終了時間未定時はデフォルト制限（`-t 60`）を付与。
     - アーカイブ内音源（`unpack://zip|...`）: 一時展開またはストリーム渡しで対応。
     - **※いずれの方式でも展開や WAV 変換の処理時間が掛かるため、再生開始やシーク操作時に数秒ほど音が鳴らずに待機（ホールド）することがありますが、仕様です。**
2. **fb2k デコード＋DSP（EQ 等）通過レンダリングルート**
   - fb2k のデコード＋アクティブ DSP チェーンを通過した PCM ストリームを先行レンダリングして `pcm_s24le` の `image.wav` を書き出し、`playsound.exe` に渡す。

### 4.3 再生・停止・シーク・時計同期の動作遷移
1. **トラック再生開始**: 実行中の `playsound.exe` を停止し、新トラックの `image.wav` を生成後、CPU コア設定を渡して `playsound.exe` 経由で OS のサウンド再生 API（`sndPlaySoundA`）を呼び出す（終了待機は `WaitForSingleObject` で CPU 負荷 0%）。カスタム `output` はオーディオデバイスを開かず無音で再生時計を進め、UI カーソルと同期させる。
2. **シーク操作**: 目標秒数 `t` を受信したら実行中の `playsound.exe` を即停止し、`t`（CUE 等のオフセットがある場合は `start + t`）から終端までの残り区間のみを `image.wav` として再生成して再度呼び出す。
3. **停止 / 一時停止**: 停止時は `playsound.exe` を終了する。一時停止時はプロセスを止め、再開時は停止位置 `t` からのシーク切り出しと同じ手順で再開する。
4. **完奏と次曲遷移**: `playsound.exe` の自然終了を検知して fb2k 標準の Playback Order に従い次曲（またはリピート）へ進む。

### 4.4 20秒先行分割再生と `Flying Overlap (ms)`（`playsound.exe` 出力使用時限定）
- 未キャッシュの YouTube 動画を `playsound.exe` 出力で再生する場合、全キャッシュ完了を待たずに先頭 **20 秒分** の `image.wav` のみを先行生成して 1 本目の `playsound.exe` で即再生を開始する（20 秒未満の短い動画は 1 本目で自然終了）。
- 先頭 20 秒を再生している間に裏でキャッシュ作成と 20 秒以降の残り区間 WAV 生成を完了させ、20 秒到達前に `image.wav` を後半 WAV へ書き換えて待機する（キャッシュ完了後は再生を止めずにプレイリスト項目をローカルファイルへ切り替える）。
- 第 1 セグメント終了の **`Flying Overlap (ms)`（既定 `210` ms、範囲 `0–1000` ms）手前** で、1 本目の `playsound.exe` を強制終了せず自然終了に任せたまま 2 本目の `playsound.exe` を先行起動して再生時計を引き継ぐ（強制終了は停止・一時停止・シーク・曲変更・終了時のみ）。
- 繋ぎ目に無音ギャップが出る場合は `Flying Overlap (ms)` を増やし、音が重なる場合は減らして調整する。なお、外部プロセスの起動に要する時間は OS スケジューリングや負荷状況に左右され制御不能（アンコントローラブル）であるため、仕組み上、完全なシームレス（サンプル単位のギャップレス）は達成できない。

---

## 5. `playsound.exe` スタンドアロン仕様

### 5.1 動作・引数仕様（`src/playsound.cpp` 全 22 行）
- **エントリポイント**: `int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)`
- **CPU アフィニティマスク引数**:
  - `DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2);`
  - 第 1 引数として **10 進数**（例: `playsound.exe 2048`）または **16 進数**（例: `playsound.exe 0x800`）を受け取る（`CPU#0` = `1` 〜 `CPU#31` = `0x80000000`、複数コアのビット OR 対応）。
  - 引数省略時または `0` 指定時は `CPU#0` を避けた **`CPU#1`（マスク値 `2` = `1 << 1`、0 始まり基準）** にフォールバックする。

### 5.2 ビルド条件
- **ターゲット**: 32bit (`Win32` / `x86`)（PE `Machine: 0x014C`）
- **文字セット**: ANSI / マルチバイト (`_MBCS`)（`UNICODE` / `_UNICODE` 非定義）
- **ランタイム**: 静的リンク (`/MT`)（外部 VC++ 再頒布ランタイム不要。依存 DLL は `WINMM.dll` と `KERNEL32.dll` の 2 つのみ）
- **最適化**: 実行速度優先・プログラム全体最適化 (`/O2 /Ot /Oi /Gy /GL` + `/LTCG`)、PGO なし、`/Os` なし、デバッグ情報なし (`/DEBUG:NONE`)、`/OPT:REF /OPT:ICF`
- **セキュリティフラグ**: ASLR 無効 (`/DYNAMICBASE:NO`)、DEP 無効 (`/NXCOMPAT:NO`)（PE `DllCharacteristics: 0x8000`）
- **専用ビルドスクリプト（`build_playsound.ps1`）**: リポジトリ同梱の `build_playsound.ps1` を使うと、上記オプションを一括適用して `src\playsound.cpp` から `build\playsound.exe` を生成できます（実行前にスクリプト冒頭の Visual Studio / Windows SDK パスを環境に合わせて調整してください）。
