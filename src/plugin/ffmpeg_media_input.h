#pragma once

#include <cstdint>
#include <string>

namespace fb2k_playsound {

struct FfmpegMediaProbeInfo {
    bool has_audio = false;
    double duration_sec = 0.0;
    uint32_t sample_rate = 48000;
    uint32_t channels = 2;
    uint32_t bitrate_kbps = 0;
    std::string audio_codec;
    std::string title;
    std::string artist;
    std::string album;
};

// Returns true for video/broadcast/container extensions that foobar2000 v2 does not natively decode
// (e.g. .ts, .m2ts, .mts, .mpeg, .mpg, .vob, .flv, .avi, .wmv, .mov, .rmvb, etc.).
// Intentionally returns false for native foobar2000 audio/container formats (.mp3, .flac, .mp4, .mkv, .webm, etc.).
bool is_ffmpeg_media_extension(const char* ext);

// Parses `ffmpeg -hide_banner -i <file>` stderr output for Duration, Audio stream properties, and container metadata.
bool parse_ffmpeg_probe_stderr(const std::string& stderr_text, FfmpegMediaProbeInfo& out_info);

// Probes a local media file with `ffmpeg.exe -nostdin -hide_banner -i <path>` (fast header-only probe, no decoding).
bool probe_media_with_ffmpeg(
    const std::wstring& ffmpeg_exe,
    const std::wstring& native_path,
    FfmpegMediaProbeInfo& out_info);

} // namespace fb2k_playsound
