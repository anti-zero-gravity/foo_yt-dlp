#include "stdafx.h"
#include "config.h"
#include "guids.h"
#include "youtube_manager.h"
#include "youtube_utils.h"

#include <shellapi.h>
#include <SDK/input_impl.h>
#include <SDK/playlist_loader.h>
#include <SDK/link_resolver.h>
#include <SDK/menu.h>
#include <SDK/contextmenu.h>
#include <SDK/playlist.h>
#include <SDK/playback_control.h>

namespace fb2k_playsound {

namespace {

std::string read_clipboard_utf8() {
    if (!OpenClipboard(nullptr)) return {};
    std::string result;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ptr) {
            result = wide_to_utf8(ptr);
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return result;
}

void trigger_add_from_clipboard(bool insert_before_selection) {
    std::string clip = read_clipboard_utf8();
    auto urls = extract_youtube_urls_from_text(clip);
    if (urls.empty()) {
        FB2K_console_formatter() << "foo_yt-dlp: No YouTube URL found in clipboard.";
        ::MessageBoxW(
            core_api::get_main_window(),
            L"No YouTube URL was found in the clipboard.\nCopy a YouTube video or playlist URL first.",
            L"yt-dlp Audio Bridge: Add YouTube URL",
            MB_OK | MB_ICONINFORMATION);
        return;
    }
    FB2K_console_formatter() << "foo_yt-dlp: Queuing " << static_cast<uint32_t>(urls.size())
                             << " YouTube URL(s) from clipboard...";
    YoutubeManager::instance().add_urls_to_active_playlist_async(std::move(urls), insert_before_selection);
}

// ============================================================================
// 1. youtube_input: handles yt+https://www.youtube.com/watch?v=<id> & yt_query placeholders
// ============================================================================

class youtube_input : public input_stubs {
public:
    void open(service_ptr_t<file> p_filehint, const char* p_path, t_input_open_reason p_reason, abort_callback& p_abort) {
        (void)p_filehint;
        p_abort.check();
        if (p_reason == input_open_info_write) {
            throw exception_tagging_unsupported();
        }
        if (!p_path || !is_yt_scheme_url(p_path)) {
            throw exception_io_unsupported_format();
        }
        m_delegate.release();
        m_is_placeholder = is_yt_query_placeholder_url(p_path);
        if (m_is_placeholder) {
            m_video_id.clear();
            m_watch_url = p_path;
            return;
        }
        m_video_id = extract_video_id(p_path);
        if (m_video_id.empty()) {
            throw exception_io_unsupported_format();
        }
        m_watch_url = make_watch_url(m_video_id);
        m_is_fy_scheme = (_strnicmp(p_path, "fy+http", 7) == 0);
        if (!m_is_fy_scheme) {
            YoutubeManager::instance().ensure_registered_and_queued(m_video_id, m_watch_url);
        }
    }

    void get_info(file_info& p_info, abort_callback& p_abort) {
        p_abort.check();
        if (m_is_placeholder) {
            p_info.reset();
            p_info.meta_set("TITLE", "[QUERYING] Saving query...");
            p_info.info_set("codec", "YouTube (yt-dlp)");
            return;
        }
        YoutubeManager::instance().fill_file_info(m_video_id, m_watch_url, p_info);
    }

    t_filestats2 get_stats2(unsigned f, abort_callback& a) {
        (void)f;
        a.check();
        t_filestats2 s;
        s.m_size = filesize_invalid;
        s.m_timestamp = YoutubeManager::instance().next_hint_filestats().m_timestamp;
        return s;
    }

