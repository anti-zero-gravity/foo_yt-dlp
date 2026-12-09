#include "stdafx.h"
#include "youtube_manager.h"
#include "config.h"
#include "playsound_runner.h"
#include "wav_renderer.h"

#include <urlmon.h>
#include <SDK/playlist.h>
#include <SDK/playback_control.h>
#include <SDK/metadb.h>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>

namespace fb2k_playsound {

namespace {

constexpr wchar_t kYtdlpNightlyUrl[] =
    L"https://github.com/yt-dlp/yt-dlp-nightly-builds/releases/latest/download/yt-dlp.exe";

constexpr int kMaxPriorityWorkers = 2;

std::wstring resolve_local_parent_dir_for_item(const metadb_handle_ptr& item) {
    if (item.is_empty()) return {};
    std::wstring native = fb2k_location_to_local_native_path_w(item->get_path());
    if (native.empty()) return {};
    std::wstring parent = get_parent_dir_w(native);
    return (!parent.empty() && dir_exists_w(parent)) ? parent : std::wstring();
}

std::wstring resolve_above_track_dir_w(playlist_manager::ptr pm, t_size pl, t_size insert_pos) {
    if (pl == pfc_infinite || insert_pos == 0 || insert_pos == pfc_infinite) return {};
    metadb_handle_ptr above;
    if (!pm->playlist_get_item_handle(above, pl, insert_pos - 1) || above.is_empty()) return {};
    return resolve_local_parent_dir_for_item(above);
}

std::string strip_cr_lf(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
    return s;
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        size_t pos = line.find('\t', start);
        if (pos == std::string::npos) {
            parts.push_back(line.substr(start));
            break;
        }
        parts.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

std::string read_first_nonempty_line_utf8(const std::wstring& path) {
    HANDLE hFile = CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return {};

    std::string content;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(hFile, buf, sizeof(buf), &n, nullptr) && n > 0) {
        content.append(buf, n);
        if (content.size() > 65536) break;
    }
    CloseHandle(hFile);

    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        line = strip_cr_lf(std::move(line));
        if (!line.empty()) return line;
    }
    return {};
}

metadb_handle_ptr create_url_metadb_handle(const std::string& url) {
    metadb_handle_ptr h;
    metadb::get()->handle_create(h, make_playable_location(url.c_str(), 0));
    return h;
}

void apply_forced_hint(const metadb_handle_ptr& h, const file_info& info, const t_filestats& stats) {
    if (h.is_empty()) return;
    auto hints = metadb_hint_list_v3::create();
    hints->add_hint_forced(h, info, stats, true);
    hints->on_done();
}

void load_info_background_async(const metadb_handle_list& list) {
    if (list.get_count() == 0) return;
    metadb_io_v2::get()->load_info_async(
        list,
        metadb_io::load_info_default,
        core_api::get_main_window(),
        metadb_io_v3::op_flag_no_errors | metadb_io_v3::op_flag_background,
        nullptr);
}

void focus_and_play_playlist_item(playlist_manager::ptr& pm, t_size pl, t_size idx) {
    pm->playlist_set_selection(pl, pfc::bit_array_true(), pfc::bit_array_one(idx));
    pm->playlist_set_focus_item(pl, idx);
    pm->playlist_ensure_visible(pl, idx);
    pm->playlist_execute_default_action(pl, idx);
}

bool find_playlist_item_by_exact_path(
    playlist_manager::ptr& pm,
    const std::string& target_path,
    t_size& out_pl,
    t_size& out_idx) {
    out_pl = pfc_infinite;
    out_idx = pfc_infinite;
    const t_size pl_count = pm->get_playlist_count();
    for (t_size pl = 0; pl < pl_count; ++pl) {
        const t_size cnt = pm->playlist_get_item_count(pl);
        for (t_size idx = 0; idx < cnt; ++idx) {
            metadb_handle_ptr item;
            if (!pm->playlist_get_item_handle(item, pl, idx) || item.is_empty()) continue;
            const char* p = item->get_path();
            if (p && target_path == p) {
                out_pl = pl;
                out_idx = idx;
                return true;
            }
        }
    }
    return false;
}

} // namespace

YoutubeManager& YoutubeManager::instance() {
    static YoutubeManager s_instance;
    return s_instance;
}

void YoutubeManager::cleanup_temp_head_wavs() {
    std::wstring cache_dir = get_effective_youtube_dir_w();
    if (cache_dir.empty()) return;
    std::wstring pattern = join_path_w(cache_dir, L".head20_*.wav");
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            std::wstring full = join_path_w(cache_dir, fd.cFileName);
            DeleteFileW(full.c_str());
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
}

void YoutubeManager::on_init_main_thread() {
    m_shutting_down.store(false, std::memory_order_release);
    cleanup_temp_head_wavs();
    start_ytdlp_maintenance_async();
    restore_pending_items_main_thread();
}

void YoutubeManager::shutdown() {
    m_shutting_down.store(true, std::memory_order_release);
    m_cv.notify_all();
    terminate_all_active_processes();

    std::vector<std::thread> to_join;
    {
        std::lock_guard<std::mutex> lk(m_threads_mutex);
        to_join.swap(m_threads);
    }
    for (auto& t : to_join) {
        join_or_detach_thread(t);
    }
}

void YoutubeManager::track_active_process(HANDLE hProc) {
    HANDLE dup = nullptr;
    if (DuplicateHandle(
            GetCurrentProcess(), hProc, GetCurrentProcess(), &dup,
            PROCESS_TERMINATE | SYNCHRONIZE, FALSE, 0)) {
        std::lock_guard<std::mutex> lk(m_procs_mutex);
        m_active_procs.push_back(dup);
    }
}

void YoutubeManager::untrack_active_process(HANDLE hProc) {
    DWORD pid = GetProcessId(hProc);
    std::lock_guard<std::mutex> lk(m_procs_mutex);
    for (auto it = m_active_procs.begin(); it != m_active_procs.end(); ) {
        if (GetProcessId(*it) == pid) {
            CloseHandle(*it);
            it = m_active_procs.erase(it);
        } else {
            ++it;
        }
    }
}

void YoutubeManager::terminate_all_active_processes() {
    std::vector<HANDLE> procs;
    {
        std::lock_guard<std::mutex> lk(m_procs_mutex);
        procs.swap(m_active_procs);
    }
    for (HANDLE h : procs) {
        TerminateProcess(h, 1);
        WaitForSingleObject(h, 1500);
        CloseHandle(h);
    }
}

bool YoutubeManager::run_ytdlp_capture(
    const std::wstring& ytdlp_exe,
    const std::wstring& args,
    std::function<void(const std::string& line)> on_line,
    std::string* out_all_stdout,
    std::atomic<bool>* cancel_flag,
    DWORD* out_exit_code) {

    if (out_exit_code) *out_exit_code = 1;
    if (out_all_stdout) out_all_stdout->clear();
    if (ytdlp_exe.empty() || !file_exists_w(ytdlp_exe)) return false;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hReadPipe = nullptr;
    HANDLE hWritePipe = nullptr;
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
        return false;
    }
    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

    // Strictly restrict handle inheritance to ONLY hWritePipe via PROC_THREAD_ATTRIBUTE_HANDLE_LIST
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<uint8_t> attr_buf(attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attr_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    bool attr_ok = InitializeProcThreadAttributeList(attr_list, 1, 0, &attr_size) != FALSE;
    HANDLE inherit_handles[1] = { hWritePipe };
    if (attr_ok) {
        attr_ok = UpdateProcThreadAttribute(
            attr_list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherit_handles, sizeof(inherit_handles), nullptr, nullptr) != FALSE;
    }

    if (!attr_ok) {
        DeleteProcThreadAttributeList(attr_list);
        CloseHandle(hReadPipe);
        CloseHandle(hWritePipe);
        return false;
    }

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.StartupInfo.wShowWindow = SW_HIDE;
    si.StartupInfo.hStdInput = nullptr;
    si.StartupInfo.hStdOutput = hWritePipe;
    si.StartupInfo.hStdError = hWritePipe;
    si.lpAttributeList = attr_list;

    std::wstring cmd = quote_win32_arg(ytdlp_exe) + L" " + args;
    std::wstring mutable_cmd = cmd;
    std::wstring work_dir = get_parent_dir_w(ytdlp_exe);

    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(
        ytdlp_exe.c_str(),
        mutable_cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
        nullptr,
        work_dir.empty() ? nullptr : work_dir.c_str(),
        &si.StartupInfo,
        &pi);

    DeleteProcThreadAttributeList(attr_list);
    CloseHandle(hWritePipe);

    if (!created) {
        CloseHandle(hReadPipe);
        return false;
    }

    CloseHandle(pi.hThread);
    PlaysoundRunner::assign_to_kill_on_close_job(pi.hProcess);
    track_active_process(pi.hProcess);

    std::thread reader([hReadPipe, on_line = std::move(on_line), out_all_stdout]() {
        char buf[4096];
        std::string pending;
        DWORD n = 0;
        while (ReadFile(hReadPipe, buf, sizeof(buf), &n, nullptr) && n > 0) {
            if (out_all_stdout) {
                out_all_stdout->append(buf, n);
            }
            if (on_line) {
                for (DWORD i = 0; i < n; ++i) {
                    char c = buf[i];
                    if (c == '\r' || c == '\n') {
                        if (!pending.empty()) {
                            on_line(pending);
                            pending.clear();
                        }
                    } else {
                        pending.push_back(c);
                    }
                }
            }
        }
        if (on_line && !pending.empty()) {
            on_line(pending);
        }
    });

    bool cancelled = false;
    for (;;) {
        if (m_shutting_down.load(std::memory_order_acquire) ||
            (cancel_flag && cancel_flag->load(std::memory_order_acquire))) {
            cancelled = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1500);
            break;
        }
        DWORD w = WaitForSingleObject(pi.hProcess, 30);
        if (w == WAIT_OBJECT_0) break;
    }

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    untrack_active_process(pi.hProcess);
    CloseHandle(pi.hProcess);

    if (reader.joinable()) reader.join();
    CloseHandle(hReadPipe);

    if (out_exit_code) *out_exit_code = code;
    return !cancelled && (code == 0);
}

