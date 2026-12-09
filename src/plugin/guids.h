#pragma once
#include <guiddef.h>

namespace fb2k_playsound {

// Output entry GUID (identifies our output backend in foobar2000)
// {8E47B7D1-5C9A-4E2F-9A63-1D82C47F50B1}
inline constexpr GUID guid_output_fb2k_playsound = {
    0x8e47b7d1, 0x5c9a, 0x4e2f, { 0x9a, 0x63, 0x1d, 0x82, 0xc4, 0x7f, 0x50, 0xb1 }
};

// Output device GUID ("fb2k-playsound (playsound.exe)")
// {C3A92E14-7B85-4D1E-8E42-6F09A1B3D5C2}
inline constexpr GUID guid_device_fb2k_playsound = {
    0xc3a92e14, 0x7b85, 0x4d1e, { 0x8e, 0x42, 0x6f, 0x09, 0xa1, 0xb3, 0xd5, 0xc2 }
};

// Preferences page GUID (Tools > fb2k-playsound)
// {4F61D8A9-3E74-4B92-A517-9C28E0F4B6D3}
inline constexpr GUID guid_prefs_fb2k_playsound = {
    0x4f61d8a9, 0x3e74, 0x4b92, { 0xa5, 0x17, 0x9c, 0x28, 0xe0, 0xf4, 0xb6, 0xd3 }
};

// cfg_var: WAV output directory (UTF-8 string; empty = <profile>/fb2k-playsound)
// {A17D39C2-8B41-4E56-91F0-2E64B8C9D7E4}
inline constexpr GUID guid_cfg_wav_dir = {
    0xa17d39c2, 0x8b41, 0x4e56, { 0x91, 0xf0, 0x2e, 0x64, 0xb8, 0xc9, 0xd7, 0xe4 }
};

// cfg_var: Custom playsound.exe path (UTF-8 string; empty = bundled playsound.exe)
// {B28E4AD3-9C52-4F67-A201-3F75C9DAE8F5}
inline constexpr GUID guid_cfg_playsound_path = {
    0xb28e4ad3, 0x9c52, 0x4f67, { 0xa2, 0x01, 0x3f, 0x75, 0xc9, 0xda, 0xe8, 0xf5 }
};

// cfg_var: Custom ffmpeg.exe path (UTF-8 string; empty = auto-detect)
// {D39F5BE4-AD63-4078-B312-4086DAEBFA06}
inline constexpr GUID guid_cfg_ffmpeg_path = {
    0xd39f5be4, 0xad63, 0x4078, { 0xb3, 0x12, 0x40, 0x86, 0xda, 0xeb, 0xfa, 0x06 }
};

// cfg_var: CPU affinity mask string (decimal or 0x hex; default "2" = CPU#1)
// {E4A06CF5-BE74-4189-8423-5197EBF00B17}
inline constexpr GUID guid_cfg_affinity_mask = {
    0xe4a06cf5, 0xbe74, 0x4189, { 0x84, 0x23, 0x51, 0x97, 0xeb, 0xf0, 0x0b, 0x17 }
};

// cfg_var: Render mode (0 = FFmpeg Direct w/ fb2k fallback, 1 = fb2k Decoder + Active DSP)
// {F5B17D06-CF85-429A-9534-62A8FC011C28}
inline constexpr GUID guid_cfg_render_mode = {
    0xf5b17d06, 0xcf85, 0x429a, { 0x95, 0x34, 0x62, 0xa8, 0xfc, 0x01, 0x1c, 0x28 }
};

// cfg_var: YouTube cache directory (UTF-8 string; empty = <profile>/fb2k-playsound/youtube_cache)
// {A6AE8D11-61C0-416B-A1F2-2DEAECE97284}
inline constexpr GUID guid_cfg_youtube_dir = {
    0xa6ae8d11, 0x61c0, 0x416b, { 0xa1, 0xf2, 0x2d, 0xea, 0xec, 0xe9, 0x72, 0x84 }
};

// cfg_var: Flying overlap lead time in ms for Phase B split playback (default 210)
// {FFE381D0-7D0E-4FBA-91CF-F13021298F68}
inline constexpr GUID guid_cfg_flying_overlap_ms = {
    0xffe381d0, 0x7d0e, 0x4fba, { 0x91, 0xcf, 0xf1, 0x30, 0x21, 0x29, 0x8f, 0x68 }
};

// cfg_var: Seekbar delay in ms for network-audio lag (default 0, range 0-999)
// {D29F4D2A-9B14-4C8B-8E77-3A91C0B4E512}
inline constexpr GUID guid_cfg_seekbar_delay_ms = {
    0xd29f4d2a, 0x9b14, 0x4c8b, { 0x8e, 0x77, 0x3a, 0x91, 0xc0, 0xb4, 0xe5, 0x12 }
};

// Input entry GUID ("fb2k-playsound YouTube")
// {BB91F5DA-CD07-4AC4-BFD3-8F33B1816009}
inline constexpr GUID guid_input_youtube = {
    0xbb91f5da, 0xcd07, 0x4ac4, { 0xbf, 0xd3, 0x8f, 0x33, 0xb1, 0x81, 0x60, 0x09 }
};

// Main menu command GUID ("Add YouTube URL from Clipboard")
// {16C5B888-1E0C-4C4F-88E6-D47C54A41165}
inline constexpr GUID guid_mainmenu_add_youtube_url = {
    0x16c5b888, 0x1e0c, 0x4c4f, { 0x88, 0xe6, 0xd4, 0x7c, 0x54, 0xa4, 0x11, 0x65 }
};

// Playlist context menu command GUID ("Add YouTube URL from Clipboard")
// {015CC63B-AC67-431C-9DE9-E6E7D80493D7}
inline constexpr GUID guid_contextmenu_add_youtube_url = {
    0x015cc63b, 0xac67, 0x431c, { 0x9d, 0xe9, 0xe6, 0xe7, 0xd8, 0x04, 0x93, 0xd7 }
};

// cfg_var: Auto-play newly added YouTube URL (default true)
// {73F19C24-52A8-49D1-8E3B-C4167A92504E}
inline constexpr GUID guid_cfg_auto_play_on_add = {
    0x73f19c24, 0x52a8, 0x49d1, { 0x8e, 0x3b, 0xc4, 0x16, 0x7a, 0x92, 0x50, 0x4e }
};

// Main menu command GUID ("Auto-play on Add")
// {84A20D35-63B9-4AE2-9F4C-D5278BA3615F}
inline constexpr GUID guid_mainmenu_toggle_autoplay = {
    0x84a20d35, 0x63b9, 0x4ae2, { 0x9f, 0x4c, 0xd5, 0x27, 0x8b, 0xa3, 0x61, 0x5f }
};

// Playlist context menu command GUID ("Auto-play on Add")
// {95B31E46-74CA-4BF3-A05D-E6389CB47260}
inline constexpr GUID guid_contextmenu_toggle_autoplay = {
    0x95b31e46, 0x74ca, 0x4bf3, { 0xa0, 0x5d, 0xe6, 0x38, 0x9c, 0xb4, 0x72, 0x60 }
};

// Input entry GUID ("FFmpeg Media Audio Decoder (foo_yt-dlp)")
// {C7D42F58-85DB-4C04-B16E-F7490DC58371}
inline constexpr GUID guid_input_ffmpeg_media = {
    0xc7d42f58, 0x85db, 0x4c04, { 0xb1, 0x6e, 0xf7, 0x49, 0x0d, 0xc5, 0x83, 0x71 }
};

// cfg_var: Browser executable path for "Open URL in Browser" (empty = Windows default browser)
// {D8E53A69-96EC-4D15-C27F-085A1ED69482}
inline constexpr GUID guid_cfg_browser_path = {
    0xd8e53a69, 0x96ec, 0x4d15, { 0xc2, 0x7f, 0x08, 0x5a, 0x1e, 0xd6, 0x94, 0x82 }
};

// Playlist context menu command GUID ("Open URL in Browser")
// {E9F64B7A-A7FD-4E26-D380-196B2FE7A593}
inline constexpr GUID guid_contextmenu_open_url_browser = {
    0xe9f64b7a, 0xa7fd, 0x4e26, { 0xd3, 0x80, 0x19, 0x6b, 0x2f, 0xe7, 0xa5, 0x93 }
};

// cfg_var: Save YouTube audio into the folder of the track directly above insertion point (default false)
// {FA075C8B-B80E-4F37-E491-2A7C30F8B6A4}
inline constexpr GUID guid_cfg_save_to_above_dir = {
    0xfa075c8b, 0xb80e, 0x4f37, { 0xe4, 0x91, 0x2a, 0x7c, 0x30, 0xf8, 0xb6, 0xa4 }
};

// Playlist context menu popup group GUID ("YT-DLP")
// {0B186D9C-C91F-4048-F5A2-3B8D4109C7B5}
inline constexpr GUID guid_contextmenu_group_ytdlp = {
    0x0b186d9c, 0xc91f, 0x4048, { 0xf5, 0xa2, 0x3b, 0x8d, 0x41, 0x09, 0xc7, 0xb5 }
};

// Main menu command GUID ("Save to Above Track's Folder")
// {1C297EAD-DA20-4159-86B3-4C9E521AD8C6}
inline constexpr GUID guid_mainmenu_toggle_save_above = {
    0x1c297ead, 0xda20, 0x4159, { 0x86, 0xb3, 0x4c, 0x9e, 0x52, 0x1a, 0xd8, 0xc6 }
};

// Playlist context menu command GUID ("Save to Above Track's Folder")
// {2D3A8FBE-EB31-426A-97C4-5DAF632BE9D7}
inline constexpr GUID guid_contextmenu_toggle_save_above = {
    0x2d3a8fbe, 0xeb31, 0x426a, { 0x97, 0xc4, 0x5d, 0xaf, 0x63, 0x2b, 0xe9, 0xd7 }
};

// Playlist context menu subgroup GUID inside "YT-DLP" (creates separator above delete items)
// {3E4B90CF-FC42-437B-A8D5-6EB0743CFA08}
inline constexpr GUID guid_contextmenu_group_ytdlp_delete = {
    0x3e4b90cf, 0xfc42, 0x437b, { 0xa8, 0xd5, 0x6e, 0xb0, 0x74, 0x3c, 0xfa, 0x08 }
};

// Playlist context menu command GUID ("Remove & Send to Recycle Bin")
// {4F5CA1D0-0D53-448C-B9E6-7FC1854D0B19}
inline constexpr GUID guid_contextmenu_remove_recycle = {
    0x4f5ca1d0, 0x0d53, 0x448c, { 0xb9, 0xe6, 0x7f, 0xc1, 0x85, 0x4d, 0x0b, 0x19 }
};

// Playlist context menu command GUID ("Remove & Delete Permanently")
// {506DB2E1-1E64-459D-CAF7-80D2965E1C2A}
inline constexpr GUID guid_contextmenu_remove_delete_perm = {
    0x506db2e1, 0x1e64, 0x459d, { 0xca, 0xf7, 0x80, 0xd2, 0x96, 0x5e, 0x1c, 0x2a }
};

} // namespace fb2k_playsound