    void decode_initialize(unsigned p_flags, abort_callback& p_abort) {
        p_abort.check();
        m_delegate.release();
        const bool is_playback = (p_flags & input_flag_playback) != 0;

        if (m_is_placeholder) {
            if (!is_playback) {
                throw exception_io_data("YouTube query placeholder");
            }
            m_total_samples = static_cast<uint64_t>(kDummySampleRate);
            m_pos_samples = 0;
            return;
        }

        if (m_is_fy_scheme && is_playback && !m_video_id.empty()) {
            YoutubeManager::instance().ensure_registered_and_queued(m_video_id, m_watch_url);
            const std::string cur_vid = m_video_id;
            fb2k::inMainThread([cur_vid]() {
                auto pm = playlist_manager::get();
                metadb_handle_ptr next_h;
                pfc::list_t<t_playback_queue_item> q;
                pm->queue_get_contents(q);
                if (q.get_count() > 0 && q[0].m_handle.is_valid()) {
                    next_h = q[0].m_handle;
                } else {
                    t_size pl = pm->get_playing_playlist();
                    if (pl == pfc_infinite) pl = pm->get_active_playlist();
                    if (pl == pfc_infinite) return;
                    const t_size cnt = pm->playlist_get_item_count(pl);
                    t_size cur_idx = pfc_infinite;
                    for (t_size i = 0; i < cnt; ++i) {
                        metadb_handle_ptr h;
                        if (!pm->playlist_get_item_handle(h, pl, i) || !h.is_valid()) continue;
                        if (extract_video_id(h->get_path()) == cur_vid) {
                            cur_idx = i;
                            YoutubeManager::instance().set_crawl_anchor(pl, i);
                            break;
                        }
                    }
                    if (cur_idx != pfc_infinite && cur_idx + 1 < cnt) {
                        pm->playlist_get_item_handle(next_h, pl, cur_idx + 1);
                    }
                }
                if (next_h.is_valid()) {
                    const char* np = next_h->get_path();
                    if (np && is_yt_scheme_url(np) && !is_yt_query_placeholder_url(np)) {
                        std::string next_vid = extract_video_id(np);
                        std::wstring dummy_local;
                        if (!next_vid.empty() && next_vid != cur_vid && !YoutubeManager::instance().try_get_cached_local_file(next_vid, dummy_local)) {
                            YoutubeManager::instance().ensure_registered_and_queued(next_vid, make_watch_url(next_vid));
                        }
                    }
                }
            });
        }

        if (!m_video_id.empty()) {
            std::wstring local_path;
            if (YoutubeManager::instance().try_get_cached_local_file(m_video_id, local_path)) {
                try {
                    pfc::string8 canonical;
                    filesystem::g_get_canonical_path(wide_to_utf8(local_path).c_str(), canonical);
                    input_entry::g_open_for_decoding(m_delegate, nullptr, canonical.c_str(), p_abort);
                    if (m_delegate.is_valid()) {
                        m_delegate->initialize(0, p_flags, p_abort);
                        return;
                    }
                } catch (const exception_aborted&) {
                    m_delegate.release();
                    throw;
                } catch (...) {
                    m_delegate.release();
                }
            } else if (!is_playback) {
                // Do not feed dummy silence to waveform scanners before local .webm is ready
                throw exception_io_data("YouTube audio not yet cached");
            }
        }

        file_info_impl info;
        YoutubeManager::instance().fill_file_info(m_video_id, m_watch_url, info);
        double len = info.get_length();
        if (len <= 0.0) len = 3600.0;
        m_total_samples = static_cast<uint64_t>(len * static_cast<double>(kDummySampleRate));
        m_pos_samples = 0;
    }

    bool decode_run(audio_chunk& p_chunk, abort_callback& p_abort) {
        p_abort.check();
        if (m_delegate.is_valid()) {
            return m_delegate->run(p_chunk, p_abort);
        }
        if (m_pos_samples >= m_total_samples) return false;
        constexpr uint64_t kChunkSamples = 4800; // 100ms
        uint64_t rem = m_total_samples - m_pos_samples;
        uint64_t n = (rem < kChunkSamples) ? rem : kChunkSamples;
        p_chunk.set_srate(kDummySampleRate);
        p_chunk.set_channels(2, audio_chunk::channel_config_stereo);
        p_chunk.set_silence(static_cast<t_size>(n));
        m_pos_samples += n;
        return true;
    }

