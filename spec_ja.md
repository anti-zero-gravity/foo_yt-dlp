# yt-dlp Audio Bridge (`foo_yt-dlp`) 機能ガイド（日本語）

**foobar2000 v2.0+ 向け コンポーネント（x64 / x86 両対応）**

YouTube 直接連携（`yt-dlp`）、FFmpeg メディア音声デコーダ（`.ts` 等の動画ファイル対応）、および 24-bit PCM WAV（`pcm_s24le`）＋ `playsound.exe`（`sndPlaySoundA`）によるオーディオデバイス非占有出力ブリッジを 1 つのコンポーネントに統合したプラグインです。

---

## 主な機能一覧

### 1. YouTube 直接連携（`yt-dlp` nightly 自動管理）
- **手動導入不要**: 初回起動時に `yt-dlp.exe`（nightly）を `<profile>\foo_yt-dlp\tools\yt-dlp.exe` へ自動ダウンロードし、起動時に最新へ自動更新します。
- **URL 追加の 3 経路**:
  1. ブラウザからの URL **ドラッグ＆ドロップ**
  2. **`File > Add location...`**（`Ctrl+U`）
  3. **`Add YouTube URL from Clipboard`**（`File` メニュー・プレイリスト右クリック・キーボードショートカット・ツールバーボタン対応）
- **選択曲の直前挿入**: クリップボード追加時、プレイリスト上で曲を選択していればその**直前**（先頭曲選択時は `index 0`）へ挿入し、未選択時は末尾へ追加します。
- **0ms 即時反応＆リアルタイム進捗表示**:
  - 操作直後に `[QUERYING]` 行を表示し、`[QUEUE]` → `[WAIT]` / `[WAITn]` → 1 秒周期平滑化 `[ETA mm:ss NN%]` → 完了即ローカルファイル置換へとリアルタイム遷移します。
- **単体 / プレイリスト自動展開**:
  - `watch?v=...&list=...` のように `v=` を含む URL はその 1 曲のみ（`--no-playlist`）、`/playlist?list=...` 形式は全曲を自動展開します。
- **キャッシュ命名規則＆タグ自動埋め込み**:
  - `{YYMMDD_HHMMSS}_[{video_id}][{uploader}][{title}][{m}m{ss}s][{acodec}][{asr}][{abr}].{ext}` 形式でフラット保存し、`TITLE` / `ARTIST` / `ALBUM` / `DATE` / `COMMENT`（URL）を埋め込みます。
  - 既にキャッシュ済みの動画は再ダウンロードせず即座にローカル再生します。

### 2. 20 秒早出し再生 ＆ 無停止ローカル `.webm` アップグレード
- **数秒で再生開始**: 未キャッシュの YouTube 動画でも `yt-dlp -o - | ffmpeg -t 20.000` パイプで先頭 20 秒のみ先行生成して即再生を開始し、裏で全量ダウンロードを進めます。
- **途切れない 20 秒境界ハンドオフ**: 20 秒到達前に `image.wav` を後半区間 WAV へ事前書換し、`20s - Flying Overlap`（既定 `210 ms`、`0–1000 ms` 調整可）で 1 本目を強制終了せず自然終了に任せたまま 2 本目の `playsound.exe` を起動します。
- **無停止ローカルファイル切替**: 全量 `.webm` / `.m4a` ダウンロード完了と同時に、音を一切止めずに `Now Playing` をローカル実体ファイルへ切り替えます。これにより **Waveform Minibar (mod)** の波形描画および **Enhanced Spectrum Analyzer** が自動で動作します。

### 3. 24-bit PCM WAV ＋ `playsound.exe` 出力ブリッジ
- **オーディオデバイス非占有**: foobar2000 からは WASAPI / DirectSound デバイスを一切開かず、24-bit PCM WAV（`image.wav`）書き出し → サウンドエイリアスレジストリ（`HKCU\AppEvents\Schemes\Apps\.Default\Notification.Looping.Call10\.Current`）自動同期 → 同梱 32-bit `playsound.exe`（`sndPlaySoundA`）で再生します。
- **2 種類の変換モード（Preferences で選択）**:
  - **FFmpeg Direct**: `ffmpeg.exe` による最速直接変換（既定）
  - **foobar2000 Decoder + Active DSP Chain**: EQ や VST3 などの DSP チェーンを通過させて 24-bit WAV 書き出し
  - CUE シート、MKA チャプター、アーカイブ（`unpack://`）にも対応。
- **直感的な CPU コア設定（`CPU Core (&h=mask)`）**:
  - `0`（既定）＝ **All CPU Cores**（`GetProcessAffinityMask` で実行環境の実全コアマスクを取得）
  - `1〜32` ＝ 1 始まりの単一コア番号（例: `1` → Core #1）
  - `&h...` / `0x...` ＝ 16 進ビットマスク（例: `&hB` → Cores #1, #2, #4）
  - 実 PC に存在しないコア番号を指定した場合は `All CPU Cores (core not found)` と表示し全コアへ安全フォールバックします。