void YoutubeManager::start_ytdlp_maintenance_async() {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_ytdlp_maint_started) return;
        m_ytdlp_maint_started = true;
    }

    std::wstring ytdlp_exe = get_ytdlp_exe_path_w();
    std::lock_guard<std::mutex> tlk(m_threads_mutex);
    m_threads.emplace_back([this, ytdlp_exe]() {
        std::wstring tools_dir = get_parent_dir_w(ytdlp_exe);
        ensure_directory_exists(tools_dir);

        if (!file_exists_w(ytdlp_exe)) {
            FB2K_console_formatter() << "foo_yt-dlp: Downloading yt-dlp.exe (nightly)...";
            std::wstring tmp_exe = ytdlp_exe + L".downloading";
            DeleteFileW(tmp_exe.c_str());
            HRESULT hr = URLDownloadToFileW(nullptr, kYtdlpNightlyUrl, tmp_exe.c_str(), 0, nullptr);
            if (SUCCEEDED(hr) && file_exists_w(tmp_exe)) {
                MoveFileExW(tmp_exe.c_str(), ytdlp_exe.c_str(), MOVEFILE_REPLACE_EXISTING);
                FB2K_console_formatter() << "foo_yt-dlp: yt-dlp.exe (nightly) ready at "
                                         << wide_to_utf8(ytdlp_exe).c_str();
            } else {
                DeleteFileW(tmp_exe.c_str());
                FB2K_console_formatter() << "foo_yt-dlp: Failed to download yt-dlp.exe (HRESULT=0x"
                                         << pfc::format_hex(static_cast<uint32_t>(hr)) << ").";
            }
        } else if (!m_shutting_down.load(std::memory_order_acquire)) {
            std::string last_line;
            DWORD code = 0;
            run_ytdlp_capture(
                ytdlp_exe,
                L"-U --update-to nightly",
                [&last_line](const std::string& ln) {
                    if (!ln.empty()) last_line = ln;
                },
                nullptr,
                nullptr,
                &code);
            if (!m_shutting_down.load(std::memory_order_acquire)) {
                FB2K_console_formatter() << "foo_yt-dlp: yt-dlp nightly check (code="
                                         << static_cast<uint32_t>(code) << "): "
                                         << (last_line.empty() ? "done" : last_line.c_str());
            }
        }

        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_ytdlp_maint_done = true;
        }
        m_cv.notify_all();
    });
}

bool YoutubeManager::ensure_ytdlp_ready(
    std::wstring& out_ytdlp_exe,
    std::atomic<bool>* cancel_flag,
    std::string* out_error) {

    out_ytdlp_exe = get_ytdlp_exe_path_w();

    // Wait for initial download / startup update to finish (interruptible every 100ms)
    std::unique_lock<std::mutex> lk(m_mutex);
    while (!m_ytdlp_maint_done) {
        if (m_shutting_down.load(std::memory_order_acquire) ||
            (cancel_flag && cancel_flag->load(std::memory_order_acquire))) {
            if (out_error) *out_error = "Cancelled while waiting for yt-dlp maintenance.";
            return false;
        }
        m_cv.wait_for(lk, std::chrono::milliseconds(100));
    }
    lk.unlock();

    if (!file_exists_w(out_ytdlp_exe)) {
        if (out_error) *out_error = "yt-dlp.exe not found at " + wide_to_utf8(out_ytdlp_exe);
        return false;
    }
    return true;
}

bool YoutubeManager::expand_url(
    const std::string& raw_url,
    std::vector<YoutubeTrackMeta>& out_entries,
    std::string* out_playlist_title,
    std::atomic<bool>* cancel_flag,
    std::string* out_error) {

    out_entries.clear();
    if (out_playlist_title) out_playlist_title->clear();

    std::string clean_url = strip_yt_scheme(raw_url);
    if (!is_youtube_url(raw_url)) {
        if (out_error) *out_error = "Unsupported URL";
        return false;
    }

    std::wstring ytdlp_exe;
    if (!ensure_ytdlp_ready(ytdlp_exe, cancel_flag, out_error)) {
        return false;
    }

    const bool playlist_only = is_youtube_playlist_only_url(clean_url);
    std::wstring args = L"-J --flat-playlist --no-warnings ";
    if (!playlist_only) {
        args += L"--no-playlist ";
    }
    args += quote_win32_arg(utf8_to_wide(clean_url));

    std::string stdout_json;
    std::string last_error_line;
    DWORD exit_code = 1;
    bool ok = run_ytdlp_capture(
        ytdlp_exe,
        args,
        [&last_error_line](const std::string& line) {
            std::string t = trim_ascii(line);
            if (t.size() >= 6 && to_lower_ascii(std::string_view(t).substr(0, 6)) == "error:") {
                last_error_line = std::move(t);
            }
        },
        &stdout_json,
        cancel_flag,
        &exit_code);
    if (!ok || stdout_json.empty()) {
        // Fallback: if single media URL has valid key and no explicit fatal error, construct minimal entry
        if (!playlist_only && last_error_line.empty()) {
            std::string vid = extract_video_id(raw_url);
            if (!vid.empty()) {
                YoutubeTrackMeta fallback;
                fallback.video_id = vid;
                fallback.watch_url = resolve_media_url(clean_url, vid);
                fallback.title = vid;
                out_entries.push_back(std::move(fallback));
                return true;
            }
        }
        if (out_error) *out_error = classify_ytdlp_error_reason(last_error_line, exit_code);
        return false;
    }

    if (!parse_ytdlp_flat_json(stdout_json, out_entries, out_playlist_title)) {
        if (out_error) *out_error = "Failed to parse yt-dlp JSON output.";
        return false;
    }
    return true;
}

bool YoutubeManager::try_get_cached_local_file(
    const std::string& video_id,
    std::wstring& out_local_path,
    const std::wstring& extra_dir) {
    out_local_path.clear();
    if (video_id.empty()) return false;
    std::wstring rec_target_dir;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_entries.find(video_id);
        if (it != m_entries.end()) {
            if (it->second.state == YoutubeDownloadState::Done &&
                !it->second.local_path.empty() && file_exists_w(it->second.local_path)) {
                out_local_path = it->second.local_path;
                return true;
            }
            rec_target_dir = it->second.target_save_dir;
        }
    }

    std::wstring disk;
    if (!extra_dir.empty() && dir_exists_w(extra_dir)) {
        disk = find_cached_youtube_audio(extra_dir, video_id);
    }
    if (disk.empty() && !rec_target_dir.empty() && rec_target_dir != extra_dir && dir_exists_w(rec_target_dir)) {
        disk = find_cached_youtube_audio(rec_target_dir, video_id);
    }
    if (disk.empty()) {
        const std::wstring cache_dir = get_effective_youtube_dir_w();
        disk = find_cached_youtube_audio(cache_dir, video_id);
    }
    if (!disk.empty() && file_exists_w(disk)) {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto& rec = m_entries[video_id];
        if (rec.meta.video_id.empty()) {
            rec.meta.video_id = video_id;
            rec.meta.watch_url = make_watch_url(video_id);
        }
        rec.state = YoutubeDownloadState::Done;
        rec.local_path = disk;
        rec.in_progress = false;
        out_local_path = disk;
        return true;
    }
    return false;
}

