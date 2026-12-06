#pragma once
#include <guiddef.h>

namespace fb2k_playsound {

// Output entry GUID (identifies our output backend in foobar2000)
// {8E47B7D1-5C9A-4E2F-9A63-1D82C47F50B1}
inline constexpr GUID guid_output_fb2k_playsound = {
    0x8e47b7d1, 0x5c9a, 0x4e2f, { 0x9a, 0x63, 0x1d, 0x82, 0xc4, 0x7f, 0x50, 0xb1 }
};

// Output device GUID ("fb2k-snd (playsound.exe)")
// {C3A92E14-7B85-4D1E-8E42-6F09A1B3D5C2}
inline constexpr GUID guid_device_fb2k_playsound = {
    0xc3a92e14, 0x7b85, 0x4d1e, { 0x8e, 0x42, 0x6f, 0x09, 0xa1, 0xb3, 0xd5, 0xc2 }
};

// Preferences page GUID (Tools > fb2k-snd)
// {4F61D8A9-3E74-4B92-A517-9C28E0F4B6D3}
inline constexpr GUID guid_prefs_fb2k_playsound = {
    0x4f61d8a9, 0x3e74, 0x4b92, { 0xa5, 0x17, 0x9c, 0x28, 0xe0, 0xf4, 0xb6, 0xd3 }
};

// cfg_var: WAV output directory (UTF-8 string; empty = <profile>/fb2k-snd)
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

} // namespace fb2k_playsound
