#include "stdafx.h"
#include "config.h"
#include "guids.h"
#include "youtube_manager.h"
#include "youtube_utils.h"

#include <SDK/input_impl.h>
#include <SDK/playlist_loader.h>
#include <SDK/link_resolver.h>
#include <SDK/menu.h>
#include <SDK/contextmenu.h>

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
            L"YT-DLP Audio Bridge: Add YouTube URL",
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
        YoutubeManager::instance().ensure_registered_and_queued(m_video_id, m_watch_url);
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
    static const char* g_get_name() { return "YT-DLP Audio Bridge YouTube"; }

private:
    static constexpr uint32_t kDummySampleRate = 48000;
    bool        m_is_placeholder = false;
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
    t_uint32 get_command_count() override { return 2; }

    GUID get_command(t_uint32 p_index) override {
        return (p_index == 0) ? guid_mainmenu_add_youtube_url : guid_mainmenu_toggle_autoplay;
    }

    void get_name(t_uint32 p_index, pfc::string_base& p_out) override {
        p_out = (p_index == 0) ? "Add YouTube URL from Clipboard" : "Auto-play on Add";
    }

    bool get_description(t_uint32 p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Adds YouTube video or playlist URL(s) from the clipboard to the active playlist via yt-dlp.";
        } else {
            p_out = "Automatically starts 20s early-play when a YouTube URL is added.";
        }
        return true;
    }

    bool get_display(t_uint32 p_index, pfc::string_base& p_text, t_uint32& p_flags) override {
        get_name(p_index, p_text);
        if (p_index == 1) {
            p_flags = cfg_auto_play_on_add.get() ? mainmenu_commands::flag_checked : 0;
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
        } else {
            cfg_auto_play_on_add = !cfg_auto_play_on_add.get();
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
            if (_strnicmp(path, "yt+http", 7) == 0) return std::string(path + 3);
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

class youtube_clipboard_contextmenu : public contextmenu_item_simple {
public:
    unsigned get_num_items() override { return 3; }

    void get_item_name(unsigned p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Add YouTube URL from Clipboard";
        } else if (p_index == 1) {
            p_out = "Open URL in Browser";
        } else {
            p_out = "Auto-play on Add";
        }
    }

    bool context_get_display(
        unsigned p_index,
        metadb_handle_list_cref p_data,
        pfc::string_base& p_out,
        unsigned& p_displayflags,
        const GUID&) override {
        get_item_name(p_index, p_out);
        if (p_index == 1) {
            bool has_url = false;
            const t_size cnt = p_data.get_count();
            for (t_size i = 0; i < cnt && i < 16; ++i) {
                if (!resolve_track_browser_url(p_data[i]).empty()) {
                    has_url = true;
                    break;
                }
            }
            p_displayflags = has_url ? 0 : FLAG_DISABLED_GRAYED;
        } else if (p_index == 2) {
            p_displayflags = cfg_auto_play_on_add.get() ? FLAG_CHECKED : 0;
        } else {
            p_displayflags = 0;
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
            trigger_add_from_clipboard(true);
        } else if (p_index == 1) {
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
        } else {
            cfg_auto_play_on_add = !cfg_auto_play_on_add.get();
        }
    }

    GUID get_item_guid(unsigned p_index) override {
        if (p_index == 0) return guid_contextmenu_add_youtube_url;
        if (p_index == 1) return guid_contextmenu_open_url_browser;
        return guid_contextmenu_toggle_autoplay;
    }

    bool get_item_description(unsigned p_index, pfc::string_base& p_out) override {
        if (p_index == 0) {
            p_out = "Adds YouTube URL(s) from the clipboard immediately before the selected track.";
        } else if (p_index == 1) {
            p_out = "Opens the selected track's URL in the configured browser (or default browser).";
        } else {
            p_out = "Automatically starts 20s early-play when a YouTube URL is added.";
        }
        return true;
    }

    GUID get_parent() override {
        return contextmenu_groups::root;
    }
};

static contextmenu_item_factory_t<youtube_clipboard_contextmenu> g_youtube_clipboard_contextmenu_factory;

} // namespace
} // namespace fb2k_playsound
