#include "stdafx.h"
#include "wav_renderer.h"
#include "playsound_runner.h"

#ifdef FB2K_PLUGIN_BUILD
#include <helpers/input_helpers.h>
#include <helpers/cuesheet_index_list.h>
#include <SDK/dsp_manager.h>
#include "youtube_manager.h"
#include "youtube_utils.h"
#endif

#include <algorithm>
#include <cwctype>

namespace fb2k_playsound {

bool delete_file_with_retry(const std::wstring& path, int max_attempts, DWORD sleep_ms) {
    if (path.empty()) return true;
    for (int i = 0; i < max_attempts; ++i) {
        if (DeleteFileW(path.c_str())) {
            return true;
        }
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        if (i + 1 < max_attempts && (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED)) {
            Sleep(sleep_ms);
            continue;
        }
        return false;
    }
    return false;
}

bool ensure_directory_exists(const std::wstring& dir_path) {
    if (dir_path.empty()) return false;
    if (dir_exists_w(dir_path)) return true;
    std::wstring full = get_full_path_w(dir_path);
    int rc = SHCreateDirectoryExW(nullptr, full.c_str(), nullptr);
    return (rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS);
}

bool has_loop_audio_extension(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    for (wchar_t& ch : ext) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return (ext == L".spc" || ext == L".vgm" || ext == L".vgz");
}

std::wstring quote_win32_arg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++i;
            ++backslashes;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        } else if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

static std::wstring format_seconds_invariant(double sec) {
    if (sec < 0.0) sec = 0.0;
    wchar_t buf[64]{};
    swprintf_s(buf, L"%.6f", sec);
    // Normalize any locale comma just in case
    for (wchar_t& c : buf) {
        if (c == L',') c = L'.';
    }
    return buf;
}

std::wstring build_ffmpeg_command_line(const FfmpegRenderRequest& req) {
    std::wstring cmd = quote_win32_arg(req.ffmpeg_exe);
    cmd += L" -nostdin -hide_banner -loglevel error -y";

    if (req.start_sec > 0.0005) {
        cmd += L" -ss " + format_seconds_invariant(req.start_sec);
    }

    cmd += L" -i " + quote_win32_arg(req.input_path);

    if (req.duration_sec > 0.0005) {
        cmd += L" -t " + format_seconds_invariant(req.duration_sec);
    } else if (req.is_loop_format) {
        cmd += L" -t 60";
    }

    cmd += L" -vn -acodec pcm_s24le " + quote_win32_arg(req.output_wav_path);
    return cmd;
}

bool render_wav_with_ffmpeg(
    const FfmpegRenderRequest& req,
    std::atomic<bool>* cancel_flag,
    std::wstring* out_error) {

    if (out_error) out_error->clear();

    if (req.ffmpeg_exe.empty() || !file_exists_w(req.ffmpeg_exe)) {
        if (out_error) *out_error = L"ffmpeg.exe not found: " + req.ffmpeg_exe;
        return false;
    }
    if (req.input_path.empty() || !file_exists_w(req.input_path)) {
        if (out_error) *out_error = L"Input audio file not found: " + req.input_path;
        return false;
    }
    if (req.output_wav_path.empty()) {
        if (out_error) *out_error = L"Output WAV path is empty.";
        return false;
    }
    if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) {
        if (out_error) *out_error = L"Cancelled before FFmpeg launch.";
        return false;
    }

    std::wstring out_dir = get_parent_dir_w(req.output_wav_path);
    if (!out_dir.empty() && !ensure_directory_exists(out_dir)) {
        if (out_error) *out_error = L"Failed to create WAV directory: " + out_dir;
        return false;
    }

    if (!delete_file_with_retry(req.output_wav_path)) {
        if (out_error) *out_error = L"Output WAV is locked by another process: " + req.output_wav_path;
        return false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::wstring cmdline = build_ffmpeg_command_line(req);
    std::wstring mutable_cmd = cmdline;

    // bInheritHandles = FALSE guarantees zero handle leakage across rapid concurrent launches
    BOOL started = CreateProcessW(
        req.ffmpeg_exe.c_str(),
        mutable_cmd.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    if (!started) {
        DWORD err = GetLastError();
        if (out_error) *out_error = L"Failed to launch ffmpeg.exe (error " + std::to_wstring(err) + L").";
        return false;
    }

    CloseHandle(pi.hThread);
    PlaysoundRunner::assign_to_kill_on_close_job(pi.hProcess);

    bool cancelled = false;
    for (;;) {
        if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) {
            cancelled = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            break;
        }
        DWORD w = WaitForSingleObject(pi.hProcess, 20);
        if (w == WAIT_OBJECT_0) {
            break;
        }
    }

    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);

    if (cancelled) {
        delete_file_with_retry(req.output_wav_path, 8, 15);
        if (out_error) *out_error = L"Cancelled during FFmpeg conversion.";
        return false;
    }

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    uint64_t wav_size = 0;
    if (GetFileAttributesExW(req.output_wav_path.c_str(), GetFileExInfoStandard, &fad)) {
        wav_size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
    }

    if (exit_code != 0 || wav_size <= 68) {
        delete_file_with_retry(req.output_wav_path, 8, 15);
        if (out_error) {
            *out_error = L"FFmpeg failed (exit code " + std::to_wstring(exit_code) + L") for: " + req.input_path;
        }
        return false;
    }

    return true;
}