### 4. FFmpeg メディア音声デコーダ（動画・放送コンテナ対応）
- foobar2000 標準非対応の動画・放送コンテナ（`.ts`, `.m2ts`, `.mts`, `.mpeg`, `.mpg`, `.vob`, `.flv`, `.avi`, `.wmv`, `.asf`, `.mov`, `.m4v`, `.3gp`, `.ogv`, `.rm`, `.rmvb`, `.mxf`, `.wtv`, `.dvr-ms`, `.nut` 等）から音声を直接デコードします（`mp3`/`flac`/`wav`/`mp4`/`mkv`/`webm` 等の標準形式は横取りしません）。
- 曲長取得・シーク・Waveform Minibar・Spectrum Analyzer・DSP 適用すべてに対応。
- Preferences の **`Auto / Install`** ボタンから、確認ダイアログ（容量・導入先明示）承認後に **`ffmpeg.exe` のみ**を `<profile>\foo_yt-dlp\tools\ffmpeg.exe` へ自動導入できます。

### 5. 右クリックメニュー（ルート 2 行 ＋ `yt-dlp ▶` サブメニュー）
- **ルート直下（2 行のみ）**:
  - `Add YouTube URL from Clipboard`（1 クリック即追加）
  - `yt-dlp ▶`（サブメニュー）
- **`yt-dlp ▶` 配下**:
  - **`Open URL in Browser`**: 選択中トラックの URL（パス／埋め込みタグ／キャッシュファイル名 `[video_id]` から自動解決）を指定ブラウザまたは Windows 既定ブラウザで開く
  - **`Auto-play on Add`**: URL 追加時の自動再生トグル（既定 ON）
  - **`Save to Above Track's Folder`**: 挿入位置の直上トラックと同じフォルダへ保存するトグル（既定 OFF；先頭行等で直上ローカル曲が無い場合は `WebM Cache` へ安全フォールバック）
  - *（セパレーター）*
  - **`Remove & Send to Recycle Bin`**: 選択中の複数トラックをプレイリストから除去し、ローカル実ファイルを Windows ごみ箱へ一括移動
  - **`Remove & Delete Permanently`**: 確認ダイアログ承認後にプレイリストから除去し、ローカル実ファイルを完全削除（再生中曲が含まれる場合は先に自動停止）

---

## 各設定項目のデフォルト値一覧

| 設定項目 | 初期入力値 | 空欄・初期時の実効動作 |
|---|---|---|
| **WAV Output Directory (`image.wav`)** | 空欄 | `<profile>\foo_yt-dlp\image.wav`（長尺曲は SSD / RAM ディスク推奨） |
| **Windows Sound Alias Registry** | 自動同期 | `Notification.Looping.Call10\.Current` を `image.wav` パスへ自動同期 |
| **playsound.exe Path** | 空欄 | 同梱 32-bit `playsound.exe`（`user-components[-x64]\foo_yt-dlp\playsound.exe`） |
| **ffmpeg.exe Path** | 空欄 | 自動検出（DLL 直下 → `tools` → `PATH` → WinGet/Scoop/Choco）／`Auto / Install` で導入可 |
| **CPU Core (`&h=mask`)** | `0` | `All CPU Cores`（`1〜32` で単一コア、`&h`/`0x` で 16 進マスク） |
| **WAV Render Mode** | `FFmpeg Direct` | `ffmpeg.exe` 直接変換（`foobar2000 Decoder + Active DSP Chain` へ切替可） |
| **WebM Cache** | 空欄 | `<profile>\foo_yt-dlp\youtube_cache`（任意フォルダ指定可） |
| **Browser** | 空欄 | Windows 既定ブラウザ（任意ブラウザ EXE 指定可） |
| **Flying Overlap (ms)** | `210` | `210` ms（範囲 `0–1000` ms） |
| **Auto-play on Add** | ON | URL 追加と同時に 20 秒早出し再生を開始 |
| **Save to Above Track's Folder** | OFF | ON 時は直上トラックと同じフォルダへ保存 |

---

## 導入方法・注意事項

1. [Releases](https://github.com/anti-zero-gravity/foo_yt-dlp/releases) から **`foo_yt-dlp.fb2k-component`** をダウンロードします（x64 / x86 両 DLL と 32-bit `playsound.exe` が同梱されています）。
2. `foo_yt-dlp.fb2k-component` をダブルクリック（または `Preferences > Components > Install...`）して foobar2000 を再起動します。
3. 必要に応じて `Preferences > Playback > Output` で **`yt-dlp Audio Bridge (playsound.exe)`** を選択し、`Preferences > Tools > yt-dlp Audio Bridge` で出力先や `ffmpeg.exe` を設定します。

> **注意**: `foo_youtube` とは YouTube URL 処理が競合するため併用しないでください。  
> **ヒント**: `Preferences > Keyboard Shortcuts > Add new > [main] > File > Add YouTube URL from Clipboard` に任意のショートカットキー（例: `Ctrl+Shift+V`）を割り当てると、空プレイリストでも 1 キーで追加できます。