void YoutubeManager::acquire_early_stream_slot(const std::string& video_id) {
    if (video_id.empty()) return;
    bool notify = false;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_streaming_ids.insert(video_id);
        auto& rec = m_entries[video_id];
        if (rec.meta.video_id.empty()) {
            rec.meta.video_id = video_id;
            rec.meta.watch_url = make_watch_url(video_id);
        }
        if (rec.state == YoutubeDownloadState::Querying || rec.state == YoutubeDownloadState::Queued) {
            rec.state = YoutubeDownloadState::Preparing;
            notify = true;
        }
    }
    if (notify) {
        push_live_info_hint_async(video_id);
    }
}

void YoutubeManager::release_early_stream_slot(const std::string& video_id, bool prioritize_full_download) {
    if (video_id.empty()) return;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_streaming_ids.erase(video_id);
        if (prioritize_full_download && !m_shutting_down.load(std::memory_order_acquire)) {
            auto& rec = m_entries[video_id];
            if (rec.meta.video_id.empty()) {
                rec.meta.video_id = video_id;
                rec.meta.watch_url = make_watch_url(video_id);
            }
            if (!rec.in_progress && rec.state != YoutubeDownloadState::Done) {
                auto it = std::find(m_queue.begin(), m_queue.end(), video_id);
                if (it != m_queue.end()) m_queue.erase(it);
                m_queue.push_front(video_id);
                launch_worker_if_needed_locked(true);
            }
        }
    }
    m_cv.notify_all();
}

std::wstring YoutubeManager::register_and_enqueue(
    const YoutubeTrackMeta& meta,
    bool high_priority,
    bool start_worker) {
    if (meta.video_id.empty()) return {};

    const std::wstring cache_dir = get_effective_youtube_dir_w();
    ensure_directory_exists(cache_dir);
    std::wstring cached = find_cached_youtube_audio(cache_dir, meta.video_id);

    std::lock_guard<std::mutex> lk(m_mutex);
    EntryRecord& rec = m_entries[meta.video_id];
    if (rec.meta.video_id.empty()) {
        rec.meta = meta;
        if (rec.meta.watch_url.empty()) {
            rec.meta.watch_url = resolve_media_url(meta.watch_url, meta.video_id);
        }
    } else {
        if (rec.meta.watch_url.empty() && !meta.watch_url.empty()) rec.meta.watch_url = meta.watch_url;
        if (!meta.title.empty() && meta.title != meta.video_id) rec.meta.title = meta.title;
        if (!meta.uploader.empty()) rec.meta.uploader = meta.uploader;
        if (!meta.upload_date.empty()) rec.meta.upload_date = meta.upload_date;
        if (meta.duration_sec > 0.0) rec.meta.duration_sec = meta.duration_sec;
        if (meta.is_live) rec.meta.is_live = true;
    }

    if (rec.meta.is_live) {
        rec.state = YoutubeDownloadState::Error;
        rec.error_text = "Live stream not supported";
        rec.in_progress = false;
        m_errored_video_ids.insert(meta.video_id);
        m_cv.notify_all();
        return {};
    }

    if (!cached.empty()) {
        rec.state = YoutubeDownloadState::Done;
        rec.local_path = cached;
        rec.in_progress = false;
        m_cv.notify_all();
        return cached;
    }

    if (rec.state == YoutubeDownloadState::Done && file_exists_w(rec.local_path)) {
        return rec.local_path;
    }

    if (!rec.in_progress) {
        if (m_streaming_ids.count(meta.video_id) == 0) {
            rec.state = YoutubeDownloadState::Queued;
        }
        rec.error_text.clear();

        auto it = std::find(m_queue.begin(), m_queue.end(), meta.video_id);
        if (high_priority) {
            if (it != m_queue.end()) m_queue.erase(it);
            m_queue.push_front(meta.video_id);
        } else if (it == m_queue.end()) {
            m_queue.push_back(meta.video_id);
        }
        if (start_worker) {
            launch_worker_if_needed_locked(high_priority);
        }
    }
    m_cv.notify_all();
    return {};
}

void YoutubeManager::start_crawler_if_needed(bool high_priority) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (!m_queue.empty()) {
        launch_worker_if_needed_locked(high_priority);
    }
}

std::wstring YoutubeManager::ensure_registered_and_queued(
    const std::string& video_id,
    const std::string& watch_url) {

    YoutubeTrackMeta m;
    m.video_id = video_id;
    m.watch_url = resolve_media_url(watch_url, video_id);
    return register_and_enqueue(m, false, true);
}

void YoutubeManager::launch_worker_if_needed_locked(bool allow_extra_priority_worker) {
    if (m_shutting_down.load(std::memory_order_acquire)) return;
    const int limit = allow_extra_priority_worker ? kMaxPriorityWorkers : 1;
    if (m_active_workers < limit) {
        ++m_active_workers;
        std::lock_guard<std::mutex> tlk(m_threads_mutex);
        m_threads.emplace_back([this]() {
            crawler_worker_proc();
        });
    }
}

void YoutubeManager::crawler_worker_proc() {
    for (;;) {
        std::string next_id;
        {
            std::unique_lock<std::mutex> lk(m_mutex);
            if (m_shutting_down.load(std::memory_order_acquire) || m_queue.empty()) {
                --m_active_workers;
                return;
            }
            // Pick first queued item that is not currently held by an active early 20s stream
            auto chosen = m_queue.end();
            for (auto it = m_queue.begin(); it != m_queue.end(); ++it) {
                if (m_streaming_ids.count(*it) == 0) {
                    chosen = it;
                    break;
                }
            }
            if (chosen == m_queue.end()) {
                --m_active_workers;
                return;
            }
            next_id = std::move(*chosen);
            m_queue.erase(chosen);
            auto it = m_entries.find(next_id);
            if (it == m_entries.end() || it->second.in_progress || it->second.state == YoutubeDownloadState::Done) {
                continue;
            }
            it->second.in_progress = true;
            it->second.state = YoutubeDownloadState::Preparing;
            it->second.eta_text.clear();
            it->second.wait_seconds = 0;
        }

        run_download_for_id(next_id);
    }
}

