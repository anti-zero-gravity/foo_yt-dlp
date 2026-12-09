#pragma once
#include "stdafx.h"
#include "config.h"

namespace fb2k_playsound {

struct FfmpegRenderRequest {
    std::wstring ffmpeg_exe;
    std::wstring input_path;
    std::wstring output_wav_path;
    double start_sec = 0.0;     // > 0: seek offset in input file (-ss before -i)
    double duration_sec = 0.0;  // > 0: segment length (-t after -i)
    bool is_loop_format = false; // .spc / .vgm / .vgz -> default 60s when duration_sec <= 0
};

inline constexpr double kYoutubeEarlyPlaySec = 20.0;

bool delete_file_with_retry(const std::wstring& path, int max_attempts = 40, DWORD sleep_ms = 25);
bool move_file_replace_with_retry(
    const std::wstring& src,
    const std::wstring& dst,
    DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH,
    int max_attempts = 40,
    DWORD sleep_ms = 10);
bool ensure_directory_exists(const std::wstring& dir_path);
bool has_loop_audio_extension(const std::wstring& path);
bool read_wav_duration_seconds(const std::wstring& wav_path, double& out_seconds);
std::wstring quote_win32_arg(const std::wstring& arg);
std::wstring build_ffmpeg_command_line(const FfmpegRenderRequest& req);

bool render_wav_with_ffmpeg(
    const FfmpegRenderRequest& req,
    std::atomic<bool>* cancel_flag = nullptr,
    std::wstring* out_error = nullptr);

// 24-bit PCM (pcm_s24le, WAVE_FORMAT_EXTENSIBLE 0xFFFE) WAV writer
class Pcm24WavWriter {
public:
    Pcm24WavWriter() = default;
    ~Pcm24WavWriter();

    Pcm24WavWriter(const Pcm24WavWriter&) = delete;
    Pcm24WavWriter& operator=(const Pcm24WavWriter&) = delete;

    bool open(
        const std::wstring& output_path,
        uint32_t sample_rate,
        uint16_t channels,
        uint32_t channel_mask = 0,
        std::wstring* out_error = nullptr);

    bool write_samples(const float* interleaved_samples, size_t total_sample_count, std::wstring* out_error = nullptr);
    bool write_samples(const double* interleaved_samples, size_t total_sample_count, std::wstring* out_error = nullptr);

    bool finalize(std::wstring* out_error = nullptr);
    void abort_and_delete();

    bool is_open() const { return m_hFile != INVALID_HANDLE_VALUE; }
    uint32_t sample_rate() const { return m_sample_rate; }
    uint16_t channels() const { return m_channels; }
    uint64_t frames_written() const {
        return (m_channels > 0) ? (m_data_bytes / (static_cast<uint64_t>(m_channels) * 3ULL)) : 0ULL;
    }
    double duration_seconds() const {
        return (m_sample_rate > 0) ? (static_cast<double>(frames_written()) / static_cast<double>(m_sample_rate)) : 0.0;
    }

private:
    template <typename SampleT>
    bool write_samples_impl(const SampleT* samples, size_t count, std::wstring* out_error);

    HANDLE m_hFile = INVALID_HANDLE_VALUE;
    std::wstring m_path;
    uint32_t m_sample_rate = 0;
    uint16_t m_channels = 0;
    uint32_t m_channel_mask = 0;
    uint64_t m_data_bytes = 0;
    std::vector<uint8_t> m_conv_buf;
};

#ifdef FB2K_PLUGIN_BUILD
// Thread-safe cache of foobar2000's active DSP chain (updated on main thread)
void refresh_cached_dsp_config_main_thread();
void update_cached_dsp_config(const dsp_chain_config& cfg);

// Renders a foobar2000 track (from seek_offset_sec to track end, or 20s head for uncached YouTube) into output_wav_path (pcm_s24le).
bool render_track_to_wav(
    const metadb_handle_ptr& track,
    double seek_offset_sec,
    RenderMode mode,
    const std::wstring& ffmpeg_exe,
    const std::wstring& output_wav_path,
    std::atomic<bool>& cancel_flag,
    double* out_rendered_duration_sec = nullptr,
    std::wstring* out_error = nullptr,
    bool* out_is_partial_head = nullptr);
#endif

} // namespace fb2k_playsound