    void decode_seek(double p_seconds, abort_callback& p_abort) {
        p_abort.check();
        if (m_delegate.is_valid()) {
            m_delegate->seek(p_seconds, p_abort);
            return;
        }
        if (p_seconds < 0.0) p_seconds = 0.0;
        uint64_t target = static_cast<uint64_t>(p_seconds * static_cast<double>(kDummySampleRate));
        m_pos_samples = (target < m_total_samples) ? target : m_total_samples;
    }

    bool decode_can_seek() {
        if (m_delegate.is_valid()) return m_delegate->can_seek();
        return true;
    }

    void retag(const file_info&, abort_callback&) {
        throw exception_tagging_unsupported();
    }

    void remove_tags(abort_callback&) {
        throw exception_tagging_unsupported();
    }

    static bool g_is_our_content_type(const char*) { return false; }

    static bool g_is_our_path(const char* p_path, const char*) {
        return p_path && is_yt_scheme_url(p_path);
    }

    static GUID g_get_guid() { return guid_input_youtube; }
    static const char* g_get_name() { return "yt-dlp Audio Bridge YouTube"; }

private:
    static constexpr uint32_t kDummySampleRate = 48000;
    bool        m_is_placeholder = false;
    bool        m_is_fy_scheme = false;
    std::string m_video_id;
    std::string m_watch_url;
    uint64_t    m_total_samples = 0;
    uint64_t    m_pos_samples = 0;
    input_decoder::ptr m_delegate;
};

static input_singletrack_factory_t<youtube_input> g_youtube_input_factory;

// ============================================================================
// 2. youtube_playlist_loader: intercepts browser Drag&Drop / Add Location (text/html)
// ============================================================================

class youtube_playlist_loader : public playlist_loader {
public:
    void open(
        const char* p_path,
        const service_ptr_t<file>& p_file,
        playlist_loader_callback::ptr p_callback,
        abort_callback& p_abort) override {

        (void)p_file;
        p_abort.check();
        if (!p_path || !is_youtube_url(p_path)) {
            throw exception_io_unsupported_format();
        }

        // Return a 0ms [QUERYING] placeholder row immediately, then expand & replace asynchronously
        std::string token = YoutubeManager::instance().allocate_query_token();
        std::string ph_url = make_yt_query_placeholder_url(token);
        metadb_handle_ptr h;
        p_callback->handle_create(h, make_playable_location(ph_url.c_str(), 0));
        file_info_impl info;
        info.meta_set("TITLE", "[QUERYING] Saving query...");
        info.info_set("codec", "YouTube (yt-dlp)");
        p_callback->on_entry_info(
            h,
            playlist_loader_callback::entry_from_playlist,
            YoutubeManager::instance().next_hint_filestats(),
            info,
            true);

        YoutubeManager::instance().expand_placeholder_url_async(
            token,
            p_path,
            cfg_auto_play_on_add.get());
    }

    void write(const char*, const service_ptr_t<file>&, metadb_handle_list_cref, abort_callback&) override {
        throw exception_io_unsupported_format();
    }

    const char* get_extension() override { return ""; }
    bool can_write() override { return false; }

    bool is_our_content_type(const char* p_content_type) override {
        if (!p_content_type) return false;
        return _strnicmp(p_content_type, "text/html", 9) == 0;
    }

    bool is_associatable() override { return false; }
};

static service_factory_single_t<youtube_playlist_loader> g_youtube_playlist_loader_factory;

// ============================================================================
// 3. youtube_link_resolver: fallback if built-in HTTP client got 403/failed before playlist_loader
// ============================================================================

class youtube_link_resolver : public link_resolver {
public:
    bool is_our_path(const char* p_path, const char*) override {
        return p_path && !is_yt_scheme_url(p_path) && is_youtube_url(p_path);
    }