void YoutubeManager::run_download_for_id(const std::string& video_id) {
    YoutubeTrackMeta meta;
    std::wstring target_save_dir;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_entries.find(video_id);
        if (it == m_entries.end()) return;
        meta = it->second.meta;
        target_save_dir = it->second.target_save_dir;
    }

    const std::wstring default_cache_dir = get_effective_youtube_dir_w();
    const std::wstring cache_dir =
        (!target_save_dir.empty() && dir_exists_w(target_save_dir)) ? target_save_dir : default_cache_dir;
    ensure_directory_exists(cache_dir);

    // Check cache again before running yt-dlp (both target_save_dir and default WebM Cache)
    std::wstring existing = find_cached_youtube_audio(cache_dir, video_id);
    if (existing.empty() && cache_dir != default_cache_dir) {
        existing = find_cached_youtube_audio(default_cache_dir, video_id);
    }
    if (!existing.empty()) {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto& rec = m_entries[video_id];
            rec.state = YoutubeDownloadState::Done;
            rec.local_path = existing;
            rec.in_progress = false;
        }
        m_cv.notify_all();
        replace_playlist_items_async(video_id, existing);
        return;
    }

    std::wstring ytdlp_exe;
    std::string ready_err;
    if (!ensure_ytdlp_ready(ytdlp_exe, nullptr, &ready_err)) {
        fail_download_and_crawl_next(video_id, std::move(ready_err));
        return;
    }

    const std::wstring ts = format_local_timestamp_yymmdd_hhmmss();
    const std::wstring done_txt = join_path_w(cache_dir, L"." + utf8_to_wide(video_id) + L".done.txt");
    const std::wstring meta_txt = join_path_w(cache_dir, L"." + utf8_to_wide(video_id) + L".meta.txt");
    DeleteFileW(done_txt.c_str());
    DeleteFileW(meta_txt.c_str());

    // Use dot-prefixed staging template so find_cached_youtube_audio never picks up un-renamed files
    const std::wstring out_tpl = join_path_w(cache_dir, L".staging_" + ts + L"_" + utf8_to_wide(video_id) + L".%(ext)s");
    const std::wstring ffmpeg_exe = get_effective_ffmpeg_exe_w();
    const std::wstring ffmpeg_dir = ffmpeg_exe.empty() ? std::wstring() : get_parent_dir_w(ffmpeg_exe);

    if (ffmpeg_dir.empty()) {
        bool log_now = false;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (!m_logged_no_ffmpeg_once) {
                m_logged_no_ffmpeg_once = true;
                log_now = true;
            }
        }
        if (log_now) {
            FB2K_console_formatter() << "foo_yt-dlp: ffmpeg.exe not found; YouTube metadata embedding will be skipped.";
        }
    }

    std::wstring args = L"-f bestaudio --no-playlist --match-filter \"!is_live\" --newline --add-metadata --parse-metadata \"uploader:%(album)s\" --parse-metadata \"webpage_url:%(purl)s\" ";
    if (!ffmpeg_dir.empty()) {
        args += L"-x --audio-format best --embed-thumbnail --ffmpeg-location " + quote_win32_arg(ffmpeg_dir) + L" ";
    }
    args += L"--print-to-file ";
    args += quote_win32_arg(L"before_dl:%(title)s\t%(uploader)s\t%(upload_date)s\t%(duration)s\t%(is_live)s");
    args += L" " + quote_win32_arg(meta_txt) + L" ";
    args += L"--print-to-file ";
    args += quote_win32_arg(L"after_move:%(filepath)s\t%(format_id)s\t%(asr)s\t%(abr)s\t%(ext)s\t%(duration)s\t%(uploader)s\t%(title)s");
    args += L" " + quote_win32_arg(done_txt);
    args += L" -o " + quote_win32_arg(out_tpl);
    args += L" " + quote_win32_arg(utf8_to_wide(meta.watch_url));

    push_live_info_hint_async(video_id);

    bool live_stream_rejected = false;
    bool loaded_before_dl_meta = false;
    auto try_refresh_before_dl_meta = [&]() {
        if (loaded_before_dl_meta) return;
        std::string mline = read_first_nonempty_line_utf8(meta_txt);
        if (mline.empty()) return;
        loaded_before_dl_meta = true;
        auto parts = split_tabs(mline);
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_entries.find(video_id);
        if (it != m_entries.end()) {
            if (parts.size() > 0 && !parts[0].empty() && parts[0] != "NA") it->second.meta.title = parts[0];
            if (parts.size() > 1 && !parts[1].empty() && parts[1] != "NA") it->second.meta.uploader = parts[1];
            if (parts.size() > 2 && !parts[2].empty() && parts[2] != "NA") it->second.meta.upload_date = parts[2];
            if (parts.size() > 3 && !parts[3].empty() && parts[3] != "NA") {
                double d = std::strtod(parts[3].c_str(), nullptr);
                if (d > 0.0) it->second.meta.duration_sec = d;
            }
            if (parts.size() > 4 && to_lower_ascii(parts[4]) == "true") {
                it->second.meta.is_live = true;
                live_stream_rejected = true;
            }
        }
    };

    std::atomic<bool> sleep_stop{false};
    std::thread sleep_ticker;
    auto stop_sleep_ticker = [&]() {
        sleep_stop.store(true, std::memory_order_release);
        if (sleep_ticker.joinable()) sleep_ticker.join();
    };

    auto last_hint_tp = std::chrono::steady_clock::now() - std::chrono::seconds(2);
    auto dl_start_tp = std::chrono::steady_clock::now();
    bool has_dl_start = false;
    double smoothed_rem_sec = -1.0;
    double max_pct = 0.0;
    std::string last_error_line;
    DWORD exit_code = 1;
    bool ok = run_ytdlp_capture(
        ytdlp_exe,
        args,
        [&](const std::string& line) {
            try_refresh_before_dl_meta();

            std::string trimmed_line = trim_ascii(line);
            if (trimmed_line.size() >= 6 &&
                to_lower_ascii(std::string_view(trimmed_line).substr(0, 6)) == "error:") {
                last_error_line = trimmed_line;
            }

            if (line.find("does not pass filter") != std::string::npos &&
                line.find("is_live") != std::string::npos) {
                live_stream_rejected = true;
                return;
            }

            int wait_s = 0;
            if (parse_ytdlp_sleep_line(line, wait_s)) {
                stop_sleep_ticker();
                sleep_stop.store(false, std::memory_order_release);
                sleep_ticker = std::thread([this, video_id, wait_s, &sleep_stop]() {
                    for (int cur = wait_s; cur >= 1; --cur) {
                        if (sleep_stop.load(std::memory_order_acquire) ||
                            m_shutting_down.load(std::memory_order_acquire)) {
                            return;
                        }
                        {
                            std::lock_guard<std::mutex> lk(m_mutex);
                            auto it = m_entries.find(video_id);
                            if (it != m_entries.end()) {
                                it->second.state = YoutubeDownloadState::Sleeping;
                                it->second.wait_seconds = cur;
                            }
                        }
                        push_live_info_hint_async(video_id);
                        for (int step = 0; step < 10; ++step) {
                            if (sleep_stop.load(std::memory_order_acquire) ||
                                m_shutting_down.load(std::memory_order_acquire)) {
                                return;
                            }
                            Sleep(100);
                        }
                    }
                });
                return;
            }

            double pct = 0.0;
            std::string eta;
            if (parse_ytdlp_progress_line(line, pct, eta)) {
                stop_sleep_ticker();
                auto now_tp = std::chrono::steady_clock::now();
                if (!has_dl_start) {
                    dl_start_tp = now_tp;
                    has_dl_start = true;
                }
                if (pct > max_pct) {
                    max_pct = pct;
                }

                std::string eta_display;
                if (max_pct >= 99.9) {
                    eta_display = "00:00 100%";
                } else {
                    const int pct_int = static_cast<int>(max_pct);
                    std::string mmss = eta.empty() ? std::string("--:--") : eta;
                    if (max_pct >= 1.0) {
                        const double elapsed = std::chrono::duration<double>(now_tp - dl_start_tp).count();
                        if (elapsed > 0.25) {
                            const double raw_rem = elapsed * (100.0 - max_pct) / max_pct;
                            smoothed_rem_sec = (smoothed_rem_sec < 0.0)
                                                   ? raw_rem
                                                   : (smoothed_rem_sec * 0.75 + raw_rem * 0.25);
                            int rem_i = static_cast<int>(std::lround(smoothed_rem_sec));
                            if (rem_i < 0) rem_i = 0;
                            if (rem_i > 5999) rem_i = 5999;
                            char buf[16]{};
                            snprintf(buf, sizeof(buf), "%02d:%02d", rem_i / 60, rem_i % 60);
                            mmss = buf;
                        }
                    }
                    eta_display = mmss + " " + std::to_string(pct_int) + "%";
                }

                bool state_changed = false;
                bool eta_changed = false;
                {
                    std::lock_guard<std::mutex> lk(m_mutex);
                    auto it = m_entries.find(video_id);
                    if (it != m_entries.end()) {
                        state_changed = (it->second.state != YoutubeDownloadState::Downloading);
                        eta_changed = (it->second.eta_text != eta_display);
                        it->second.state = YoutubeDownloadState::Downloading;
                        it->second.eta_text = eta_display;
                    }
                }
                if (state_changed || max_pct >= 99.9 ||
                    (eta_changed && (now_tp - last_hint_tp) >= std::chrono::milliseconds(1000))) {
                    last_hint_tp = now_tp;
                    push_live_info_hint_async(video_id);
                }
            }
        },
        nullptr,
        nullptr,
        &exit_code);

    stop_sleep_ticker();
    DeleteFileW(meta_txt.c_str());

    std::wstring final_path;
    std::string final_title_u8;
    std::string final_uploader_u8;
    double final_dur_sec = 0.0;
    if (ok) {
        std::string done_line = read_first_nonempty_line_utf8(done_txt);
        DeleteFileW(done_txt.c_str());

        if (!done_line.empty()) {
            auto parts = split_tabs(done_line);
            std::wstring downloaded_path = parts.size() > 0 ? utf8_to_wide(parts[0]) : L"";
            std::wstring format_id = (parts.size() > 1 && !parts[1].empty() && parts[1] != "NA") ? utf8_to_wide(parts[1]) : L"";
            int asr_hz = parts.size() > 2 ? static_cast<int>(std::lround(std::strtod(parts[2].c_str(), nullptr))) : 48000;
            int abr_kbps = parts.size() > 3 ? static_cast<int>(std::lround(std::strtod(parts[3].c_str(), nullptr))) : 128;
            std::wstring ext = parts.size() > 4 ? utf8_to_wide(parts[4]) : L"webm";
            int dur_sec = parts.size() > 5 ? static_cast<int>(std::lround(std::strtod(parts[5].c_str(), nullptr)))
                                           : static_cast<int>(std::lround(meta.duration_sec));
            std::wstring uploader = (parts.size() > 6 && !parts[6].empty() && parts[6] != "NA")
                                        ? utf8_to_wide(parts[6])
                                        : utf8_to_wide(meta.uploader);
            std::wstring title = (parts.size() > 7 && !parts[7].empty() && parts[7] != "NA")
                                     ? utf8_to_wide(parts[7])
                                     : utf8_to_wide(meta.title);

            final_title_u8 = wide_to_utf8(title);
            final_uploader_u8 = wide_to_utf8(uploader);
            if (dur_sec > 0) final_dur_sec = static_cast<double>(dur_sec);

            if (file_exists_w(downloaded_path)) {
                if (asr_hz <= 0) {
                    try {
                        metadb_handle_ptr probe_h = create_local_metadb_handle(downloaded_path);
                        if (probe_h.is_valid()) {
                            abort_callback_dummy dummy_abort;
                            input_info_reader::ptr reader;
                            input_entry::g_open_for_info_read(reader, nullptr, probe_h->get_path(), dummy_abort);
                            if (reader.is_valid()) {
                                file_info_impl probe_info;
                                reader->get_info(0, probe_info, dummy_abort);
                                t_int64 sr = probe_info.info_get_int("samplerate");
                                if (sr > 0) {
                                    asr_hz = static_cast<int>(sr);
                                }
                            }
                        }
                    } catch (...) {
                    }
                }
                std::wstring target_name = build_youtube_cache_filename(
                    ts, video_id, uploader, title, dur_sec, format_id, asr_hz, abr_kbps, ext);
                std::wstring target_full = join_path_w(cache_dir, target_name);
                if (move_file_replace_with_retry(downloaded_path, target_full, MOVEFILE_REPLACE_EXISTING, 20, 25)) {
                    final_path = target_full;
                } else {
                    DeleteFileW(downloaded_path.c_str());
                }
            }
        }

        if (final_path.empty()) {
            final_path = find_cached_youtube_audio(cache_dir, video_id);
        }
    } else {
        DeleteFileW(done_txt.c_str());
    }

    if (!final_path.empty() && file_exists_w(final_path)) {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto& rec = m_entries[video_id];
            if (!final_title_u8.empty()) rec.meta.title = final_title_u8;
            if (!final_uploader_u8.empty()) rec.meta.uploader = final_uploader_u8;
            if (final_dur_sec > 0.0) rec.meta.duration_sec = final_dur_sec;
            rec.state = YoutubeDownloadState::Done;
            rec.local_path = final_path;
            rec.in_progress = false;
        }
        m_cv.notify_all();
        push_live_info_hint_async(video_id);
        replace_playlist_items_async(video_id, final_path);
    } else if (live_stream_rejected) {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_entries[video_id].meta.is_live = true;
        }
        fail_download_and_crawl_next(video_id, "Live stream not supported");
    } else {
        fail_download_and_crawl_next(video_id, classify_ytdlp_error_reason(last_error_line, exit_code));
    }
}