bool read_wav_duration_seconds(const std::wstring& wav_path, double& out_seconds) {
    out_seconds = 0.0;
    HANDLE hFile = CreateFileW(
        wav_path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    uint8_t riff_hdr[12]{};
    DWORD nread = 0;
    if (!ReadFile(hFile, riff_hdr, sizeof(riff_hdr), &nread, nullptr) || nread != sizeof(riff_hdr)) {
        CloseHandle(hFile);
        return false;
    }
    if (std::memcmp(riff_hdr, "RIFF", 4) != 0 || std::memcmp(riff_hdr + 8, "WAVE", 4) != 0) {
        CloseHandle(hFile);
        return false;
    }

    uint32_t byte_rate = 0;
    uint64_t data_bytes = 0;
    bool got_fmt = false;
    bool got_data = false;

    for (;;) {
        uint8_t ch_hdr[8]{};
        if (!ReadFile(hFile, ch_hdr, sizeof(ch_hdr), &nread, nullptr) || nread != sizeof(ch_hdr)) {
            break;
        }
        uint32_t ch_size = 0;
        std::memcpy(&ch_size, ch_hdr + 4, 4);

        if (std::memcmp(ch_hdr, "fmt ", 4) == 0 && ch_size >= 16) {
            uint8_t fmt_buf[16]{};
            if (ReadFile(hFile, fmt_buf, sizeof(fmt_buf), &nread, nullptr) && nread == sizeof(fmt_buf)) {
                std::memcpy(&byte_rate, fmt_buf + 8, 4);
                got_fmt = (byte_rate > 0);
            }
            if (ch_size > 16) {
                LARGE_INTEGER move{};
                move.QuadPart = static_cast<LONGLONG>(ch_size - 16) + (ch_size & 1u);
                SetFilePointerEx(hFile, move, nullptr, FILE_CURRENT);
            }
        } else if (std::memcmp(ch_hdr, "data", 4) == 0) {
            data_bytes = ch_size;
            got_data = true;
            break;
        } else {
            LARGE_INTEGER move{};
            move.QuadPart = static_cast<LONGLONG>(ch_size) + (ch_size & 1u);
            if (!SetFilePointerEx(hFile, move, nullptr, FILE_CURRENT)) break;
        }
    }

    CloseHandle(hFile);
    if (!got_fmt || !got_data || byte_rate == 0) return false;
    out_seconds = static_cast<double>(data_bytes) / static_cast<double>(byte_rate);
    return out_seconds > 0.0;
}

bool read_wav_all_samples_float(
    const std::wstring& wav_path,
    std::vector<float>& out_samples,
    uint32_t& out_sample_rate,
    uint32_t& out_channels,
    uint32_t& out_channel_mask) {

    out_samples.clear();
    out_sample_rate = 0;
    out_channels = 0;
    out_channel_mask = 0;

    HANDLE hFile = CreateFileW(
        wav_path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    uint8_t riff_hdr[12]{};
    DWORD nread = 0;
    if (!ReadFile(hFile, riff_hdr, sizeof(riff_hdr), &nread, nullptr) || nread != sizeof(riff_hdr)) {
        CloseHandle(hFile);
        return false;
    }
    if (std::memcmp(riff_hdr, "RIFF", 4) != 0 || std::memcmp(riff_hdr + 8, "WAVE", 4) != 0) {
        CloseHandle(hFile);
        return false;
    }

    uint16_t format_tag = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    uint32_t channel_mask = 0;
    bool got_fmt = false;
    bool got_data = false;
    std::vector<uint8_t> raw_data;

    for (;;) {
        uint8_t ch_hdr[8]{};
        if (!ReadFile(hFile, ch_hdr, sizeof(ch_hdr), &nread, nullptr) || nread != sizeof(ch_hdr)) {
            break;
        }
        uint32_t ch_size = 0;
        std::memcpy(&ch_size, ch_hdr + 4, 4);

        if (std::memcmp(ch_hdr, "fmt ", 4) == 0 && ch_size >= 16) {
            std::vector<uint8_t> fmt_buf(ch_size);
            if (ReadFile(hFile, fmt_buf.data(), ch_size, &nread, nullptr) && nread == ch_size) {
                std::memcpy(&format_tag, fmt_buf.data() + 0, 2);
                std::memcpy(&channels, fmt_buf.data() + 2, 2);
                std::memcpy(&sample_rate, fmt_buf.data() + 4, 4);
                std::memcpy(&bits_per_sample, fmt_buf.data() + 14, 2);
                if (format_tag == 0xFFFE && ch_size >= 40) {
                    std::memcpy(&channel_mask, fmt_buf.data() + 20, 4);
                    uint16_t sub_fmt = 0;
                    std::memcpy(&sub_fmt, fmt_buf.data() + 24, 2);
                    if (sub_fmt == 1) format_tag = 1;
                }
                got_fmt = (format_tag == 1 && channels > 0 && sample_rate > 0 &&
                           (bits_per_sample == 16 || bits_per_sample == 24));
            }
            if (ch_size & 1u) {
                LARGE_INTEGER move{};
                move.QuadPart = 1;
                SetFilePointerEx(hFile, move, nullptr, FILE_CURRENT);
            }
        } else if (std::memcmp(ch_hdr, "data", 4) == 0) {
            if (ch_size > 0 && ch_size <= 128u * 1024u * 1024u) {
                raw_data.resize(ch_size);
                DWORD total_read = 0;
                while (total_read < ch_size) {
                    DWORD chunk_read = 0;
                    if (!ReadFile(hFile, raw_data.data() + total_read, ch_size - total_read, &chunk_read, nullptr) || chunk_read == 0) {
                        break;
                    }
                    total_read += chunk_read;
                }
                raw_data.resize(total_read);
                got_data = !raw_data.empty();
            }
            break;
        } else {
            LARGE_INTEGER move{};
            move.QuadPart = static_cast<LONGLONG>(ch_size) + (ch_size & 1u);
            if (!SetFilePointerEx(hFile, move, nullptr, FILE_CURRENT)) break;
        }
    }

    CloseHandle(hFile);
    if (!got_fmt || !got_data) return false;

    const size_t bytes_per_sample = bits_per_sample / 8;
    const size_t frame_bytes = bytes_per_sample * channels;
    if (frame_bytes == 0) return false;
    const size_t frames = raw_data.size() / frame_bytes;
    if (frames == 0) return false;

    const size_t total_samples = frames * channels;
    out_samples.resize(total_samples);

    if (bits_per_sample == 24) {
        const uint8_t* p = raw_data.data();
        constexpr float kInv24 = 1.0f / 8388608.0f;
        for (size_t i = 0; i < total_samples; ++i, p += 3) {
            int32_t s = static_cast<int32_t>(p[0]) |
                        (static_cast<int32_t>(p[1]) << 8) |
                        (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16);
            out_samples[i] = static_cast<float>(s) * kInv24;
        }
    } else if (bits_per_sample == 16) {
        const uint8_t* p = raw_data.data();
        constexpr float kInv16 = 1.0f / 32768.0f;
        for (size_t i = 0; i < total_samples; ++i, p += 2) {
            int16_t s = 0;
            std::memcpy(&s, p, 2);
            out_samples[i] = static_cast<float>(s) * kInv16;
        }
    }

    out_sample_rate = sample_rate;
    out_channels = channels;
    out_channel_mask = channel_mask;
    return true;
}

// ============================================================================
// Pcm24WavWriter
// ============================================================================

namespace {

#pragma pack(push, 1)
struct WavExtensible24Header {
    char     riff_id[4];             // "RIFF"
    uint32_t riff_size;              // 60 + data_size (+ pad byte)
    char     wave_id[4];             // "WAVE"
    char     fmt_id[4];              // "fmt "
    uint32_t fmt_size;               // 40
    uint16_t format_tag;             // 0xFFFE (WAVE_FORMAT_EXTENSIBLE)
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t avg_bytes_per_sec;
    uint16_t block_align;
    uint16_t bits_per_sample;        // 24
    uint16_t cb_size;                // 22
    uint16_t valid_bits_per_sample;  // 24
    uint32_t channel_mask;
    uint8_t  subformat_guid[16];     // KSDATAFORMAT_SUBTYPE_PCM
    char     data_id[4];             // "data"
    uint32_t data_size;
};
#pragma pack(pop)

static_assert(sizeof(WavExtensible24Header) == 68, "Unexpected WAV header size");

uint32_t default_channel_mask_for_count(uint16_t ch) {
    switch (ch) {
        case 1: return 0x4u;   // SPEAKER_FRONT_CENTER
        case 2: return 0x3u;   // FL | FR
        case 3: return 0x7u;   // FL | FR | FC
        case 4: return 0x33u;  // Quad
        case 5: return 0x37u;  // 5.0
        case 6: return 0x3Fu;  // 5.1
        case 7: return 0x13Fu; // 6.1
        case 8: return 0x63Fu; // 7.1
        default: return 0u;
    }
}

void build_wav_ext24_header(
    WavExtensible24Header& hdr,
    uint32_t sample_rate,
    uint16_t channels,
    uint32_t channel_mask,
    uint64_t data_bytes) {

    std::memset(&hdr, 0, sizeof(hdr));
    std::memcpy(hdr.riff_id, "RIFF", 4);
    std::memcpy(hdr.wave_id, "WAVE", 4);
    std::memcpy(hdr.fmt_id,  "fmt ", 4);
    std::memcpy(hdr.data_id, "data", 4);

    const uint16_t block_align = static_cast<uint16_t>(channels * 3u);
    const uint64_t pad = (data_bytes & 1ULL);
    const uint64_t capped_data = std::min<uint64_t>(data_bytes, 0xFFFFFFFFULL - 68ULL);
    const uint64_t capped_riff = std::min<uint64_t>(60ULL + capped_data + pad, 0xFFFFFFFFULL);

    hdr.riff_size = static_cast<uint32_t>(capped_riff);
    hdr.fmt_size = 40u;
    hdr.format_tag = 0xFFFEu;
    hdr.channels = channels;
    hdr.sample_rate = sample_rate;
    hdr.avg_bytes_per_sec = sample_rate * static_cast<uint32_t>(block_align);
    hdr.block_align = block_align;
    hdr.bits_per_sample = 24u;
    hdr.cb_size = 22u;
    hdr.valid_bits_per_sample = 24u;
    hdr.channel_mask = channel_mask ? channel_mask : default_channel_mask_for_count(channels);

    // KSDATAFORMAT_SUBTYPE_PCM: {00000001-0000-0010-8000-00AA00389B71}
    static constexpr uint8_t kSubtypePcm[16] = {
        0x01, 0x00, 0x00, 0x00,
        0x00, 0x00,
        0x10, 0x00,
        0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
    };
    std::memcpy(hdr.subformat_guid, kSubtypePcm, 16);
    hdr.data_size = static_cast<uint32_t>(capped_data);
}

bool write_all_bytes(HANDLE hFile, const void* data, DWORD bytes) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    DWORD remaining = bytes;
    while (remaining > 0) {
        DWORD written = 0;
        if (!WriteFile(hFile, p, remaining, &written, nullptr) || written == 0) {
            return false;
        }
        p += written;
        remaining -= written;
    }
    return true;
}

} // namespace

Pcm24WavWriter::~Pcm24WavWriter() {
    if (m_hFile != INVALID_HANDLE_VALUE) {
        CloseHandle(m_hFile);
        m_hFile = INVALID_HANDLE_VALUE;
    }
}

bool Pcm24WavWriter::open(
    const std::wstring& output_path,
    uint32_t sample_rate,
    uint16_t channels,
    uint32_t channel_mask,
    std::wstring* out_error) {

    abort_and_delete();
    if (out_error) out_error->clear();

    if (output_path.empty() || sample_rate == 0 || channels == 0) {
        if (out_error) *out_error = L"Invalid WAV format parameters.";
        return false;
    }

    std::wstring dir = get_parent_dir_w(output_path);
    if (!dir.empty() && !ensure_directory_exists(dir)) {
        if (out_error) *out_error = L"Failed to create WAV directory: " + dir;
        return false;
    }

    if (!delete_file_with_retry(output_path)) {
        if (out_error) *out_error = L"Target WAV file is locked: " + output_path;
        return false;
    }

    HANDLE h = CreateFileW(
        output_path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (out_error) *out_error = L"CreateFileW failed for WAV (error " + std::to_wstring(err) + L").";
        return false;
    }

    m_hFile = h;
    m_path = output_path;
    m_sample_rate = sample_rate;
    m_channels = channels;
    m_channel_mask = channel_mask;
    m_data_bytes = 0;

    WavExtensible24Header hdr{};
    build_wav_ext24_header(hdr, sample_rate, channels, channel_mask, 0);
    if (!write_all_bytes(m_hFile, &hdr, sizeof(hdr))) {
        abort_and_delete();
        if (out_error) *out_error = L"Failed to write initial WAV header.";
        return false;
    }

    return true;
}

template <typename SampleT>
bool Pcm24WavWriter::write_samples_impl(const SampleT* samples, size_t count, std::wstring* out_error) {
    if (m_hFile == INVALID_HANDLE_VALUE) {
        if (out_error) *out_error = L"WAV writer is not open.";
        return false;
    }
    if (count == 0) return true;
    if (!samples) {
        if (out_error) *out_error = L"Null sample buffer.";
        return false;
    }

    constexpr size_t kChunkSamples = 16384;
    if (m_conv_buf.size() < kChunkSamples * 3) {
        m_conv_buf.resize(kChunkSamples * 3);
    }

    size_t offset = 0;
    while (offset < count) {
        const size_t batch = std::min<size_t>(kChunkSamples, count - offset);
        uint8_t* dst = m_conv_buf.data();

        for (size_t i = 0; i < batch; ++i) {
            const double scaled = static_cast<double>(samples[offset + i]) * 8388608.0;
            int32_t v = 0;
            if (scaled >= 8388607.0) {
                v = 8388607;
            } else if (scaled <= -8388608.0) {
                v = -8388608;
            } else if (scaled == scaled) { // false for NaN
                v = static_cast<int32_t>(std::llrint(scaled));
            }
            dst[0] = static_cast<uint8_t>(v & 0xFF);
            dst[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
            dst[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
            dst += 3;
        }

        const DWORD bytes_to_write = static_cast<DWORD>(batch * 3);
        if (!write_all_bytes(m_hFile, m_conv_buf.data(), bytes_to_write)) {
            if (out_error) *out_error = L"WriteFile failed while writing PCM24 audio data.";
            return false;
        }

        m_data_bytes += bytes_to_write;
        offset += batch;
    }

    return true;
}

bool Pcm24WavWriter::write_samples(const float* interleaved_samples, size_t total_sample_count, std::wstring* out_error) {
    return write_samples_impl(interleaved_samples, total_sample_count, out_error);
}

bool Pcm24WavWriter::write_samples(const double* interleaved_samples, size_t total_sample_count, std::wstring* out_error) {
    return write_samples_impl(interleaved_samples, total_sample_count, out_error);
}

bool Pcm24WavWriter::finalize(std::wstring* out_error) {
    if (m_hFile == INVALID_HANDLE_VALUE) {
        if (out_error) *out_error = L"WAV writer is not open.";
        return false;
    }

    if ((m_data_bytes & 1ULL) != 0) {
        const uint8_t pad = 0;
        if (!write_all_bytes(m_hFile, &pad, 1)) {
            abort_and_delete();
            if (out_error) *out_error = L"Failed to write RIFF alignment byte.";
            return false;
        }
    }

    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(m_hFile, zero, nullptr, FILE_BEGIN)) {
        abort_and_delete();
        if (out_error) *out_error = L"SetFilePointerEx failed while finalizing WAV.";
        return false;
    }

    WavExtensible24Header hdr{};
    build_wav_ext24_header(hdr, m_sample_rate, m_channels, m_channel_mask, m_data_bytes);
    if (!write_all_bytes(m_hFile, &hdr, sizeof(hdr))) {
        abort_and_delete();
        if (out_error) *out_error = L"Failed to patch final WAV header.";
        return false;
    }

    CloseHandle(m_hFile);
    m_hFile = INVALID_HANDLE_VALUE;
    return true;
}

void Pcm24WavWriter::abort_and_delete() {
    if (m_hFile != INVALID_HANDLE_VALUE) {
        CloseHandle(m_hFile);
        m_hFile = INVALID_HANDLE_VALUE;
    }
    if (!m_path.empty()) {
        delete_file_with_retry(m_path, 4, 10);
        m_path.clear();
    }
    m_data_bytes = 0;
}

// ============================================================================
// foobar2000 Plugin Integration (Route A + Route B)
// ============================================================================
#ifdef FB2K_PLUGIN_BUILD

namespace {

std::mutex g_dsp_cfg_mutex;
dsp_chain_config_impl g_cached_dsp_cfg;

class dsp_cfg_listener : public dsp_config_callback {
public:
    void on_core_settings_change(const dsp_chain_config& p_newdata) override {
        update_cached_dsp_config(p_newdata);
    }
};

static service_factory_single_t<dsp_cfg_listener> g_dsp_cfg_listener_factory;

class atomic_abort_callback : public abort_callback {
public:
    explicit atomic_abort_callback(std::atomic<bool>& flag) : m_flag(flag) {
        m_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    ~atomic_abort_callback() {
        if (m_event) CloseHandle(m_event);
    }
    bool is_aborting() const override {
        if (m_flag.load(std::memory_order_acquire)) {
            if (m_event) SetEvent(m_event);
            return true;
        }
        return false;
    }
    abort_callback_event get_abort_event() const override {
        return m_event;
    }
private:
    std::atomic<bool>& m_flag;
    HANDLE m_event = nullptr;
};

bool has_cue_extension_w(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
    return ext == L".cue";
}

bool render_via_fb2k_decoder(
    const metadb_handle_ptr& track,
    double seek_offset_sec,
    bool apply_dsp,
    const std::wstring& output_wav_path,
    std::atomic<bool>& cancel_flag,
    double* out_rendered_duration_sec,
    std::wstring* out_error) {

    try {
        atomic_abort_callback abort_cb(cancel_flag);
        const t_uint32 flags = input_flag_no_looping | ((seek_offset_sec > 0.0005) ? 0u : input_flag_no_seeking);

        input_helper decoder;
        decoder.open(nullptr, track, flags, abort_cb);

        if (seek_offset_sec > 0.0005 && decoder.can_seek()) {
            decoder.seek(seek_offset_sec, abort_cb);
        }

        dsp_manager dsp_mgr;
        bool use_dsp = false;
        if (apply_dsp) {
            dsp_chain_config_impl local_cfg;
            {
                std::lock_guard<std::mutex> g(g_dsp_cfg_mutex);
                local_cfg = g_cached_dsp_cfg;
            }
            if (local_cfg.get_count() > 0) {
                dsp_mgr.set_config(local_cfg);
                use_dsp = dsp_mgr.is_active();
            }
        }

        Pcm24WavWriter writer;
        auto write_chunk_to_wav = [&](const audio_chunk& chunk) -> bool {
            if (chunk.is_empty()) return true;
            if (!writer.is_open()) {
                if (!writer.open(
                        output_wav_path,
                        chunk.get_sample_rate(),
                        static_cast<uint16_t>(chunk.get_channel_count()),
                        chunk.get_channel_config(),
                        out_error)) {
                    return false;
                }
            } else if (
                chunk.get_sample_rate() != writer.sample_rate() ||
                chunk.get_channel_count() != writer.channels()) {
                // Mid-track sample rate / channel change: stop cleanly at format boundary
                return true;
            }
            const size_t total_samples = chunk.get_sample_count() * chunk.get_channel_count();
            return writer.write_samples(chunk.get_data(), total_samples, out_error);
        };

        audio_chunk_impl_temporary raw_chunk;
        dsp_chunk_list_impl dsp_chunks;

        // Safety cap for non-terminating streams (e.g. synthesized formats if loop flag ignored): 6 hours max
        constexpr double kMaxDecodeSec = 6.0 * 3600.0;
        double decoded_sec = 0.0;

        while (decoder.run(raw_chunk, abort_cb)) {
            abort_cb.check();
            decoded_sec += raw_chunk.get_duration();

            if (use_dsp) {
                dsp_chunks.remove_all();
                dsp_chunks.add_chunk(&raw_chunk);
                dsp_mgr.run(&dsp_chunks, track, 0, abort_cb);
                for (t_size i = 0; i < dsp_chunks.get_count(); ++i) {
                    if (!write_chunk_to_wav(*dsp_chunks.get_item(i))) {
                        writer.abort_and_delete();
                        return false;
                    }
                }
            } else {
                if (!write_chunk_to_wav(raw_chunk)) {
                    writer.abort_and_delete();
                    return false;
                }
            }

            if (decoded_sec > kMaxDecodeSec) break;
        }

        if (use_dsp && !cancel_flag.load(std::memory_order_acquire)) {
            dsp_chunks.remove_all();
            dsp_mgr.run(&dsp_chunks, track, dsp::END_OF_TRACK, abort_cb);
            for (t_size i = 0; i < dsp_chunks.get_count(); ++i) {
                if (!write_chunk_to_wav(*dsp_chunks.get_item(i))) {
                    writer.abort_and_delete();
                    return false;
                }
            }
        }

        if (!writer.is_open() || writer.frames_written() == 0) {
            writer.abort_and_delete();
            if (out_error && out_error->empty()) {
                *out_error = L"Decoder produced 0 audio frames.";
            }
            return false;
        }

        const double dur = writer.duration_seconds();
        if (!writer.finalize(out_error)) {
            return false;
        }
        if (out_rendered_duration_sec) *out_rendered_duration_sec = dur;
        return true;

    } catch (exception_aborted const&) {
        delete_file_with_retry(output_wav_path, 4, 10);
        if (out_error) *out_error = L"Decoding aborted.";
        return false;
    } catch (std::exception const& ex) {
        delete_file_with_retry(output_wav_path, 4, 10);
        if (out_error) *out_error = L"fb2k decoder error: " + utf8_to_wide(ex.what());
        return false;
    }
}

} // namespace

void refresh_cached_dsp_config_main_thread() {
    try {
        dsp_chain_config_impl cfg;
        dsp_config_manager::get()->get_core_settings(cfg);
        update_cached_dsp_config(cfg);
    } catch (...) {
    }
}

void update_cached_dsp_config(const dsp_chain_config& cfg) {
    std::lock_guard<std::mutex> g(g_dsp_cfg_mutex);
    g_cached_dsp_cfg.copy(cfg);
}

static bool render_youtube_early_head_to_wav(
    const std::string& video_id,
    const std::string& watch_url,
    double seek_offset_sec,
    RenderMode mode,
    const std::wstring& ffmpeg_exe,
    const std::wstring& output_wav_path,
    std::atomic<bool>& cancel_flag,
    double* out_rendered_duration_sec,
    bool* out_is_partial_head,
    std::wstring* out_error) {

    if (out_is_partial_head) *out_is_partial_head = false;
    if (out_rendered_duration_sec) *out_rendered_duration_sec = 0.0;

    if (ffmpeg_exe.empty() || !file_exists_w(ffmpeg_exe)) {
        if (out_error) *out_error = L"ffmpeg.exe not available for 20s early-play.";
        return false;
    }

    std::wstring ytdlp_exe;
    std::string ready_err;
    if (!YoutubeManager::instance().ensure_ytdlp_exe_ready(ytdlp_exe, &cancel_flag, &ready_err)) {
        if (out_error) *out_error = utf8_to_wide(ready_err);
        return false;
    }

    // Acquire exclusive early-stream lease so background crawler doesn't double-hit YouTube simultaneously
    YoutubeManager::instance().acquire_early_stream_slot(video_id);
    struct LeaseGuard {
        std::string vid;
        std::atomic<bool>& cancel;
        ~LeaseGuard() {
            YoutubeManager::instance().release_early_stream_slot(vid, !cancel.load(std::memory_order_acquire));
        }
    } lease_guard{ video_id, cancel_flag };

    std::wstring out_dir = get_parent_dir_w(output_wav_path);
    if (!out_dir.empty() && !ensure_directory_exists(out_dir)) {
        if (out_error) *out_error = L"Failed to create WAV directory: " + out_dir;
        return false;
    }

    const bool use_dsp_temp = (mode == RenderMode::Fb2kDsp);
    const std::wstring pipe_out_wav = use_dsp_temp ? (output_wav_path + L".head_raw.wav") : output_wav_path;
    if (!delete_file_with_retry(pipe_out_wav)) {
        if (out_error) *out_error = L"Output WAV is locked: " + pipe_out_wav;
        return false;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hPipeRead = nullptr;
    HANDLE hPipeWrite = nullptr;
    if (!CreatePipe(&hPipeRead, &hPipeWrite, &sa, 64 * 1024)) {
        if (out_error) *out_error = L"CreatePipe failed for 20s early-play.";
        return false;
    }

    auto spawn_with_single_handle = [](const std::wstring& exe,
                                       const std::wstring& cmdline,
                                       const std::wstring& work_dir,
                                       HANDLE hIn,
                                       HANDLE hOut,
                                       HANDLE hInherited,
                                       PROCESS_INFORMATION& pi) -> bool {
        SIZE_T attr_size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
        std::vector<uint8_t> attr_buf(attr_size);
        auto attr_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
        if (!InitializeProcThreadAttributeList(attr_list, 1, 0, &attr_size)) return false;
        HANDLE list[1] = { hInherited };
        if (!UpdateProcThreadAttribute(
                attr_list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                list, sizeof(list), nullptr, nullptr)) {
            DeleteProcThreadAttributeList(attr_list);
            return false;
        }
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
        si.StartupInfo.wShowWindow = SW_HIDE;
        si.StartupInfo.hStdInput = hIn;
        si.StartupInfo.hStdOutput = hOut;
        si.StartupInfo.hStdError = nullptr;
        si.lpAttributeList = attr_list;

        std::wstring mut = cmdline;
        BOOL ok = CreateProcessW(
            exe.c_str(),
            mut.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
            nullptr,
            work_dir.empty() ? nullptr : work_dir.c_str(),
            &si.StartupInfo,
            &pi);
        DeleteProcThreadAttributeList(attr_list);
        return ok != FALSE;
    };

    std::wstring ytdlp_cmd = quote_win32_arg(ytdlp_exe) +
        L" -f bestaudio --no-playlist --no-part --quiet --no-warnings -o - " +
        quote_win32_arg(utf8_to_wide(watch_url));

    std::wstring ff_cmd = quote_win32_arg(ffmpeg_exe) +
        L" -hide_banner -loglevel error -y -i pipe:0";
    if (seek_offset_sec > 0.001) {
        wchar_t buf[64]{};
        swprintf_s(buf, L" -ss %.3f", seek_offset_sec);
        ff_cmd += buf;
    }
    {
        wchar_t buf[64]{};
        swprintf_s(buf, L" -t %.3f", kYoutubeEarlyPlaySec);
        ff_cmd += buf;
    }
    ff_cmd += L" -vn -acodec pcm_s24le -f wav " + quote_win32_arg(pipe_out_wav);

    PROCESS_INFORMATION pi_yt{};
    PROCESS_INFORMATION pi_ff{};

    const bool yt_ok = spawn_with_single_handle(
        ytdlp_exe, ytdlp_cmd, get_parent_dir_w(ytdlp_exe),
        nullptr, hPipeWrite, hPipeWrite, pi_yt);
    CloseHandle(hPipeWrite);
    hPipeWrite = nullptr;

    if (!yt_ok) {
        CloseHandle(hPipeRead);
        if (out_error) *out_error = L"Failed to launch yt-dlp.exe for 20s early-play.";
        return false;
    }
    CloseHandle(pi_yt.hThread);
    PlaysoundRunner::assign_to_kill_on_close_job(pi_yt.hProcess);

    const bool ff_ok = spawn_with_single_handle(
        ffmpeg_exe, ff_cmd, L"",
        hPipeRead, nullptr, hPipeRead, pi_ff);
    CloseHandle(hPipeRead);
    hPipeRead = nullptr;

    if (!ff_ok) {
        TerminateProcess(pi_yt.hProcess, 1);
        WaitForSingleObject(pi_yt.hProcess, 1000);
        CloseHandle(pi_yt.hProcess);
        if (out_error) *out_error = L"Failed to launch ffmpeg.exe for 20s early-play.";
        return false;
    }
    CloseHandle(pi_ff.hThread);
    PlaysoundRunner::assign_to_kill_on_close_job(pi_ff.hProcess);

    bool cancelled = false;
    for (;;) {
        if (cancel_flag.load(std::memory_order_acquire)) {
            cancelled = true;
            TerminateProcess(pi_ff.hProcess, 1);
            TerminateProcess(pi_yt.hProcess, 1);
            WaitForSingleObject(pi_ff.hProcess, 1500);
            WaitForSingleObject(pi_yt.hProcess, 1500);
            break;
        }
        DWORD w = WaitForSingleObject(pi_ff.hProcess, 20);
        if (w == WAIT_OBJECT_0) break;
    }

    DWORD ff_code = 1;
    GetExitCodeProcess(pi_ff.hProcess, &ff_code);
    CloseHandle(pi_ff.hProcess);

    // Stop yt-dlp promptly once ffmpeg has finished writing the 20s head WAV
    if (WaitForSingleObject(pi_yt.hProcess, 400) != WAIT_OBJECT_0) {
        TerminateProcess(pi_yt.hProcess, 0);
        WaitForSingleObject(pi_yt.hProcess, 1000);
    }
    CloseHandle(pi_yt.hProcess);

    if (cancelled) {
        delete_file_with_retry(pipe_out_wav, 8, 15);
        if (out_error) *out_error = L"Cancelled during 20s early-play.";
        return false;
    }

    double actual_dur = 0.0;
    if (ff_code != 0 || !read_wav_duration_seconds(pipe_out_wav, actual_dur) || actual_dur <= 0.05) {
        delete_file_with_retry(pipe_out_wav, 8, 15);
        if (out_error) *out_error = L"20s early-play pipe conversion failed.";
        return false;
    }

    if (use_dsp_temp) {
        pfc::string8 canonical;
        filesystem::g_get_canonical_path(wide_to_utf8(pipe_out_wav).c_str(), canonical);
        metadb_handle_ptr tmp_track;
        metadb::get()->handle_create(tmp_track, make_playable_location(canonical.c_str(), 0));
        double dsp_dur = 0.0;
        bool dsp_ok = render_via_fb2k_decoder(
            tmp_track, 0.0, true, output_wav_path, cancel_flag, &dsp_dur, out_error);
        delete_file_with_retry(pipe_out_wav, 8, 15);
        if (!dsp_ok) return false;
        if (dsp_dur > 0.0) actual_dur = dsp_dur;
    }

    if (out_rendered_duration_sec) *out_rendered_duration_sec = actual_dur;
    if (out_is_partial_head) *out_is_partial_head = (actual_dur >= kYoutubeEarlyPlaySec - 0.25);
    return true;
}

bool render_track_to_wav(
    const metadb_handle_ptr& track,
    double seek_offset_sec,
    RenderMode mode,
    const std::wstring& ffmpeg_exe,
    const std::wstring& output_wav_path,
    std::atomic<bool>& cancel_flag,
    double* out_rendered_duration_sec,
    std::wstring* out_error,
    bool* out_is_partial_head) {

    if (out_rendered_duration_sec) *out_rendered_duration_sec = 0.0;
    if (out_error) out_error->clear();
    if (out_is_partial_head) *out_is_partial_head = false;

    if (track.is_empty()) {
        if (out_error) *out_error = L"Track handle is empty.";
        return false;
    }
    if (seek_offset_sec < 0.0) seek_offset_sec = 0.0;

    const char* raw_fb2k_path = track->get_path();
    const t_uint32 subsong = track->get_subsong_index();

    if (raw_fb2k_path && is_yt_query_placeholder_url(raw_fb2k_path)) {
        if (out_error) *out_error = L"YouTube query is still expanding.";
        return false;
    }

    file_info_impl info;
    const bool has_info = track->get_info(info);
    const double track_len = has_info ? info.get_length() : track->get_length();

    // Direct YouTube URL / yt+ scheme:
    // 1. If local cache already exists -> render full track directly from local file
    // 2. If uncached -> 20s streaming early-play head WAV (fallback to full wait if pipe fails)
    if (raw_fb2k_path && is_youtube_url(raw_fb2k_path)) {
        const std::string vid = extract_video_id(raw_fb2k_path);
        std::wstring yt_local_path;
        if (!vid.empty() && !YoutubeManager::instance().try_get_cached_local_file(vid, yt_local_path)) {
            std::wstring early_err;
            if (render_youtube_early_head_to_wav(
                    vid,
                    make_watch_url(vid),
                    seek_offset_sec,
                    mode,
                    ffmpeg_exe,
                    output_wav_path,
                    cancel_flag,
                    out_rendered_duration_sec,
                    out_is_partial_head,
                    &early_err)) {
                return true;
            }
            if (cancel_flag.load(std::memory_order_acquire)) {
                if (out_error) *out_error = early_err;
                return false;
            }
            // Fallback: wait for full local cache download
            std::wstring yt_err;
            if (!YoutubeManager::instance().wait_for_local_file(raw_fb2k_path, cancel_flag, yt_local_path, &yt_err)) {
                if (out_error) *out_error = yt_err.empty() ? early_err : yt_err;
                return false;
            }
        } else if (yt_local_path.empty()) {
            std::wstring yt_err;
            if (!YoutubeManager::instance().wait_for_local_file(raw_fb2k_path, cancel_flag, yt_local_path, &yt_err)) {
                if (out_error) *out_error = yt_err.empty() ? L"YouTube download failed." : yt_err;
                return false;
            }
        }

        if (mode == RenderMode::FfmpegDirect && !ffmpeg_exe.empty() && file_exists_w(ffmpeg_exe)) {
            FfmpegRenderRequest req;
            req.ffmpeg_exe = ffmpeg_exe;
            req.input_path = yt_local_path;
            req.output_wav_path = output_wav_path;
            req.start_sec = seek_offset_sec;
            if (track_len > 0.0 && track_len < 3500.0) {
                double rem = track_len - seek_offset_sec;
                if (rem <= 0.02) rem = 0.02;
                req.duration_sec = rem;
            }
            std::wstring ff_err;
            if (render_wav_with_ffmpeg(req, &cancel_flag, &ff_err)) {
                double wav_dur = 0.0;
                if (out_rendered_duration_sec) {
                    if (read_wav_duration_seconds(output_wav_path, wav_dur)) {
                        *out_rendered_duration_sec = wav_dur;
                    } else {
                        *out_rendered_duration_sec = (req.duration_sec > 0.0) ? req.duration_sec : track_len;
                    }
                }
                return true;
            }
            if (cancel_flag.load(std::memory_order_acquire)) {
                if (out_error) *out_error = ff_err;
                return false;
            }
        }

        // DSP mode or FFmpeg fallback: decode the downloaded local file through foobar2000 decoder (+ DSP)
        pfc::string8 canonical;
        filesystem::g_get_canonical_path(wide_to_utf8(yt_local_path).c_str(), canonical);
        metadb_handle_ptr local_track;
        metadb::get()->handle_create(local_track, make_playable_location(canonical.c_str(), 0));
        return render_via_fb2k_decoder(
            local_track,
            seek_offset_sec,
            mode == RenderMode::Fb2kDsp,
            output_wav_path,
            cancel_flag,
            out_rendered_duration_sec,
            out_error);
    }

    // Route B explicitly requested (foobar2000 Decoder + Active DSP Chain)
    if (mode == RenderMode::Fb2kDsp) {
        return render_via_fb2k_decoder(
            track, seek_offset_sec, true, output_wav_path, cancel_flag, out_rendered_duration_sec, out_error);
    }

    // Check if track is a local filesystem path ("file://...")
    pfc::string8 native_u8;
    const bool is_local_file =
        raw_fb2k_path &&
        (strncmp(raw_fb2k_path, "file://", 7) == 0) &&
        filesystem::g_get_native_path(raw_fb2k_path, native_u8);

    if (is_local_file && !ffmpeg_exe.empty() && file_exists_w(ffmpeg_exe)) {
        std::wstring local_path = get_full_path_w(utf8_to_wide(native_u8.c_str()));
        double cue_base_sec = 0.0;
        bool can_use_ffmpeg = true;

        if (has_cue_extension_w(local_path) || subsong > 0) {
            // Check if foobar2000 exposed CUE referenced_file / referenced_offset / cue_embedded
            const char* ref_file = has_info ? info.info_get("referenced_file") : nullptr;
            const char* ref_offset = has_info ? info.info_get("referenced_offset") : nullptr;
            const char* cue_emb = has_info ? info.info_get("cue_embedded") : nullptr;
            const bool was_cue_file = has_cue_extension_w(local_path);
            const bool is_cue_track = was_cue_file || (cue_emb && _stricmp(cue_emb, "yes") == 0);

            if (was_cue_file) {
                if (ref_file && *ref_file) {
                    std::wstring cue_dir = get_parent_dir_w(local_path);
                    std::wstring candidate = utf8_to_wide(ref_file);
                    if (candidate.find(L':') == std::wstring::npos) {
                        candidate = join_path_w(cue_dir, candidate);
                    }
                    if (file_exists_w(candidate)) {
                        local_path = get_full_path_w(candidate);
                    } else {
                        can_use_ffmpeg = false;
                    }
                } else {
                    can_use_ffmpeg = false;
                }
            }

            if (can_use_ffmpeg && subsong > 0) {
                if (ref_offset && *ref_offset) {
                    try {
                        cue_base_sec = cuesheet_parse_index_time_e(ref_offset, std::strlen(ref_offset));
                    } catch (...) {
                        can_use_ffmpeg = false;
                    }
                } else if (is_cue_track) {
                    // cuesheet_index_list::to_infos omits referenced_offset when INDEX 01 is 00:00:00 (base == 0)
                    cue_base_sec = 0.0;
                } else {
                    // Multi-chapter MKA / non-CUE subsong without CUE index -> let fb2k's native subsong decoder slice it accurately
                    can_use_ffmpeg = false;
                }
            }
        }

        if (can_use_ffmpeg && file_exists_w(local_path)) {
            FfmpegRenderRequest req;
            req.ffmpeg_exe = ffmpeg_exe;
            req.input_path = local_path;
            req.output_wav_path = output_wav_path;
            req.start_sec = cue_base_sec + seek_offset_sec;
            req.is_loop_format = has_loop_audio_extension(local_path);

            if (track_len > 0.0) {
                double rem = track_len - seek_offset_sec;
                if (rem <= 0.02) rem = 0.02;
                req.duration_sec = rem;
            }

            std::wstring ff_err;
            if (render_wav_with_ffmpeg(req, &cancel_flag, &ff_err)) {
                if (out_rendered_duration_sec) {
                    *out_rendered_duration_sec = (req.duration_sec > 0.0) ? req.duration_sec : 60.0;
                }
                return true;
            }

            if (cancel_flag.load(std::memory_order_acquire)) {
                if (out_error) *out_error = ff_err;
                return false;
            }
            // If FFmpeg couldn't decode (e.g., component-handled format like .spc/.psf), fall through to fb2k decoder!
        }
    }

    // Automatic fallback (or virtual URL like unpack://zip|..., external CUE, MKA chapters, missing ffmpeg.exe)
    return render_via_fb2k_decoder(
        track, seek_offset_sec, false, output_wav_path, cancel_flag, out_rendered_duration_sec, out_error);
}

#endif // FB2K_PLUGIN_BUILD

} // namespace fb2k_playsound
