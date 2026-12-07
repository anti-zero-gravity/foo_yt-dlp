#pragma once
#include "stdafx.h"
#include "youtube_utils.h"
#include <condition_variable>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace fb2k_playsound {

enum class YoutubeDownloadState {
    Querying,
    Queued,
    Preparing,
    Sleeping,
    Downloading,
    Done,
    Error,
};

struct YoutubeEntrySnapshot {
    YoutubeTrackMeta     meta;
    YoutubeDownloadState state = YoutubeDownloadState::Queued;
    int                  wait_seconds = 0;
    std::string          eta_text;
    std::wstring         local_path;
    std::string          error_text;
};

class YoutubeManager {
public:
    static YoutubeManager& instance();

    // Lifecycle (called from main.cpp initquit)
    void on_init_main_thread();
    void shutdown();

    // Expand a single YouTube video URL or playlist URL via yt-dlp -J --flat-playlist
    bool expand_url(
        const std::string& raw_url,
        std::vector<YoutubeTrackMeta>& out_entries,
        std::string* out_playlist_title = nullptr,
        std::atomic<bool>* cancel_flag = nullptr,
        std::string* out_error = nullptr);

    // Register track metadata into crawler queue; returns already-cached local path if present.
    // Set start_worker = false when caller wants to insert items into playlist first and then start workers.
    std::wstring register_and_enqueue(
        const YoutubeTrackMeta& meta,
        bool high_priority = false,
        bool start_worker = true);

    // Start crawler worker(s) for queued entries (used after batch playlist insertion)
    void start_crawler_if_needed(bool high_priority = false);

    // Ensure a yt+ URL is registered and queued (e.g. restored from playlist after restart)
    std::wstring ensure_registered_and_queued(const std::string& video_id, const std::string& watch_url);

    // Non-blocking lookup for an already completed local cached audio file
    bool try_get_cached_local_file(
        const std::string& video_id,
        std::wstring& out_local_path,
        const std::wstring& extra_dir = L"");

    // Returns true if the active playlist's insertion point has a valid local track folder directly above it
    bool has_valid_above_track_dir_for_active_selection();

    // Ensure yt-dlp.exe is downloaded / ready for direct streaming (interruptible)
    bool ensure_ytdlp_exe_ready(
        std::wstring& out_ytdlp_exe,
        std::atomic<bool>* cancel_flag = nullptr,
        std::string* out_error = nullptr);

    // Early 20s stream lease: prevents crawler from spawning duplicate yt-dlp on the same video_id
    void acquire_early_stream_slot(const std::string& video_id);
    void release_early_stream_slot(const std::string& video_id, bool prioritize_full_download);

    // Build foobar2000 file_info with current status prefix ([QUERYING]/[QUEUE]/[WAIT]/[WAITn]/[ETA mm:ss]/[ERROR])
    void fill_file_info(const std::string& video_id, const std::string& fallback_watch_url, file_info& out_info);
    t_filestats next_hint_filestats();

    // Called from wav_renderer.cpp during playback: waits for local audio file (triggers priority download if needed)
    bool wait_for_local_file(
        const std::string& raw_or_yt_url,
        std::atomic<bool>& cancel_flag,
        std::wstring& out_local_path,
        std::wstring* out_error = nullptr);

    // Add one or more YouTube URLs immediately (0ms [QUERYING] row on main thread, then async expand/play)
    void add_urls_to_active_playlist_async(std::vector<std::string> urls, bool insert_before_selection = false);

    // Allocate unique token for 0ms D&D / Add location placeholder row and expand it asynchronously
    std::string allocate_query_token();
    void expand_placeholder_url_async(
        const std::string& query_token,
        const std::string& raw_url,
        bool want_autoplay,
        const std::wstring& preferred_save_dir = L"");

    // Phase B hook point: invoked once partial stream crosses split-playback threshold (no-op in Phase A)
    void on_partial_threshold_reached(
        const std::string& video_id,
        const std::wstring& part_path,
        double reached_seconds);

private:
    YoutubeManager() = default;
    ~YoutubeManager() = default;
    YoutubeManager(const YoutubeManager&) = delete;
    YoutubeManager& operator=(const YoutubeManager&) = delete;

    struct EntryRecord {
        YoutubeTrackMeta     meta;
        YoutubeDownloadState state = YoutubeDownloadState::Queued;
        int                  wait_seconds = 0;
        std::string          eta_text;
        std::wstring         local_path;
        std::wstring         target_save_dir;
        std::string          error_text;
        bool                 in_progress = false;
    };

    void cleanup_temp_head_wavs();

    bool ensure_ytdlp_ready(std::wstring& out_ytdlp_exe, std::atomic<bool>* cancel_flag, std::string* out_error);
    void start_ytdlp_maintenance_async();
    void restore_pending_items_main_thread();

    void launch_worker_if_needed_locked(bool allow_extra_priority_worker);
    void crawler_worker_proc();
    void run_download_for_id(const std::string& video_id);

    void push_live_info_hint_async(const std::string& video_id);
    void replace_playlist_items_async(const std::string& video_id, const std::wstring& local_path);
    void build_info_from_record_locked(const EntryRecord& rec, file_info& out_info) const;

    bool run_ytdlp_capture(
        const std::wstring& ytdlp_exe,
        const std::wstring& args,
        std::function<void(const std::string& line)> on_line,
        std::string* out_all_stdout,
        std::atomic<bool>* cancel_flag,
        DWORD* out_exit_code);

    void track_active_process(HANDLE hProc);
    void untrack_active_process(HANDLE hProc);
    void terminate_all_active_processes();

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::unordered_map<std::string, EntryRecord> m_entries;
    std::deque<std::string> m_queue;
    std::unordered_set<std::string> m_streaming_ids;
    std::atomic<uint64_t> m_hint_seq{1};
    std::atomic<uint64_t> m_query_seq{1};

    bool m_ytdlp_maint_done = false;
    bool m_ytdlp_maint_started = false;
    bool m_logged_no_ffmpeg_once = false;
    int  m_active_workers = 0;

    std::atomic<bool> m_shutting_down{false};
    std::mutex m_threads_mutex;
    std::vector<std::thread> m_threads;

    std::mutex m_procs_mutex;
    std::vector<HANDLE> m_active_procs;
};

// Bridge into active output_snd instance (defined in output_snd.cpp):
// arms seamless upgrade from playing/preparing yt+https://... to finalized local .webm without stopping playsound.exe.
// Returns 1 if armed immediately, 2 if deferred until Playing, 0 otherwise.
int arm_seamless_local_track_upgrade(
    const metadb_handle_ptr& local_track,
    size_t playlist_idx,
    size_t item_idx);

} // namespace fb2k_playsound