void YoutubeManager::fail_download_and_crawl_next(const std::string& video_id, std::string error_msg) {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto& rec = m_entries[video_id];
        rec.state = YoutubeDownloadState::Error;
        rec.error_text = std::move(error_msg);
        rec.in_progress = false;
        m_errored_video_ids.insert(video_id);
    }
    m_cv.notify_all();
    push_live_info_hint_async(video_id);
    fb2k::inMainThread([video_id]() {
        YoutubeManager::instance().schedule_next_crawl_main_thread(video_id);
    });
}

void YoutubeManager::build_info_from_record_locked(const EntryRecord& rec, file_info& out_info) const {
    out_info.reset();
    if (rec.meta.duration_sec > 0.0) {
        out_info.set_length(rec.meta.duration_sec);
    }

    std::string prefix;
    switch (rec.state) {
        case YoutubeDownloadState::Querying:
            prefix = "[QUERYING] ";
            break;
        case YoutubeDownloadState::Queued:
            prefix = "[QUEUE] ";
            break;
        case YoutubeDownloadState::Preparing:
            prefix = "[WAIT] ";
            break;
        case YoutubeDownloadState::Sleeping:
            prefix = "[WAIT" + std::to_string(rec.wait_seconds > 0 ? rec.wait_seconds : 1) + "] ";
            break;
        case YoutubeDownloadState::Downloading:
            prefix = "[ETA " + (rec.eta_text.empty() ? std::string("00:00") : rec.eta_text) + "] ";
            break;
        case YoutubeDownloadState::Error:
            prefix = rec.error_text.empty() ? "[ERROR] " : ("[ERROR: " + rec.error_text + "] ");
            break;
        case YoutubeDownloadState::Done:
            prefix.clear();
            break;
    }

    const std::string watch = rec.meta.watch_url.empty() ? resolve_media_url("", rec.meta.video_id) : rec.meta.watch_url;
    const bool has_real_title =
        !rec.meta.title.empty() &&
        (rec.state == YoutubeDownloadState::Querying || rec.meta.title.rfind("Saving query...", 0) != 0);
    const std::string fallback_label =
        (!is_youtube_video_id(rec.meta.video_id) && !watch.empty()) ? watch : rec.meta.video_id;
    const std::string base_title = has_real_title
        ? rec.meta.title
        : (rec.state == YoutubeDownloadState::Querying ? std::string("Saving query...") : fallback_label);
    out_info.meta_set("TITLE", (prefix + base_title).c_str());
    if (!rec.meta.uploader.empty()) {
        out_info.meta_set("ARTIST", rec.meta.uploader.c_str());
        out_info.meta_set("ALBUM", rec.meta.uploader.c_str());
    }
    if (!rec.meta.upload_date.empty()) {
        out_info.meta_set("DATE", rec.meta.upload_date.c_str());
    }
    out_info.meta_set("COMMENT", watch.c_str());
    out_info.meta_set("PURL", watch.c_str());
    out_info.meta_set("YOUTUBE_ID", rec.meta.video_id.c_str());
    out_info.meta_set("YOUTUBE_URL", watch.c_str());
    out_info.info_set("codec", "YouTube (yt-dlp)");
}

void YoutubeManager::fill_file_info(
    const std::string& video_id,
    const std::string& fallback_watch_url,
    file_info& out_info) {

    std::lock_guard<std::mutex> lk(m_mutex);
    auto it = m_entries.find(video_id);
    if (it != m_entries.end()) {
        build_info_from_record_locked(it->second, out_info);
        return;
    }

    EntryRecord tmp;
    tmp.meta.video_id = video_id;
    tmp.meta.watch_url = resolve_media_url(fallback_watch_url, video_id);
    tmp.meta.title = video_id;
    tmp.state = YoutubeDownloadState::Queued;
    build_info_from_record_locked(tmp, out_info);
}

t_filestats YoutubeManager::next_hint_filestats() {
    t_filestats s;
    s.m_size = filesize_invalid;
    s.m_timestamp = filetimestamp_from_system_timer() + m_hint_seq.fetch_add(1, std::memory_order_relaxed);
    return s;
}

void YoutubeManager::push_live_info_hint_async(const std::string& video_id) {
    if (m_shutting_down.load(std::memory_order_acquire)) return;

    file_info_impl info;
    std::string watch_url;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_entries.find(video_id);
        if (it == m_entries.end()) return;
        watch_url = it->second.meta.watch_url;
        build_info_from_record_locked(it->second, info);
    }

    const std::string yt_url = watch_url.empty() ? make_yt_scheme_url(video_id) : make_yt_scheme_url(watch_url);
    const t_filestats stats = next_hint_filestats();
    fb2k::inMainThread([video_id, yt_url, info = std::move(info), stats]() {
        try {
            metadb_handle_list refresh_list;
            auto hints = metadb_hint_list_v3::create();

            metadb_handle_ptr handle;
            if (!yt_url.empty()) {
                metadb::get()->handle_create(handle, make_playable_location(yt_url.c_str(), 0));
                if (handle.is_valid()) {
                    hints->add_hint_forced(handle, info, stats, true);
                    refresh_list.add_item(handle);
                }
            }

            // Also update any matching yt+ handle currently present in playlists
            auto pm = playlist_manager::get();
            const t_size pl_count = pm->get_playlist_count();
            for (t_size pl = 0; pl < pl_count; ++pl) {
                const t_size item_count = pm->playlist_get_item_count(pl);
                for (t_size idx = 0; idx < item_count; ++idx) {
                    metadb_handle_ptr item;
                    if (!pm->playlist_get_item_handle(item, pl, idx) || item.is_empty()) continue;
                    const char* p = item->get_path();
                    if (!p || !is_yt_scheme_url(p) || is_yt_query_placeholder_url(p)) continue;
                    if (extract_video_id(p) == video_id && item != handle) {
                        hints->add_hint_forced(item, info, stats, true);
                        refresh_list.add_item(item);
                    }
                }
            }

            hints->on_done();
            if (refresh_list.get_count() > 0) {
                metadb_io::get()->dispatch_refresh(refresh_list);
            }
        } catch (...) {
        }
    });
}

