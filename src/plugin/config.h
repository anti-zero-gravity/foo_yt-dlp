#pragma once
#include "stdafx.h"
#include "guids.h"
#include <string_view>

namespace fb2k_playsound {

enum class RenderMode : uint32_t {
    FfmpegDirect = 0, // FFmpeg direct pcm_s24le (with automatic fallback to fb2k decoder)
    Fb2kDsp      = 1, // foobar2000 decoder + active DSP chain -> pcm_s24le
};

inline constexpr wchar_t kDefaultSoundAliasRegSubkey[] =
    L"AppEvents\\Schemes\\Apps\\.Default\\Notification.Looping.Call10\\.Current";

inline constexpr uint32_t kDefaultAffinityMask = 0u; // 0 = All CPU Cores

// UTF-8 <-> UTF-16 & ASCII string helpers
std::wstring utf8_to_wide(const char* str);
std::wstring utf8_to_wide(const std::string& str);
std::string wide_to_utf8(const std::wstring& wstr);
std::string to_lower_ascii(std::string_view s);
inline std::string to_lower_ascii(const char* s) {
    return s ? to_lower_ascii(std::string_view(s)) : std::string();
}
std::string trim_ascii(std::string_view sv);
bool is_non_local_fb2k_scheme(const char* p_path);
void join_or_detach_thread(std::thread& t);

// Path helpers
std::wstring expand_and_trim_path(const std::wstring& raw_path);
bool file_exists_w(const std::wstring& path);
bool dir_exists_w(const std::wstring& path);
std::wstring join_path_w(const std::wstring& dir, const std::wstring& leaf);
std::wstring get_parent_dir_w(const std::wstring& path);
std::wstring get_full_path_w(const std::wstring& path);
std::wstring get_this_module_dir_w();

// Executable discovery
std::wstring resolve_playsound_exe_path(
    const std::wstring& configured_path,
    const std::wstring& module_dir);

std::wstring resolve_ffmpeg_exe_path(
    const std::wstring& configured_path,
    const std::wstring& module_dir,
    const std::wstring& profile_dir);

// Interactive FFmpeg installation (winget or official release zip into tools_dir)
constexpr uint32_t kDefaultFlyingOverlapMs = 210u;

int show_centered_messagebox(
    HWND parent_wnd,
    const wchar_t* text,
    const wchar_t* caption,
    UINT type);

bool install_ffmpeg_interactive(
    HWND parent_wnd,
    const std::wstring& tools_dir,
    std::wstring& out_ffmpeg_path,
    std::wstring& out_status_msg);

// CPU affinity mask parsing (32-bit playsound.exe compatible: decimal or 0x hex, fallback = 2)
uint32_t parse_affinity_mask(
    const char* text,
    bool* out_used_fallback = nullptr);

std::wstring format_affinity_summary(
    const char* raw_text);

std::wstring format_affinity_arg_for_playsound(
    const char* raw_text);

// Windows Sound Alias Registry helpers
bool read_sound_alias_registry(
    std::wstring& out_wav_path,
    const wchar_t* reg_subkey = kDefaultSoundAliasRegSubkey);

bool sync_sound_alias_registry(
    const std::wstring& wav_full_path,
    bool* out_was_updated = nullptr,
    std::wstring* out_error = nullptr,
    const wchar_t* reg_subkey = kDefaultSoundAliasRegSubkey);

bool open_url_in_browser(
    const std::wstring& url,
    const std::wstring& browser_exe = L"");

#ifdef FB2K_PLUGIN_BUILD
// foobar2000 persistent configuration accessors
extern cfg_string cfg_wav_dir;
extern cfg_string cfg_playsound_path;
extern cfg_string cfg_ffmpeg_path;
extern cfg_string cfg_affinity_mask;
extern cfg_uint   cfg_render_mode;
extern cfg_string cfg_youtube_dir;
extern cfg_uint   cfg_flying_overlap_ms;
extern cfg_uint   cfg_seekbar_delay_ms;
extern cfg_bool   cfg_auto_play_on_add;
extern cfg_string cfg_browser_path;
extern cfg_bool   cfg_save_to_above_dir;

std::wstring get_fb2k_profile_dir_w();
std::wstring get_plugin_data_dir_w();
std::wstring get_plugin_tools_dir_w();
std::wstring fb2k_location_to_local_native_path_w(const char* p_path);
metadb_handle_ptr create_local_metadb_handle(const std::wstring& local_path);
std::wstring get_effective_wav_dir_w(const char* override_utf8 = nullptr);
std::wstring get_target_wav_path_w(const char* override_wav_dir_utf8 = nullptr);
std::wstring get_next_wav_path_w(const char* override_wav_dir_utf8 = nullptr);
std::wstring get_effective_playsound_exe_w(const char* override_utf8 = nullptr);
std::wstring get_effective_ffmpeg_exe_w(const char* override_utf8 = nullptr);
std::wstring get_effective_youtube_dir_w(const char* override_utf8 = nullptr);
std::wstring get_effective_browser_exe_w(const char* override_utf8 = nullptr);
std::wstring get_ytdlp_exe_path_w();
uint32_t get_effective_flying_overlap_ms();
uint32_t get_effective_seekbar_delay_ms();
RenderMode get_effective_render_mode();
#endif

} // namespace fb2k_playsound
