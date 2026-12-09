#pragma once
#include "stdafx.h"
#include <string_view>

namespace fb2k_playsound {

struct YoutubeTrackMeta {
    std::string video_id;
    std::string watch_url;
    std::string title;
    std::string uploader;
    std::string upload_date; // YYYYMMDD
    double      duration_sec = 0.0;
    bool        is_live = false;
};

// URL classification & ID/key extraction (11-char YouTube ID or 12-char deterministic site key)
bool is_yt_scheme_url(std::string_view url);
std::string strip_yt_scheme(std::string_view url);
bool is_youtube_url(std::string_view url);
bool is_youtube_playlist_only_url(std::string_view url);
bool is_youtube_video_id(std::string_view id);
bool is_valid_cache_key(std::string_view key);
std::string extract_video_id(std::string_view url_or_name);
std::string make_watch_url(std::string_view video_id);
std::string make_yt_scheme_watch_url(std::string_view video_id);
std::string make_yt_scheme_url(std::string_view url_or_video_id);
std::string resolve_media_url(std::string_view raw_or_yt_url, std::string_view video_id);
bool is_yt_query_placeholder_url(std::string_view url);
std::string extract_yt_query_token(std::string_view url);
std::string make_yt_query_placeholder_url(std::string_view token);
std::vector<std::string> extract_youtube_urls_from_text(std::string_view text);

// Filename & metadata formatting
std::wstring sanitize_filename_field(const std::wstring& raw, size_t max_len = 120);
std::wstring format_duration_ms_style(int total_seconds);
std::wstring format_asr_khz(int asr_hz);
std::wstring format_timestamp_yymmdd_hhmmss(const SYSTEMTIME& st);
std::wstring format_local_timestamp_yymmdd_hhmmss();

std::wstring build_youtube_cache_filename(
    const std::wstring& timestamp_yymmdd_hhmmss,
    const std::string& video_id,
    const std::wstring& uploader,
    const std::wstring& title,
    int duration_seconds,
    const std::wstring& format_id,
    int asr_hz,
    int abr_kbps,
    const std::wstring& ext);

// Cache lookup (scans directory for completed audio matching [<video_id>] or <video_id>[)
std::wstring find_cached_youtube_audio(
    const std::wstring& cache_dir,
    const std::string& video_id);

// yt-dlp stdout/stderr line parsers
bool parse_ytdlp_sleep_line(std::string_view line, int& out_wait_seconds);
bool parse_ytdlp_progress_line(std::string_view line, double& out_percent, std::string& out_eta);
std::string classify_ytdlp_error_reason(std::string_view error_line, uint32_t exit_code = 1);

// yt-dlp -J --flat-playlist JSON parser (single video or playlist entries)
bool parse_ytdlp_flat_json(
    std::string_view json_utf8,
    std::vector<YoutubeTrackMeta>& out_entries,
    std::string* out_playlist_title = nullptr);

} // namespace fb2k_playsound