void YoutubeManager::replace_playlist_items_async(const std::string& video_id, const std::wstring& local_path) {
    if (m_shutting_down.load(std::memory_order_acquire)) return;

    fb2k::inMainThread([video_id, local_path]() {
        try {
            metadb_handle_ptr local_handle = create_local_metadb_handle(local_path);
            if (local_handle.is_empty()) return;

            // Synchronously read local tags/length before replacing so UI & Waveform Minibar see complete info immediately
            bool loaded_sync = false;
            try {
                abort_callback_dummy dummy_abort;
                input_info_reader::ptr reader;
                input_entry::g_open_for_info_read(reader, nullptr, local_handle->get_path(), dummy_abort);
                if (reader.is_valid()) {
                    file_info_impl info;
                    reader->get_info(0, info, dummy_abort);
                    apply_forced_hint(local_handle, info, reader->get_file_stats(dummy_abort));
                    loaded_sync = true;
                }
            } catch (...) {
            }

            auto pm = playlist_manager::get();
            const t_size pl_count = pm->get_playlist_count();
            const t_size active_pl = pm->get_active_playlist();
            const t_size playing_pl = pm->get_playing_playlist();
            bool replaced_any = false;
            t_size replaced_pl = pfc_infinite;
            t_size replaced_idx = pfc_infinite;

            for (t_size pl = 0; pl < pl_count; ++pl) {
                const t_size item_count = pm->playlist_get_item_count(pl);
                for (t_size idx = 0; idx < item_count; ++idx) {
                    metadb_handle_ptr item;
                    if (!pm->playlist_get_item_handle(item, pl, idx) || item.is_empty()) continue;
                    const char* p = item->get_path();
                    if (!p || !is_youtube_url(p) || is_yt_query_placeholder_url(p)) continue;
                    if (extract_video_id(p) == video_id) {
                        const bool was_selected = pm->playlist_is_item_selected(pl, idx);
                        const bool was_focused = (pm->playlist_get_focus_item(pl) == idx);
                        pm->playlist_replace_item(pl, idx, local_handle);
                        replaced_any = true;
                        if (replaced_pl == pfc_infinite ||
                            pl == playing_pl ||
                            (replaced_pl != playing_pl && pl == active_pl)) {
                            replaced_pl = pl;
                            replaced_idx = idx;
                        }

                        // Re-trigger selection/focus notification so Waveform Minibar (mod) scans the new local file automatically
                        if (was_selected || was_focused) {
                            if (was_selected) {
                                pm->playlist_set_selection_single(pl, idx, false);
                            }
                            if (was_focused) {
                                pm->playlist_set_focus_item(pl, pfc_infinite);
                            }
                            if (was_selected) {
                                pm->playlist_set_selection_single(pl, idx, true);
                            }
                            if (was_focused) {
                                pm->playlist_set_focus_item(pl, idx);
                            }
                        }
                    }
                }
            }

            if (replaced_any) {
                metadb_io::get()->dispatch_refresh(local_handle);
                if (!loaded_sync) {
                    metadb_handle_list list;
                    list.add_item(local_handle);
                    load_info_background_async(list);
                }

                // If this video_id is currently playing as yt+https://..., seamlessly upgrade
                // foobar2000's Now Playing track to the real local file without stopping playsound.exe.
                if (replaced_pl != pfc_infinite && replaced_idx != pfc_infinite) {
                    auto pc = playback_control::get();
                    metadb_handle_ptr now_playing;
                    if (pc->is_playing() && !pc->is_paused() &&
                        pc->get_now_playing(now_playing) && now_playing.is_valid()) {
                        const char* np_path = now_playing->get_path();
                        if (np_path && is_youtube_url(np_path) && !is_yt_query_placeholder_url(np_path) &&
                            extract_video_id(np_path) == video_id) {
                            const int arm_res = arm_seamless_local_track_upgrade(local_handle, replaced_pl, replaced_idx);
                            if (arm_res == 1) {
                                // Seek is issued automatically by on_playback_new_track(local_handle)
                                pm->playlist_execute_default_action(replaced_pl, replaced_idx);
                            }
                        }
                    }
                }
            }

            // After finishing a download, schedule next crawl (Playback Queue -> target playlist wrap-around).
            YoutubeManager::instance().schedule_next_crawl_main_thread(video_id);
        } catch (...) {
        }
    });
}

void YoutubeManager::set_crawl_anchor(size_t playlist_idx, size_t item_idx) {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_crawl_playlist_idx = playlist_idx;
    m_crawl_cursor_idx = item_idx;
}

void YoutubeManager::on_track_playback_started(
    const std::string& video_id,
    const std::string& watch_url,
    bool is_fy_scheme) {
    if (video_id.empty() || m_shutting_down.load(std::memory_order_acquire)) return;
    if (is_fy_scheme) {
        ensure_registered_and_queued(video_id, resolve_media_url(watch_url, video_id));
    }
    fb2k::inMainThread([this, video_id, is_fy_scheme]() {
        if (m_shutting_down.load(std::memory_order_acquire)) return;
        try {
            auto pm = playlist_manager::get();
            t_size pl = pm->get_playing_playlist();
            if (pl == pfc_infinite) pl = pm->get_active_playlist();
            if (pl != pfc_infinite) {
                const t_size cnt = pm->playlist_get_item_count(pl);
                for (t_size i = 0; i < cnt; ++i) {
                    metadb_handle_ptr h;
                    if (pm->playlist_get_item_handle(h, pl, i) && h.is_valid() &&
                        extract_video_id(h->get_path()) == video_id) {
                        set_crawl_anchor(pl, i);
                        break;
                    }
                }
            }
            if (is_fy_scheme) {
                schedule_next_crawl_main_thread(video_id, false);
            }
        } catch (...) {
        }
    });
}

void YoutubeManager::schedule_next_crawl_main_thread(const std::string& finished_video_id, bool advance_cursor) {
    if (m_shutting_down.load(std::memory_order_acquire)) return;
    try {
        auto pm = playlist_manager::get();

        // 4-condition skip check shared by Playback Queue and playlist wrap-around scan
        auto extract_crawlable_target = [&](const metadb_handle_ptr& item, std::string& out_vid, std::string& out_url) -> bool {
            out_vid.clear();
            out_url.clear();
            if (item.is_empty()) return false;
            const char* p = item->get_path();
            if (!p || !is_yt_scheme_url(p) || is_yt_query_placeholder_url(p)) return false;
            std::string vid = extract_video_id(p);
            if (vid.empty() || vid == finished_video_id) return false;
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                if (m_errored_video_ids.count(vid) != 0) return false;
            }
            std::wstring cached_path;
            if (try_get_cached_local_file(vid, cached_path)) return false;
            out_vid = std::move(vid);
            out_url = resolve_media_url(p, out_vid);
            return !out_url.empty();
        };

        // 1. Check Playback Queue from head
        pfc::list_t<t_playback_queue_item> q;
        pm->queue_get_contents(q);
        for (t_size qi = 0; qi < q.get_count(); ++qi) {
            std::string q_vid;
            std::string q_url;
            if (extract_crawlable_target(q[qi].m_handle, q_vid, q_url)) {
                ensure_registered_and_queued(q_vid, q_url);
                return;
            }
        }

        // 2. Wrap-around scan on target playlist (cur_idx + 1 -> end -> 0 -> cur_idx)
        size_t pl = static_cast<size_t>(-1);
        size_t cursor = 0;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            pl = m_crawl_playlist_idx;
            cursor = m_crawl_cursor_idx;
        }
        if (pl == static_cast<size_t>(-1) || pl >= pm->get_playlist_count()) return;
        const t_size item_count = pm->playlist_get_item_count(pl);
        if (item_count == 0) return;

        const t_size start_idx = (cursor + 1) % item_count;
        for (t_size offset = 0; offset < item_count; ++offset) {
            const t_size idx = (start_idx + offset) % item_count;
            metadb_handle_ptr item;
            if (!pm->playlist_get_item_handle(item, pl, idx)) continue;
            std::string vid;
            std::string url;
            if (!extract_crawlable_target(item, vid, url)) continue;

            if (advance_cursor) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_crawl_cursor_idx = idx;
            }
            ensure_registered_and_queued(vid, url);
            return;
        }
    } catch (...) {
    }
}