    void resolve(service_ptr_t<file>, const char* p_path, pfc::string_base& p_out, abort_callback& p_abort) override {
        p_abort.check();
        if (!p_path || !is_youtube_url(p_path)) {
            throw exception_io_unsupported_format();
        }
        if (is_youtube_playlist_only_url(p_path)) {
            YoutubeManager::instance().add_urls_to_active_playlist_async({ std::string(p_path) });
            throw exception_io_unsupported_format();
        }
        std::string vid = extract_video_id(p_path);
        if (vid.empty()) {
            throw exception_io_unsupported_format();
        }
        std::string yt_url = make_yt_scheme_watch_url(vid);
        YoutubeManager::instance().ensure_registered_and_queued(vid, make_watch_url(vid));
        p_out = yt_url.c_str();
    }
};

static service_factory_single_t<youtube_link_resolver> g_youtube_link_resolver_factory;

// ============================================================================
// 4. File menu & Playlist Context menu:
//    - "Add YouTube URL from Clipboard"
//    - "Auto-play on Add" (checked toggle)
// ============================================================================

class youtube_clipboard_mainmenu : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 3; }

    GUID get_command(t_uint32 p_index) override {
        if (p_index == 0) return guid_mainmenu_add_youtube_url;
        if (p_index == 1) return guid_mainmenu_toggle_autoplay;
        return guid_mainmenu_toggle_save_above;
    }

    void get_name(t_uint32 p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Add YouTube URL from Clipboard";
        } else if (p_index == 1) {
            p_out = "Auto-play on Add";
        } else {
            p_out = "Save to Above Track's Folder";
        }
    }

    bool get_description(t_uint32 p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Adds YouTube video or playlist URL(s) from the clipboard to the active playlist via yt-dlp.";
        } else if (p_index == 1) {
            p_out = "Automatically starts 20s early-play when a YouTube URL is added.";
        } else {
            p_out = "Saves downloaded YouTube audio into the folder of the track directly above the insertion point (falls back to WebM Cache if unavailable).";
        }
        return true;
    }

    bool get_display(t_uint32 p_index, pfc::string_base& p_text, t_uint32& p_flags) override {
        get_name(p_index, p_text);
        if (p_index == 1) {
            p_flags = cfg_auto_play_on_add.get() ? mainmenu_commands::flag_checked : 0;
        } else if (p_index == 2) {
            p_flags = cfg_save_to_above_dir.get() ? mainmenu_commands::flag_checked : 0;
        } else {
            p_flags = 0;
        }
        return true;
    }

    GUID get_parent() override {
        return mainmenu_groups::file_open;
    }

    void execute(t_uint32 p_index, service_ptr_t<service_base>) override {
        if (p_index == 0) {
            trigger_add_from_clipboard(true);
        } else if (p_index == 1) {
            cfg_auto_play_on_add = !cfg_auto_play_on_add.get();
        } else {
            cfg_save_to_above_dir = !cfg_save_to_above_dir.get();
        }
    }
};

static mainmenu_commands_factory_t<youtube_clipboard_mainmenu> g_youtube_clipboard_mainmenu_factory;

std::string extract_first_http_url(const char* text) {
    if (!text || !*text) return {};
    std::string s(text);
    size_t pos = s.find("https://");
    if (pos == std::string::npos) pos = s.find("http://");
    if (pos == std::string::npos) return {};
    size_t end = pos;
    while (end < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[end]);
        if (c <= 0x20 || c == '"' || c == '\'' || c == '<' || c == '>' || c == ')' || c == ']') break;
        ++end;
    }
    return (end > pos + 8) ? s.substr(pos, end - pos) : std::string();
}

