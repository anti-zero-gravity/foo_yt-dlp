[English](README.md) | [日本語](README.ja.md)

---

# yt-dlp Audio Bridge (`foo_yt-dlp`)

[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-F16061?style=flat-square&logo=ko-fi&logoColor=white)](https://ko-fi.com/antizerogravity)

**yt-dlp Audio Bridge (`foo_yt-dlp`)** は、YouTube の動画やプレイリストの URL を **foobar2000 (v2.0+)** へ貼り付けるだけで、高音質な音声ファイル（WebM / M4A 等）をローカルへ自動保存し、通常の音楽ファイルと同じ感覚で再生・シーク・波形表示・管理できるようにするコンポーネントです（x64 / x86 両対応）。

`yt-dlp` 本体の導入やアップデートはすべてプラグイン側で自動管理されるため、面倒な環境構築は不要です。さらに、設定画面からワンクリックで自動導入できる `ffmpeg.exe` を導入すれば、foobar2000 標準では開けない動画・各種メディアファイル（FFmpeg が対応する音声付き形式）もそのまま再生できます。

---

## 主な特徴

- **YouTube の URL を貼るだけで自動保存＆再生**:
  - 動画単体 URL はもちろん、プレイリスト URL も一括で展開して順次ダウンロードします。
  - 保存完了後はプレイリスト上の項目が自動でローカル実ファイルへ差し替わり、以降はオフラインでも即座に再生できます。
  - すでに保存済みの動画 URL を再度追加した場合は、再ダウンロードせず既存ファイルを即座に読み込みます。
- **`yt-dlp`（nightly）を自動導入・自動更新**:
  - 初回起動時に `yt-dlp.exe` を自動取得し、起動ごとに最新 nightly へ自動更新するため、YouTube 側の仕様変更にも追従します。
- **3 つの追加方法＋選択曲の直前へ挿入**:
  - ブラウザからの **ドラッグ＆ドロップ**、`File > Add location...`（`Ctrl+U`）、**クリップボードからのワンクリック追加**（`File > Add YouTube URL from Clipboard`／右クリック）に対応。
  - foobar2000 のキーボードショートカット設定（`Preferences > Keyboard Shortcuts`）で `[main] > File > Add YouTube URL from Clipboard` を追加すれば、`Ctrl+V` などでそのまま貼り付けできます（空のプレイリストでも 1 キー追加可能）。
  - プレイリスト上で曲を選択している場合は、その**直前**（先頭曲選択時は一番上）へ挿入されます。
- **わかりやすいリアルタイム進捗表示**:
  - 追加直後から `[QUERYING]` → `[QUEUE]` → `[WAIT]` → `[ETA mm:ss NN%]` と進捗が表示され、完了すると自動で曲名表示に切り替わります。
- **タグ自動埋め込み＆整理しやすいファイル名**:
  - タイトル・投稿者名（Artist / Album）・投稿日・元動画 URL をタグへ自動埋め込みます（`ffmpeg.exe` がある場合）。
  - ファイル名には日時・動画 ID・投稿者・タイトル・曲長・音質情報が入るため、フォルダ内でも迷わず管理できます。
- **便利な右クリックメニュー（`yt-dlp ▶`）**:
  - ルート直下は **`Add YouTube URL from Clipboard`** と **`yt-dlp ▶`** の 2 行だけに抑え、メニューを圧迫しません。
  - **`Open URL in Browser`**: 曲の元 YouTube ページをブラウザで開く（既定ブラウザまたは任意ブラウザ指定可）。
  - **`Auto-play on Add`**: URL 追加と同時に再生を開始する ON/OFF トグル。
  - **`Save to Above Track's Folder`**: 挿入位置の直上にある曲と同じフォルダへ保存する ON/OFF トグル（ジャンル別・アルバム別フォルダへ直接貯めたいときに便利。直上にローカル曲が無い場合は自動で既定キャッシュフォルダへ保存）。
  - **`Remove & Send to Recycle Bin`** / **`Remove & Delete Permanently`**: 選択中の曲（複数選択対応）をプレイリストから外すと同時に、実ファイルもごみ箱移動または完全削除。
- **動画・各種メディアファイルの音声再生にも対応（`ffmpeg.exe` 導入時）**:
  - 設定画面の `Auto / Install` ボタンから `ffmpeg.exe` を自動導入すれば、foobar2000 標準では開けない動画ファイル等（FFmpeg が対応する音声付き形式）もそのまま再生・シーク・波形表示できます。

---

## 導入方法

1. [Releases](https://github.com/anti-zero-gravity/foo_yt-dlp/releases) から **`foo_yt-dlp.fb2k-component`** をダウンロードします（x64 / x86 両対応）。
2. `foo_yt-dlp.fb2k-component` をダブルクリック（または `Preferences > Components > Install...`）して導入し、foobar2000 を再起動します。
3. 通常はそのまま使えます！YouTube の URL をコピーして、プレイリストへドラッグ＆ドロップするか、`File > Add YouTube URL from Clipboard`（またはトラック右クリック）で追加してください。

> **ご注意**: `foo_youtube` コンポーネントとは YouTube URL の処理が競合するため、併用しないでください。

---

## 設定画面（`Preferences > Tools > yt-dlp Audio Bridge`）

基本は初期設定のままで動作します。保存先やブラウザを変えたい場合のみ調整してください。

| 設定項目 | 初期値 | 説明 |
|---|---|---|
| **WebM Cache** | 空欄 | YouTube 音声ファイルの保存先フォルダ（空欄時は `<profile>\foo_yt-dlp\youtube_cache`）。任意のフォルダを指定可能。 |
| **Browser** | 空欄 | `Open URL in Browser` で使うブラウザの実行ファイル（空欄時は Windows 既定のブラウザ）。 |
| **ffmpeg.exe Path** | 空欄 | 自動検出されます。未導入の場合は `Auto / Install` ボタンから `ffmpeg.exe` のみを自動導入可能（約 200MB+）。タグ埋め込み・動画ファイル再生・早出し再生に使用します。 |
| **Auto-play on Add**（メニュー） | ON | URL 追加と同時に自動で再生を開始します。 |
| **Save to Above Track's Folder**（メニュー） | OFF | ON にすると、挿入位置の直上の曲と同じフォルダへ保存します（不可時は `WebM Cache` へフォールバック）。 |

---

以下はオーディオファイル（マニア）向けの極端にまわりくどい再生機能です。一般の方は立ち入らないで下さい。

<details>
<summary><b>playsound.exe 出力ブリッジ</b></summary>

foobar2000 側のオーディオ出力を使わず、音質に有利と思われる CPU スケジューリング管理に特化した出力デバイス **`yt-dlp Audio Bridge (playsound.exe)`** を内蔵しています。通常再生には ASIO / WASAPI 排他が選択されるところを、あえて WASAPI 共有モードへ出力します。ASIO オーディオデバイスしかない場合は Voicemeeter などのルーティングで出力可能です。

### アーキテクチャ
- トラックを事前に 24-bit PCM WAV（`pcm_s24le` / `image.wav`）へ展開し、Windows サウンドエイリアス（`Notification.Looping.Call10`）経由で同梱 32-bit `playsound.exe` から独立プロセス再生します。
- foobar2000 側は仮想クロックでシークバー・波形カーソルのみを同期進行させるため、foobar2000 プロセス自体はオーディオデバイスを掴みません。
- そうすることで何を目論んでいるのかは、こちらに大量のドキュメントがあるので察して下さい：
  - [AudioThreadIsolator (ATI)](https://github.com/anti-zero-gravity/AudioThreadIsolator)
  - [MsiAffinityUtility-v9](https://github.com/anti-zero-gravity/MsiAffinityUtility-v9)

### シークおよび YouTube 20 秒早出しの挙動
- `playsound.exe` にはシーク機能がないため、シークすると元音源（Opus 等）から指定位置以降の WAV を切り出して先頭から再生します。
- 未キャッシュの YouTube 動画の再生要求では、全ダウンロード完了を待たずに先頭 20 秒のみを先行パイプ出力して即再生します。再生終了を見計らって 20 秒以降の WAV を先頭から再生して繋ぎます。
- 処理時間にはラグがあるため、設定項目に **`Flying Overlap (ms)`**（既定 `210` ms）を設けています。20 秒地点で無音時間が大きいときは数値を増やし、重複再生が目立つときは小さく調整してください（構造上、完全なシームレスにはなりません）。

### 関連設定（`Preferences > Tools > yt-dlp Audio Bridge`）
- **Output Device**: `Preferences > Playback > Output` で `yt-dlp Audio Bridge (playsound.exe)` を選択。
- **WAV Output Directory (`image.wav`)**: 一時 WAV の書き出し先（既定 `<profile>\foo_yt-dlp`）。長尺曲（25 分で約 432 MB）の書き出し・シーク時の再生遅延を抑えるため **SSD または RAM ディスク推奨**。
- **Windows Sound Alias Registry (`Sync Registry`)**: `Notification.Looping.Call10\.Current` を `image.wav` のパスへ同期。一時ファイルの場所を決めたらボタンを押して下さい。
- **playsound.exe Path**: 空欄で同梱 32-bit `playsound.exe` を自動使用。`playsound.exe` の置き場所で音が変わると思った場合に移動してパス指定して下さい。
- **CPU Core (`&h=mask`)**: `playsound.exe` のコア固定指定。
  - `0`（既定）: **All CPU Cores**
  - `1〜N`: 1 始まりの単一コア番号（例: `1` = Core #1、`2` = Core #2）
  - `&h...` / `0x...`: 16 進ビットマスク（例: `&hB` = Cores #1, #2, #4）
- **WAV Render Mode**:
  - `FFmpeg Direct`（既定・最速）
  - `foobar2000 Decoder + Active DSP Chain (EQ etc.)`（EQ / VST3 通過後の 24-bit WAV を出力）
  - ※出力先が `playsound.exe` 以外のときは WAV 書き出し自体を行わず、foobar2000 標準の再生経路で動作します。

</details>

---

## ライセンス

[MIT License](LICENSE)
