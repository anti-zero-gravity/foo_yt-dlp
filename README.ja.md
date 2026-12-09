[English](README.md) | [日本語](README.ja.md)

---

# yt-dlp Audio Bridge (`foo_yt-dlp`)

[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-F16061?style=flat-square&logo=ko-fi&logoColor=white)](https://ko-fi.com/antizerogravity)

**yt-dlp Audio Bridge (`foo_yt-dlp`)** は、YouTube の音声のみを **foobar2000 (v2.0+)** から再生するためのコンポーネントです（x64 / x86 両対応）。

`yt-dlp.exe` は初回起動時に自動取得され、起動ごとに自動更新されます。設定画面から `ffmpeg.exe` を導入すると、foobar2000 標準では開けない FFmpeg 対応の動画・メディア形式の音声再生にも対応します。

## 主な機能

- **YouTube、他 URL 追加（単体動画 / プレイリスト）**:
  - ブラウザからのドラッグ＆ドロップ、`File > Add location...`（`Ctrl+U`）、`File > Add YouTube URL from Clipboard`（`Preferences > Keyboard Shortcuts` で `Ctrl+V` 等に割り当て可／選択曲の直前へ挿入）に対応。
- **`yt-dlp`（nightly）自動管理**:
  - 初回起動時に `yt-dlp.exe` を自動取得し、起動ごとに最新 nightly へ自動更新します。
- **リアルタイム進捗表示**:
  - プレイリスト上に進捗を表示します（`[QUERYING]` → `[QUEUE]` → `[WAIT]` → `[ETA mm:ss NN%]`）。
- **コンパクトな右クリックメニュー（`yt-dlp ▶`）**:
  - ルート直下は `Add YouTube URL from Clipboard` と `yt-dlp ▶` の 2 行のみ。
  - サブメニュー：`Open URL in Browser`、`Auto-play on Add`、`Remove & Send to Recycle Bin`、`Remove & Delete Permanently`（複数選択対応）等。
- **FFmpeg メディア音声再生**:
  - 設定画面の `Auto / Install` から `ffmpeg.exe`（約 200MB+）を自動導入でき、FFmpeg 対応の動画・メディア形式の音声を再生できます。

## 導入方法

1. [Releases](https://github.com/anti-zero-gravity/foo_yt-dlp/releases) から **`foo_yt-dlp.fb2k-component`** をダウンロードします（x64 / x86 両対応）。
2. ダブルクリック（または `Preferences > Components > Install...`）して導入し、foobar2000 を再起動します。

> **ご注意**: `foo_youtube` コンポーネントとは YouTube URL の処理が競合するため併用しないでください。

## 設定画面（`Preferences > Tools > yt-dlp Audio Bridge`）

| 設定項目 | 初期値 | 説明 |
|---|---|---|
| **WebM Cache** | 空欄 | ローカルキャッシュ用フォルダ（空欄時は `<profile>\foo_yt-dlp\youtube_cache`）。 |
| **Browser** | 空欄 | `Open URL in Browser` で使うブラウザ実行ファイル（空欄時は Windows 既定ブラウザ）。 |
| **ffmpeg.exe Path** | 空欄 | 自動検出されます。`Auto / Install` から `ffmpeg.exe` のみを自動導入可能。 |
| **Auto-play on Add**（メニュー） | ON | URL 追加と同時に自動で再生を開始します。 |

---

### 補足
- 本来は [AudioThreadIsolator](https://github.com/anti-zero-gravity/AudioThreadIsolator) や [MsiAffinityUtility-v9](https://github.com/anti-zero-gravity/MsiAffinityUtility-v9) と組み合わせて、コンポーネント導入時に自動で配置される同梱の外部プレイヤー（`playsound.exe`）で再生する用途として作ったため、スムーズな再生とシークを行う目的で音声をローカルへキャッシュする仕組みになっており、オプションの出力デバイスとして `yt-dlp Audio Bridge (playsound.exe)` も同梱されています（通常の foobar2000 出力では選択不要です）。
- キャッシュファイルは自動削除されないため、ご自身の管理下で不要になったファイルを随時削除してください（右クリックの `yt-dlp ▶` 内 `Remove & Send to Recycle Bin` / `Remove & Delete Permanently` からプレイリスト除去と同時に削除できます）。

## ライセンス
[MIT License](LICENSE)