std::string resolve_track_browser_url(const metadb_handle_ptr& track) {
    if (track.is_empty()) return {};
    const char* path = track->get_path();
    if (path && *path) {
        if (is_youtube_url(path) && !is_yt_query_placeholder_url(path)) {
            std::string vid = extract_video_id(path);
            if (!vid.empty()) return make_watch_url(vid);
            if (_strnicmp(path, "yt+http", 7) == 0 || _strnicmp(path, "fy+http", 7) == 0) {
                return std::string(path + 3);
            }
            return std::string(path);
        }
        if (_strnicmp(path, "https://", 8) == 0 || _strnicmp(path, "http://", 7) == 0) {
            return std::string(path);
        }
    }

    file_info_impl info;
    if (track->get_info(info)) {
        static const char* const kUrlFields[] = { "PURL", "WWW", "URL", "WEBPAGE", "COMMENT", "DESCRIPTION" };
        for (const char* field : kUrlFields) {
            const t_size n = info.meta_get_count_by_name(field);
            for (t_size i = 0; i < n; ++i) {
                std::string found = extract_first_http_url(info.meta_get(field, i));
                if (!found.empty()) return found;
            }
        }
    }

    // Fallback: extract [video_id] from cached YouTube filename "{ts}_[{id}][...].ext"
    if (path && *path) {
        std::string p(path);
        size_t slash = p.find_last_of("/\\");
        std::string fname = (slash != std::string::npos) ? p.substr(slash + 1) : p;
        size_t pos = fname.find("_[");
        if (pos != std::string::npos && pos + 2 + 11 + 2 <= fname.size()) {
            std::string cand = fname.substr(pos + 2, 11);
            bool valid_id = (fname[pos + 13] == ']' && fname[pos + 14] == '[');
            for (char c : cand) {
                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
                    valid_id = false;
                    break;
                }
            }
            if (valid_id) {
                return make_watch_url(cand);
            }
        }
    }
    return {};
}

// Root-level 1-click item: "Add YouTube URL from Clipboard"
class youtube_clipboard_contextmenu_root : public contextmenu_item_simple {
public:
    unsigned get_num_items() override { return 1; }

    void get_item_name(unsigned, pfc::string_base& p_out) override {
        p_out = "Add YouTube URL from Clipboard";
    }

    void context_command(unsigned, metadb_handle_list_cref, const GUID&) override {
        trigger_add_from_clipboard(true);
    }

    GUID get_item_guid(unsigned) override {
        return guid_contextmenu_add_youtube_url;
    }

    bool get_item_description(unsigned, pfc::string_base& p_out) override {
        p_out = "Adds YouTube URL(s) from the clipboard immediately before the selected track.";
        return true;
    }

    GUID get_parent() override {
        return contextmenu_groups::root;
    }
};

static contextmenu_item_factory_t<youtube_clipboard_contextmenu_root> g_youtube_clipboard_contextmenu_root_factory;

// 1-row popup submenu: "YT-DLP" -> Open URL in Browser / Auto-play on Add / Save to Above Track's Folder
static contextmenu_group_popup_factory g_ytdlp_contextmenu_group(
    guid_contextmenu_group_ytdlp,
    contextmenu_groups::root,
    "yt-dlp");

class youtube_ytdlp_submenu : public contextmenu_item_simple {
public:
    unsigned get_num_items() override { return 3; }