void YoutubeManager::restore_pending_items_main_thread() {
    try {
        auto pm = playlist_manager::get();
        const t_size pl_count = pm->get_playlist_count();
        for (t_size pl = 0; pl < pl_count; ++pl) {
            const t_size item_count = pm->playlist_get_item_count(pl);
            for (t_size idx = 0; idx < item_count; ++idx) {
                metadb_handle_ptr item;
                if (!pm->playlist_get_item_handle(item, pl, idx) || item.is_empty()) continue;
                const char* p = item->get_path();
                if (!p || !is_yt_scheme_url(p)) continue;
                if (p[0] == 'f' || p[0] == 'F') continue; // Do not auto-crawl legacy fy+ items on startup

                std::string vid = extract_video_id(p);
                if (vid.empty()) continue;

                YoutubeTrackMeta meta;
                meta.video_id = vid;
                meta.watch_url = resolve_media_url(p, vid);
                file_info_impl info;
                if (item->get_info(info)) {
                    if (const char* t = info.meta_get("TITLE", 0)) {
                        std::string ts = t;
                        if (ts.size() > 2 && ts[0] == '[') {
                            size_t rb = ts.find("] ");
                            if (rb != std::string::npos) ts.erase(0, rb + 2);
                        }
                        meta.title = ts;
                    }
                    if (const char* a = info.meta_get("ARTIST", 0)) meta.uploader = a;
                    if (const char* d = info.meta_get("DATE", 0)) meta.upload_date = d;
                    if (info.get_length() > 0.0) meta.duration_sec = info.get_length();
                }

                std::wstring cached = register_and_enqueue(meta, false);
                if (!cached.empty()) {
                    replace_playlist_items_async(vid, cached);
                }
            }
        }
    } catch (...) {
    }
}

bool YoutubeManager::wait_for_local_file(
    const std::string& raw_or_yt_url,
    std::atomic<bool>& cancel_flag,
    std::wstring& out_local_path,
    std::wstring* out_error) {

    out_local_path.clear();
    if (out_error) out_error->clear();

    std::string vid = extract_video_id(raw_or_yt_url);
    if (vid.empty()) {
        if (out_error) *out_error = L"Could not extract YouTube video ID from URL.";
        return false;
    }

    YoutubeTrackMeta m;
    m.video_id = vid;
    m.watch_url = resolve_media_url(raw_or_yt_url, vid);
    std::wstring immediate = register_and_enqueue(m, true);
    if (!immediate.empty() && file_exists_w(immediate)) {
        out_local_path = immediate;
        return true;
    }

    std::unique_lock<std::mutex> lk(m_mutex);
    for (;;) {
        if (m_shutting_down.load(std::memory_order_acquire) ||
            cancel_flag.load(std::memory_order_acquire)) {
            if (out_error) *out_error = L"Cancelled while waiting for YouTube download.";
            return false;
        }

        auto it = m_entries.find(vid);
        if (it != m_entries.end()) {
            if (it->second.state == YoutubeDownloadState::Done && file_exists_w(it->second.local_path)) {
                out_local_path = it->second.local_path;
                return true;
            }
            if (it->second.state == YoutubeDownloadState::Error && !it->second.in_progress) {
                if (out_error) *out_error = utf8_to_wide(it->second.error_text);
                return false;
            }
        }

        m_cv.wait_for(lk, std::chrono::milliseconds(20));
    }
}


std::string YoutubeManager::allocate_query_token() {
    uint64_t seq = m_query_seq.fetch_add(1, std::memory_order_relaxed);
    return "q_" + std::to_string(seq);
}

void YoutubeManager::add_urls_to_active_playlist_async(std::vector<std::string> urls, bool insert_before_selection) {
    if (urls.empty() || m_shutting_down.load(std::memory_order_acquire)) return;

    auto run_on_main = [this, urls = std::move(urls), insert_before_selection]() {
        try {
            auto pm = playlist_manager::get();
            t_size pl = pm->get_active_playlist();
            if (pl == pfc_infinite) {
                pl = pm->create_playlist("Default", pfc_infinite, 0);
                pm->set_active_playlist(pl);
            }

            t_size item_count = pm->playlist_get_item_count(pl);
            t_size insert_pos = item_count;
            if (insert_before_selection && item_count > 0) {
                pfc::bit_array_bittable sel_mask(item_count);
                pm->playlist_get_selection_mask(pl, sel_mask);
                for (t_size i = 0; i < item_count; ++i) {
                    if (sel_mask[i]) {
                        insert_pos = i;
                        break;
                    }
                }
            }

            const std::wstring above_dir =
                cfg_save_to_above_dir.get() ? resolve_above_track_dir_w(pm, pl, insert_pos) : std::wstring();

            const bool want_autoplay = cfg_auto_play_on_add.get();
            bool autoplay_consumed = false;
            metadb_handle_list local_to_load;

            for (const std::string& raw_url : urls) {
                if (m_shutting_down.load(std::memory_order_acquire)) return;

                const bool is_playlist = is_youtube_playlist_only_url(raw_url);
                const std::string vid = is_playlist ? std::string() : extract_video_id(raw_url);

                if (!is_playlist && !vid.empty()) {
                    // Single video URL: insert 0ms row immediately
                    std::wstring cached;
                    if (try_get_cached_local_file(vid, cached, above_dir)) {
                        metadb_handle_ptr h = create_local_metadb_handle(cached);
                        if (h.is_valid()) {
                            metadb_handle_list single;
                            single.add_item(h);
                            t_size inserted = pm->playlist_insert_items(pl, insert_pos, single, pfc::bit_array_false());
                            local_to_load.add_item(h);
                            if (want_autoplay && !autoplay_consumed && inserted != pfc_infinite) {
                                autoplay_consumed = true;
                                focus_and_play_playlist_item(pm, pl, inserted);
                            }
                            if (inserted != pfc_infinite) insert_pos = inserted + 1;
                        }
                        continue;
                    }

                    // Register immediately in Querying state so 0ms row shows [QUERYING] Saving query...
                    const std::string resolved_watch = resolve_media_url(raw_url, vid);
                    {
                        std::lock_guard<std::mutex> lk(m_mutex);
                        auto& rec = m_entries[vid];
                        if (rec.meta.video_id.empty()) {
                            rec.meta.video_id = vid;
                            rec.meta.watch_url = resolved_watch;
                            rec.meta.title = "Saving query... (" + vid + ")";
                            rec.state = YoutubeDownloadState::Querying;
                        }
                        if (!above_dir.empty() && rec.target_save_dir.empty()) {
                            rec.target_save_dir = above_dir;
                        }
                    }

                    metadb_handle_ptr h = create_url_metadb_handle(make_yt_scheme_url(resolved_watch));
                    if (h.is_valid()) {
                        file_info_impl info;
                        fill_file_info(vid, resolved_watch, info);
                        apply_forced_hint(h, info, next_hint_filestats());

                        metadb_handle_list single;
                        single.add_item(h);
                        t_size inserted = pm->playlist_insert_items(pl, insert_pos, single, pfc::bit_array_false());
                        if (inserted != pfc_infinite) {
                            insert_pos = inserted + 1;
                            if (want_autoplay && !autoplay_consumed) {
                                // Skip -J double-invocation: jump straight into 20s early-play!
                                autoplay_consumed = true;
                                focus_and_play_playlist_item(pm, pl, inserted);
                            } else {
                                // Background metadata expand -> [QUEUE] <Title> -> crawler worker
                                std::lock_guard<std::mutex> tlk(m_threads_mutex);
                                m_threads.emplace_back([this, raw_url, vid, resolved_watch]() {
                                    std::vector<YoutubeTrackMeta> entries;
                                    std::string err;
                                    YoutubeTrackMeta meta;
                                    meta.video_id = vid;
                                    meta.watch_url = resolved_watch;
                                    if (expand_url(raw_url, entries, nullptr, nullptr, &err) && !entries.empty()) {
                                        meta = entries[0];
                                    }
                                    std::wstring c = register_and_enqueue(meta, false, false);
                                    if (!c.empty()) {
                                        replace_playlist_items_async(vid, c);
                                    } else {
                                        push_live_info_hint_async(vid);
                                        if (!meta.is_live) {
                                            start_crawler_if_needed(false);
                                        }
                                    }
                                });
                            }
                        }
                    }
                } else {
                    // Playlist URL: insert 0ms [QUERYING] placeholder row and expand asynchronously
                    std::string token = allocate_query_token();
                    metadb_handle_ptr h = create_url_metadb_handle(make_yt_query_placeholder_url(token));
                    if (h.is_valid()) {
                        file_info_impl info;
                        info.meta_set("TITLE", "[QUERYING] Saving query...");
                        info.info_set("codec", "YouTube (yt-dlp)");
                        apply_forced_hint(h, info, next_hint_filestats());

                        metadb_handle_list single;
                        single.add_item(h);
                        t_size inserted = pm->playlist_insert_items(pl, insert_pos, single, pfc::bit_array_false());
                        if (inserted != pfc_infinite) {
                            insert_pos = inserted + 1;
                            const bool play_this = (want_autoplay && !autoplay_consumed);
                            if (play_this) autoplay_consumed = true;
                            expand_placeholder_url_async(token, raw_url, play_this, above_dir);
                        }
                    }
                }
            }

            load_info_background_async(local_to_load);
        } catch (...) {
        }
    };

    if (core_api::is_main_thread()) {
        run_on_main();
    } else {
        fb2k::inMainThread(std::move(run_on_main));
    }
}