    void get_item_name(unsigned p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Open URL in Browser";
        } else if (p_index == 1) {
            p_out = "Auto-play on Add";
        } else {
            p_out = "Save to Above Track's Folder";
        }
    }

    bool context_get_display(
        unsigned p_index,
        metadb_handle_list_cref p_data,
        pfc::string_base& p_out,
        unsigned& p_displayflags,
        const GUID&) override {
        get_item_name(p_index, p_out);
        if (p_index == 0) {
            bool has_url = false;
            const t_size cnt = p_data.get_count();
            for (t_size i = 0; i < cnt && i < 16; ++i) {
                if (!resolve_track_browser_url(p_data[i]).empty()) {
                    has_url = true;
                    break;
                }
            }
            p_displayflags = has_url ? 0 : FLAG_DISABLED_GRAYED;
        } else if (p_index == 1) {
            p_displayflags = cfg_auto_play_on_add.get() ? FLAG_CHECKED : 0;
        } else {
            p_displayflags = cfg_save_to_above_dir.get() ? FLAG_CHECKED : 0;
        }
        return true;
    }

    bool get_display_data(
        unsigned n,
        metadb_handle_list_cref data,
        pfc::string_base& p_out,
        unsigned& displayflags,
        const GUID& caller) override {
        return context_get_display(n, data, p_out, displayflags, caller);
    }

    void context_command(unsigned p_index, metadb_handle_list_cref p_data, const GUID&) override {
        if (p_index == 0) {
            const std::wstring browser_exe = get_effective_browser_exe_w();
            std::vector<std::string> opened;
            const t_size cnt = p_data.get_count();
            for (t_size i = 0; i < cnt && opened.size() < 10; ++i) {
                std::string url = resolve_track_browser_url(p_data[i]);
                if (url.empty()) continue;
                bool dup = false;
                for (const auto& u : opened) {
                    if (u == url) { dup = true; break; }
                }
                if (dup) continue;
                opened.push_back(url);
                open_url_in_browser(utf8_to_wide(url), browser_exe);
            }
        } else if (p_index == 1) {
            cfg_auto_play_on_add = !cfg_auto_play_on_add.get();
        } else {
            cfg_save_to_above_dir = !cfg_save_to_above_dir.get();
        }
    }

    GUID get_item_guid(unsigned p_index) override {
        if (p_index == 0) return guid_contextmenu_open_url_browser;
        if (p_index == 1) return guid_contextmenu_toggle_autoplay;
        return guid_contextmenu_toggle_save_above;
    }

    bool get_item_description(unsigned p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Opens the selected track's URL in the configured browser (or default browser).";
        } else if (p_index == 1) {
            p_out = "Automatically starts 20s early-play when a YouTube URL is added.";
        } else {
            p_out = "Saves downloaded YouTube audio into the folder of the track directly above the insertion point (falls back to WebM Cache if unavailable).";
        }
        return true;
    }

    GUID get_parent() override {
        return guid_contextmenu_group_ytdlp;
    }
};

static contextmenu_item_factory_t<youtube_ytdlp_submenu> g_youtube_ytdlp_submenu_factory;

std::wstring track_to_local_native_path_w(const metadb_handle_ptr& track) {
    if (track.is_empty()) return {};
    std::wstring native = fb2k_location_to_local_native_path_w(track->get_path());
    return (!native.empty() && file_exists_w(native)) ? native : std::wstring();
}

void remove_tracks_and_delete_files(metadb_handle_list_cref p_data, bool permanent_delete) {
    const t_size count = p_data.get_count();
    if (count == 0) return;

    // Collect deduplicated local files on disk
    std::vector<std::wstring> files_to_delete;
    for (t_size i = 0; i < count; ++i) {
        std::wstring native = track_to_local_native_path_w(p_data[i]);
        if (native.empty()) continue;
        bool dup = false;
        for (const auto& f : files_to_delete) {
            if (_wcsicmp(f.c_str(), native.c_str()) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup) files_to_delete.push_back(std::move(native));
    }

    if (permanent_delete) {
        std::wstring msg;
        if (!files_to_delete.empty()) {
            msg = L"Permanently delete " + std::to_wstring(files_to_delete.size()) +
                  L" file(s) from disk and remove from playlist?\n\nThis cannot be undone.";
        } else {
            msg = L"Remove " + std::to_wstring(count) + L" item(s) from playlist?";
        }
        if (show_centered_messagebox(
                core_api::get_main_window(),
                msg.c_str(),
                L"yt-dlp Audio Bridge: Delete Permanently",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            return;
        }
    }

    // Stop playback first if any selected track is currently playing so file handles are released
    try {
        auto pc = playback_control::get();
        metadb_handle_ptr np;
        if (pc->is_playing() && pc->get_now_playing(np) && np.is_valid()) {
            for (t_size i = 0; i < count; ++i) {
                if (p_data[i] == np) {
                    pc->stop();
                    Sleep(50);
                    break;
                }
            }
        }
    } catch (...) {
    }

    // Remove selected items from active playlist
    try {
        auto pm = playlist_manager::get();
        const t_size pl = pm->get_active_playlist();
        if (pl != pfc_infinite) {
            const t_size item_count = pm->playlist_get_item_count(pl);
            pfc::bit_array_bittable sel_mask(item_count);
            pm->playlist_get_selection_mask(pl, sel_mask);

            bool any_selected = false;
            for (t_size i = 0; i < item_count; ++i) {
                if (sel_mask[i]) { any_selected = true; break; }
            }
            if (any_selected) {
                pm->playlist_remove_items(pl, sel_mask);
            } else {
                // Fallback: remove items matching handles in p_data
                pfc::bit_array_bittable match_mask(item_count);
                bool any_match = false;
                for (t_size i = 0; i < item_count; ++i) {
                    metadb_handle_ptr h;
                    if (!pm->playlist_get_item_handle(h, pl, i) || h.is_empty()) continue;
                    for (t_size j = 0; j < count; ++j) {
                        if (h == p_data[j]) {
                            match_mask.set(i, true);
                            any_match = true;
                            break;
                        }
                    }
                }
                if (any_match) {
                    pm->playlist_remove_items(pl, match_mask);
                }
            }
        }
    } catch (...) {
    }

    if (files_to_delete.empty()) return;

    if (!permanent_delete) {
        // Batch move to Windows Recycle Bin
        std::wstring from_buf;
        for (const auto& f : files_to_delete) {
            from_buf.append(f);
            from_buf.push_back(L'\0');
        }
        from_buf.push_back(L'\0');

        SHFILEOPSTRUCTW op{};
        op.hwnd = core_api::get_main_window();
        op.wFunc = FO_DELETE;
        op.pFrom = from_buf.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
        int rc = SHFileOperationW(&op);
        if (rc != 0) {
            FB2K_console_formatter() << "foo_yt-dlp: Failed to send file(s) to Recycle Bin (code=" << rc << ").";
        }
    } else {
        // Permanently delete each file (with brief retry for recently closed handles)
        int failed = 0;
        for (const auto& f : files_to_delete) {
            bool deleted = false;
            for (int attempt = 0; attempt < 10; ++attempt) {
                if (DeleteFileW(f.c_str())) {
                    deleted = true;
                    break;
                }
                DWORD err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
                    deleted = true;
                    break;
                }
                Sleep(20);
            }
            if (!deleted) ++failed;
        }
        if (failed > 0) {
            FB2K_console_formatter() << "foo_yt-dlp: Failed to permanently delete " << failed << " file(s).";
        }
    }
}

// Subgroup inside "YT-DLP" creates an automatic separator line above the delete actions
static contextmenu_group_factory g_ytdlp_delete_subgroup(
    guid_contextmenu_group_ytdlp_delete,
    guid_contextmenu_group_ytdlp,
    100.0);

class youtube_ytdlp_delete_submenu : public contextmenu_item_simple {
public:
    unsigned get_num_items() override { return 2; }

    void get_item_name(unsigned p_index, pfc::string_base& p_out) override {
        p_out = (p_index == 0) ? "Remove & Send to Recycle Bin" : "Remove & Delete Permanently";
    }

    void context_command(unsigned p_index, metadb_handle_list_cref p_data, const GUID&) override {
        remove_tracks_and_delete_files(p_data, p_index == 1);
    }

    GUID get_item_guid(unsigned p_index) override {
        return (p_index == 0) ? guid_contextmenu_remove_recycle : guid_contextmenu_remove_delete_perm;
    }

    bool get_item_description(unsigned p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Removes selected track(s) from the playlist and moves local file(s) to the Recycle Bin.";
        } else {
            p_out = "Removes selected track(s) from the playlist and permanently deletes local file(s) from disk.";
        }
        return true;
    }

    GUID get_parent() override {
        return guid_contextmenu_group_ytdlp_delete;
    }
};

static contextmenu_item_factory_t<youtube_ytdlp_delete_submenu> g_youtube_ytdlp_delete_submenu_factory;

} // namespace
} // namespace fb2k_playsound