void YoutubeManager::expand_placeholder_url_async(
    const std::string& query_token,
    const std::string& raw_url,
    bool want_autoplay,
    const std::wstring& preferred_save_dir) {

    if (query_token.empty() || raw_url.empty() || m_shutting_down.load(std::memory_order_acquire)) return;

    std::lock_guard<std::mutex> tlk(m_threads_mutex);
    m_threads.emplace_back([this, query_token, raw_url, want_autoplay, preferred_save_dir]() {
        const std::string ph_url = make_yt_query_placeholder_url(query_token);
        const bool is_playlist = is_youtube_playlist_only_url(raw_url);
        const std::string direct_vid = is_playlist ? std::string() : extract_video_id(raw_url);

        // Fast path for single media URL with Auto-play ON: skip -J and jump straight to 20s early-play
        if (!is_playlist && !direct_vid.empty() && want_autoplay) {
            const std::string resolved_watch = resolve_media_url(raw_url, direct_vid);
            std::wstring cached;
            const bool has_cache = try_get_cached_local_file(direct_vid, cached, preferred_save_dir);
            if (!has_cache) {
                std::lock_guard<std::mutex> lk(m_mutex);
                auto& rec = m_entries[direct_vid];
                if (rec.meta.video_id.empty()) {
                    rec.meta.video_id = direct_vid;
                    rec.meta.watch_url = resolved_watch;
                    rec.meta.title = "Saving query... (" + direct_vid + ")";
                    rec.state = YoutubeDownloadState::Querying;
                }
                if (!preferred_save_dir.empty() && rec.target_save_dir.empty()) {
                    rec.target_save_dir = preferred_save_dir;
                }
            }

            // Wait briefly for foobar2000 playlist_loader to commit the placeholder item
            for (int attempt = 0; attempt < 40 && !m_shutting_down.load(std::memory_order_acquire); ++attempt) {
                std::atomic<bool> found{false};
                std::atomic<bool> done_check{false};
                fb2k::inMainThread([this, ph_url, direct_vid, resolved_watch, has_cache, cached, &found, &done_check]() {
                    try {
                        auto pm = playlist_manager::get();
                        t_size pl = pfc_infinite;
                        t_size idx = pfc_infinite;
                        if (find_playlist_item_by_exact_path(pm, ph_url, pl, idx)) {
                            metadb_handle_ptr target;
                            if (has_cache) {
                                target = create_local_metadb_handle(cached);
                            } else {
                                target = create_url_metadb_handle(make_yt_scheme_url(resolved_watch));
                                file_info_impl info;
                                fill_file_info(direct_vid, resolved_watch, info);
                                apply_forced_hint(target, info, next_hint_filestats());
                            }
                            if (target.is_valid()) {
                                pm->playlist_replace_item(pl, idx, target);
                                focus_and_play_playlist_item(pm, pl, idx);
                            }
                            found.store(true);
                        }
                    } catch (...) {
                    }
                    done_check.store(true);
                });
                while (!done_check.load() && !m_shutting_down.load(std::memory_order_acquire)) Sleep(10);
                if (found.load()) return;
                Sleep(50);
            }
            return;
        }

        // Expand playlist or non-autoplay single video via yt-dlp -J --flat-playlist
        std::vector<YoutubeTrackMeta> entries;
        std::string pl_title;
        std::string err;
        if (!expand_url(raw_url, entries, &pl_title, nullptr, &err) || entries.empty()) {
            FB2K_console_formatter() << "foo_yt-dlp: Failed to expand YouTube URL ("
                                     << raw_url.c_str() << "): " << err.c_str();
            const std::string err_title =
                "[ERROR: " + (err.empty() ? std::string("Query failed") : err) + "] " + strip_yt_scheme(raw_url);
            fb2k::inMainThread([this, ph_url, err_title]() {
                try {
                    metadb_handle_ptr h = create_url_metadb_handle(ph_url);
                    if (h.is_valid()) {
                        file_info_impl info;
                        info.meta_set("TITLE", err_title.c_str());
                        apply_forced_hint(h, info, next_hint_filestats());
                        metadb_io::get()->dispatch_refresh(h);
                    }
                } catch (...) {
                }
            });
            return;
        }

        struct PreparedItem {
            std::wstring cached_local;
            YoutubeTrackMeta meta;
        };
        std::vector<PreparedItem> prepared;
        prepared.reserve(entries.size());

        // Register all items as Queued WITHOUT starting crawler yet so playlist shows [QUEUE] cleanly first
        for (const auto& e : entries) {
            if (!preferred_save_dir.empty()) {
                std::lock_guard<std::mutex> lk(m_mutex);
                auto& rec = m_entries[e.video_id];
                if (rec.target_save_dir.empty()) {
                    rec.target_save_dir = preferred_save_dir;
                }
            }
            std::wstring cached;
            if (!try_get_cached_local_file(e.video_id, cached, preferred_save_dir)) {
                cached = register_and_enqueue(e, false, false);
            }
            prepared.push_back(PreparedItem{ cached, e });
        }

        fb2k::inMainThread([this, ph_url, prepared = std::move(prepared), want_autoplay]() {
            try {
                auto pm = playlist_manager::get();
                t_size target_pl = pfc_infinite;
                t_size target_idx = pfc_infinite;

                if (find_playlist_item_by_exact_path(pm, ph_url, target_pl, target_idx)) {
                    pm->playlist_remove_items(target_pl, pfc::bit_array_one(target_idx));
                } else {
                    target_pl = pm->get_active_playlist();
                    if (target_pl == pfc_infinite) {
                        target_pl = pm->create_playlist("Default", pfc_infinite, 0);
                        pm->set_active_playlist(target_pl);
                    }
                    target_idx = pm->playlist_get_item_count(target_pl);
                }

                metadb_handle_list handles;
                metadb_handle_list local_to_load;
                auto hints = metadb_hint_list_v3::create();
                const t_filestats stats = next_hint_filestats();

                for (const auto& item : prepared) {
                    if (!item.cached_local.empty()) {
                        metadb_handle_ptr h = create_local_metadb_handle(item.cached_local);
                        if (h.is_valid()) {
                            handles.add_item(h);
                            local_to_load.add_item(h);
                        }
                    } else {
                        std::string target_url = item.meta.watch_url.empty()
                                                     ? make_yt_scheme_url(item.meta.video_id)
                                                     : make_yt_scheme_url(item.meta.watch_url);
                        metadb_handle_ptr h = create_url_metadb_handle(target_url);
                        if (h.is_valid()) {
                            file_info_impl info;
                            fill_file_info(item.meta.video_id, item.meta.watch_url, info);
                            hints->add_hint_forced(h, info, stats, true);
                            handles.add_item(h);
                        }
                    }
                }

                hints->on_done();
                t_size inserted = pfc_infinite;
                if (handles.get_count() > 0) {
                    inserted = pm->playlist_insert_items(target_pl, target_idx, handles, pfc::bit_array_false());
                    metadb_io::get()->dispatch_refresh(handles);
                }
                load_info_background_async(local_to_load);

                if (want_autoplay && inserted != pfc_infinite) {
                    focus_and_play_playlist_item(pm, target_pl, inserted);
                }

                // Now start background crawler for all queued items
                start_crawler_if_needed(false);
            } catch (...) {
            }
        });
    });
}

} // namespace fb2k_playsound
