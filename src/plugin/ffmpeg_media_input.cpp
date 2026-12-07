#ifdef FB2K_PLUGIN_BUILD
#include "stdafx.h"
#include "guids.h"
#include "youtube_utils.h"
#endif

#include "ffmpeg_media_input.h"
#include "config.h"
#include "wav_renderer.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

namespace fb2k_playsound {

namespace {

std::string to_lower_ascii(const char* s) {
    if (!s) return {};
    std::string out;
    while (*s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*s))));
        ++s;
    }
    return out;
}

std::string trim_ascii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

uint32_t parse_channel_layout_token(const std::string& tok) {
    std::string t = trim_ascii(tok);
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (t.find("mono") != std::string::npos) return 1;
    if (t.find("stereo") != std::string::npos) return 2;
    if (t.find("2.1") != std::string::npos) return 3;
    if (t.find("3.0") != std::string::npos) return 3;
    if (t.find("4.0") != std::string::npos || t.find("quad") != std::string::npos) return 4;
    if (t.find("4.1") != std::string::npos || t.find("5.0") != std::string::npos) return 5;
    if (t.find("5.1") != std::string::npos) return 6;
    if (t.find("6.1") != std::string::npos) return 7;
    if (t.find("7.1") != std::string::npos) return 8;
    size_t ch_pos = t.find(" channels");
    if (ch_pos != std::string::npos && ch_pos > 0) {
        int n = std::atoi(t.substr(0, ch_pos).c_str());
        if (n >= 1 && n <= 8) return static_cast<uint32_t>(n);
    }
    return 0;
}

std::wstring format_seek_sec_w(double sec) {
    if (sec < 0.0) sec = 0.0;
    wchar_t buf[64]{};
    swprintf_s(buf, L"%.3f", sec);
    return buf;
}

bool launch_ffmpeg_with_pipe(
    const std::wstring& cmdline,
    HANDLE inherit_handle,
    bool redirect_stderr,
    PROCESS_INFORMATION& out_pi) {

    ZeroMemory(&out_pi, sizeof(out_pi));
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<BYTE> attr_buf(attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attr_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    if (!InitializeProcThreadAttributeList(attr_list, 1, 0, &attr_size)) {
        return false;
    }

    HANDLE handles[1] = { inherit_handle };
    if (!UpdateProcThreadAttribute(
            attr_list,
            0,
            PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            handles,
            sizeof(handles),
            nullptr,
            nullptr)) {
        DeleteProcThreadAttributeList(attr_list);
        return false;
    }

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.StartupInfo.wShowWindow = SW_HIDE;
    si.StartupInfo.hStdInput = nullptr;
    si.StartupInfo.hStdOutput = redirect_stderr ? nullptr : inherit_handle;
    si.StartupInfo.hStdError = redirect_stderr ? inherit_handle : nullptr;
    si.lpAttributeList = attr_list;

    std::wstring mutable_cmd = cmdline;
    BOOL ok = CreateProcessW(
        nullptr,
        mutable_cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
        nullptr,
        nullptr,
        &si.StartupInfo,
        &out_pi);

    DeleteProcThreadAttributeList(attr_list);
    return ok != FALSE;
}

} // namespace

bool is_ffmpeg_media_extension(const char* ext) {
    if (!ext || !*ext) return false;
    std::string e = to_lower_ascii(ext);
    if (!e.empty() && e[0] == '.') e.erase(0, 1);

    static const char* const kSupportedExts[] = {
        "ts", "m2ts", "mts", "m2t", "trp", "tp",
        "mpeg", "mpg", "mpe", "mpv", "vob",
        "flv", "f4v",
        "avi", "divx",
        "wmv", "asf",
        "mov", "m4v", "3gp", "3g2",
        "ogv", "ogm",
        "rm", "rmvb",
        "mxf", "wtv", "dvr-ms", "nut",
        "bik", "smk", "roq"
    };

    for (const char* k : kSupportedExts) {
        if (e == k) return true;
    }
    return false;
}

bool parse_ffmpeg_probe_stderr(const std::string& stderr_text, FfmpegMediaProbeInfo& out_info) {
    out_info = FfmpegMediaProbeInfo{};
    std::istringstream iss(stderr_text);
    std::string line;
    bool in_global_meta = false;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        std::string trimmed = trim_ascii(line);
        if (trimmed == "Metadata:") {
            in_global_meta = (out_info.duration_sec <= 0.0 && !out_info.has_audio);
            continue;
        }

        // Parse global container metadata (title, artist, album)
        if (in_global_meta && !trimmed.empty()) {
            if (trimmed.rfind("Duration:", 0) == 0 || trimmed.rfind("Stream #", 0) == 0) {
                in_global_meta = false;
            } else {
                size_t colon = trimmed.find(':');
                if (colon != std::string::npos) {
                    std::string key = to_lower_ascii(trim_ascii(trimmed.substr(0, colon)).c_str());
                    std::string val = trim_ascii(trimmed.substr(colon + 1));
                    if (!val.empty()) {
                        if (key == "title" && out_info.title.empty()) out_info.title = val;
                        else if (key == "artist" && out_info.artist.empty()) out_info.artist = val;
                        else if (key == "album" && out_info.album.empty()) out_info.album = val;
                    }
                }
                continue;
            }
        }

        // Parse Duration: HH:MM:SS.xx
        size_t dur_pos = line.find("Duration:");
        if (dur_pos != std::string::npos && out_info.duration_sec <= 0.0) {
            std::string rest = trim_ascii(line.substr(dur_pos + 9));
            if (rest.rfind("N/A", 0) != 0) {
                int hh = 0, mm = 0;
                double ss = 0.0;
                if (sscanf_s(rest.c_str(), "%d:%d:%lf", &hh, &mm, &ss) == 3) {
                    double total = static_cast<double>(hh) * 3600.0 + static_cast<double>(mm) * 60.0 + ss;
                    if (total > 0.0) out_info.duration_sec = total;
                }
            }
            continue;
        }

        // Parse first Audio stream line: "Stream #0:1...: Audio: aac (LC), 48000 Hz, stereo, fltp, 192 kb/s"
        if (!out_info.has_audio && line.find("Stream #") != std::string::npos) {
            size_t aud_pos = line.find("Audio:");
            if (aud_pos != std::string::npos) {
                out_info.has_audio = true;
                std::string desc = trim_ascii(line.substr(aud_pos + 6));

                // Split by comma
                std::vector<std::string> parts;
                size_t start = 0;
                while (start <= desc.size()) {
                    size_t comma = desc.find(',', start);
                    if (comma == std::string::npos) {
                        parts.push_back(trim_ascii(desc.substr(start)));
                        break;
                    }
                    parts.push_back(trim_ascii(desc.substr(start, comma - start)));
                    start = comma + 1;
                }

                if (!parts.empty() && !parts[0].empty()) {
                    // Take codec name before space or '('
                    size_t sp = parts[0].find_first_of(" (");
                    out_info.audio_codec = (sp != std::string::npos) ? parts[0].substr(0, sp) : parts[0];
                }

                for (size_t i = 1; i < parts.size(); ++i) {
                    const std::string& p = parts[i];
                    size_t hz_pos = p.find(" Hz");
                    if (hz_pos != std::string::npos) {
                        int sr = std::atoi(p.substr(0, hz_pos).c_str());
                        if (sr >= 8000 && sr <= 384000) out_info.sample_rate = static_cast<uint32_t>(sr);
                        continue;
                    }
                    size_t kb_pos = p.find(" kb/s");
                    if (kb_pos != std::string::npos) {
                        int br = std::atoi(p.substr(0, kb_pos).c_str());
                        if (br > 0) out_info.bitrate_kbps = static_cast<uint32_t>(br);
                        continue;
                    }
                    uint32_t ch = parse_channel_layout_token(p);
                    if (ch > 0) {
                        out_info.channels = ch;
                    }
                }
            }
        }
    }

    return out_info.has_audio;
}

bool probe_media_with_ffmpeg(
    const std::wstring& ffmpeg_exe,
    const std::wstring& native_path,
    FfmpegMediaProbeInfo& out_info) {

    out_info = FfmpegMediaProbeInfo{};
    if (ffmpeg_exe.empty() || !file_exists_w(ffmpeg_exe)) return false;
    if (native_path.empty() || !file_exists_w(native_path)) return false;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        return false;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmd = quote_win32_arg(ffmpeg_exe) +
        L" -nostdin -hide_banner -i " + quote_win32_arg(native_path);

    PROCESS_INFORMATION pi{};
    bool launched = launch_ffmpeg_with_pipe(cmd, hWrite, true, pi);
    CloseHandle(hWrite);
    if (!launched) {
        CloseHandle(hRead);
        return false;
    }

    std::string stderr_text;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
        if (stderr_text.size() < 65536) {
            stderr_text.append(buf, n);
        }
    }
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, 3000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    return parse_ffmpeg_probe_stderr(stderr_text, out_info);
}

#ifdef FB2K_PLUGIN_BUILD

namespace {

std::wstring fb2k_path_to_native_w(const char* p_path) {
    if (!p_path || !*p_path) return {};
    pfc::string8 display;
    filesystem::g_get_display_path(p_path, display);
    std::string s = display.c_str();
    if (s.rfind("file://", 0) == 0) {
        s = s.substr(7);
    }
    return utf8_to_wide(s);
}

class ffmpeg_media_input : public input_stubs {
public:
    ~ffmpeg_media_input() {
        stop_decoder_pipe();
    }

    void open(
        service_ptr_t<file> p_filehint,
        const char* p_path,
        t_input_open_reason p_reason,
        abort_callback& p_abort) {

        (void)p_filehint;
        p_abort.check();

        if (p_reason == input_open_info_write) {
            throw exception_io_unsupported_format();
        }

        m_native_path = fb2k_path_to_native_w(p_path);
        if (m_native_path.empty() || !file_exists_w(m_native_path)) {
            throw exception_io_not_found();
        }

        m_ffmpeg_exe = get_effective_ffmpeg_exe_w();
        if (m_ffmpeg_exe.empty() || !file_exists_w(m_ffmpeg_exe)) {
            throw exception_io_unsupported_format();
        }

        if (!probe_media_with_ffmpeg(m_ffmpeg_exe, m_native_path, m_probe) || !m_probe.has_audio) {
            throw exception_io_unsupported_format();
        }

        m_sample_rate = (m_probe.sample_rate >= 8000 && m_probe.sample_rate <= 384000)
                            ? m_probe.sample_rate
                            : 48000u;
        m_channels = (m_probe.channels >= 1 && m_probe.channels <= 8)
                         ? m_probe.channels
                         : 2u;

        // Capture basic file stats for foobar2000 change detection
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(m_native_path.c_str(), GetFileExInfoStandard, &fad)) {
            ULARGE_INTEGER sz{};
            sz.LowPart = fad.nFileSizeLow;
            sz.HighPart = fad.nFileSizeHigh;
            ULARGE_INTEGER ts{};
            ts.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            ts.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            m_stats.m_size = sz.QuadPart;
            m_stats.m_timestamp = ts.QuadPart;
        }
    }

    void get_info(file_info& p_info, abort_callback& p_abort) {
        p_abort.check();
        if (m_probe.duration_sec > 0.0) {
            p_info.set_length(m_probe.duration_sec);
        }
        p_info.info_set_int("samplerate", m_sample_rate);
        p_info.info_set_int("channels", m_channels);
        if (m_probe.bitrate_kbps > 0) {
            p_info.info_set_bitrate(m_probe.bitrate_kbps);
        }
        std::string codec_label = m_probe.audio_codec.empty() ? "FFmpeg" : m_probe.audio_codec;
        p_info.info_set("codec", codec_label.c_str());

        std::string lc = to_lower_ascii(codec_label.c_str());
        const bool is_lossless =
            (lc.rfind("pcm", 0) == 0 || lc == "flac" || lc == "alac" || lc == "wavpack" || lc == "ape");
        p_info.info_set("encoding", is_lossless ? "lossless" : "lossy");

        if (!m_probe.title.empty()) p_info.meta_set("TITLE", m_probe.title.c_str());
        if (!m_probe.artist.empty()) p_info.meta_set("ARTIST", m_probe.artist.c_str());
        if (!m_probe.album.empty()) p_info.meta_set("ALBUM", m_probe.album.c_str());
    }

    t_filestats get_file_stats(abort_callback&) {
        return m_stats;
    }

    t_filestats2 get_stats2(unsigned f, abort_callback& a) {
        (void)f;
        a.check();
        t_filestats2 s;
        s.m_size = m_stats.m_size;
        s.m_timestamp = m_stats.m_timestamp;
        return s;
    }

    void decode_initialize(unsigned p_flags, abort_callback& p_abort) {
        (void)p_flags;
        p_abort.check();
        start_decoder_pipe(0.0, p_abort);
    }

    bool decode_run(audio_chunk& p_chunk, abort_callback& p_abort) {
        p_abort.check();
        if (!m_hStdoutRead) return false;

        constexpr size_t kChunkFrames = 4096;
        const size_t frame_bytes = static_cast<size_t>(m_channels) * sizeof(float);
        const size_t target_bytes = kChunkFrames * frame_bytes;
        if (m_pcm_buf.size() < target_bytes) {
            m_pcm_buf.resize(target_bytes);
        }

        size_t filled = 0;
        if (!m_partial_tail.empty()) {
            const size_t copy_n = (m_partial_tail.size() <= target_bytes) ? m_partial_tail.size() : target_bytes;
            std::memcpy(m_pcm_buf.data(), m_partial_tail.data(), copy_n);
            filled = copy_n;
            m_partial_tail.erase(m_partial_tail.begin(), m_partial_tail.begin() + copy_n);
        }

        while (filled < target_bytes) {
            if (p_abort.is_aborting()) {
                stop_decoder_pipe();
                p_abort.check();
            }

            DWORD avail = 0;
            if (!PeekNamedPipe(m_hStdoutRead, nullptr, 0, nullptr, &avail, nullptr)) {
                // Pipe closed / broken -> EOF
                break;
            }
            if (avail == 0) {
                if (filled >= frame_bytes) {
                    // Return what we already have without stalling playback/scanner
                    break;
                }
                if (m_hProcess && WaitForSingleObject(m_hProcess, 0) == WAIT_OBJECT_0) {
                    // Process exited; re-check once for trailing bytes
                    if (!PeekNamedPipe(m_hStdoutRead, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) {
                        break;
                    }
                } else {
                    Sleep(2);
                    continue;
                }
            }

            DWORD to_read = static_cast<DWORD>(target_bytes - filled);
            if (avail > 0 && avail < to_read) {
                to_read = avail;
            }
            DWORD n = 0;
            if (!ReadFile(m_hStdoutRead, m_pcm_buf.data() + filled, to_read, &n, nullptr) || n == 0) {
                break;
            }
            filled += n;
        }

        // Ensure complete frames only; carry over any sub-frame tail bytes for next decode_run call
        const size_t usable_frames = filled / frame_bytes;
        if (usable_frames == 0) {
            stop_decoder_pipe();
            return false;
        }

        const size_t usable_bytes = usable_frames * frame_bytes;
        const size_t rem_bytes = filled - usable_bytes;
        if (rem_bytes > 0) {
            m_partial_tail.assign(m_pcm_buf.data() + usable_bytes, m_pcm_buf.data() + filled);
        }
        p_chunk.set_data_floatingpoint_ex(
            m_pcm_buf.data(),
            usable_bytes,
            m_sample_rate,
            m_channels,
            32,
            audio_chunk::FLAG_LITTLE_ENDIAN,
            audio_chunk::g_guess_channel_config(m_channels));
        return true;
    }

    void decode_seek(double p_seconds, abort_callback& p_abort) {
        p_abort.check();
        if (p_seconds < 0.0) p_seconds = 0.0;
        start_decoder_pipe(p_seconds, p_abort);
    }

    bool decode_can_seek() { return true; }
    bool decode_get_dynamic_info(file_info&, double&) { return false; }
    bool decode_get_dynamic_info_track(file_info&, double&) { return false; }
    void decode_on_idle(abort_callback&) {}
    void retag(const file_info&, abort_callback&) { throw exception_io_unsupported_format(); }
    void remove_tags(abort_callback&) { throw exception_io_unsupported_format(); }

    static bool g_is_our_content_type(const char*) { return false; }

    static bool g_is_our_path(const char* p_path, const char* p_extension) {
        if (!p_path || !*p_path) return false;
        if (is_youtube_url(p_path)) return false;
        // Local files only (file:// or drive/UNC path)
        if (_strnicmp(p_path, "http://", 7) == 0 ||
            _strnicmp(p_path, "https://", 8) == 0 ||
            _strnicmp(p_path, "yt+", 3) == 0 ||
            _strnicmp(p_path, "unpack://", 9) == 0) {
            return false;
        }
        return is_ffmpeg_media_extension(p_extension);
    }

    static const char* g_get_name() { return "FFmpeg Media Audio Decoder (YT-DLP Audio Bridge)"; }
    static const GUID g_get_guid() { return guid_input_ffmpeg_media; }

private:
    void stop_decoder_pipe() {
        if (m_hStdoutRead) {
            CloseHandle(m_hStdoutRead);
            m_hStdoutRead = nullptr;
        }
        if (m_hProcess) {
            if (WaitForSingleObject(m_hProcess, 0) != WAIT_OBJECT_0) {
                TerminateProcess(m_hProcess, 0);
                WaitForSingleObject(m_hProcess, 200);
            }
            CloseHandle(m_hProcess);
            m_hProcess = nullptr;
        }
        if (m_hThread) {
            CloseHandle(m_hThread);
            m_hThread = nullptr;
        }
    }

    void start_decoder_pipe(double start_sec, abort_callback& p_abort) {
        stop_decoder_pipe();
        m_partial_tail.clear();
        p_abort.check();

        if (m_ffmpeg_exe.empty() || !file_exists_w(m_ffmpeg_exe)) {
            throw exception_io_unsupported_format();
        }

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;

        HANDLE hRead = nullptr;
        HANDLE hWrite = nullptr;
        if (!CreatePipe(&hRead, &hWrite, &sa, 1 << 20)) {
            throw exception_io_data("Failed to create FFmpeg decoder pipe");
        }
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

        std::wstring cmd = quote_win32_arg(m_ffmpeg_exe) + L" -nostdin -hide_banner -loglevel error";
        if (start_sec > 0.0005) {
            cmd += L" -ss " + format_seek_sec_w(start_sec);
        }
        cmd += L" -i " + quote_win32_arg(m_native_path);
        cmd += L" -vn -f f32le -ac " + std::to_wstring(m_channels) +
               L" -ar " + std::to_wstring(m_sample_rate) + L" pipe:1";

        PROCESS_INFORMATION pi{};
        bool launched = launch_ffmpeg_with_pipe(cmd, hWrite, false, pi);
        CloseHandle(hWrite);
        if (!launched) {
            CloseHandle(hRead);
            throw exception_io_data("Failed to launch ffmpeg.exe decoder");
        }

        m_hStdoutRead = hRead;
        m_hProcess = pi.hProcess;
        m_hThread = pi.hThread;
    }

    std::wstring m_native_path;
    std::wstring m_ffmpeg_exe;
    FfmpegMediaProbeInfo m_probe;
    uint32_t m_sample_rate = 48000;
    uint32_t m_channels = 2;
    t_filestats m_stats = filestats_invalid;

    HANDLE m_hStdoutRead = nullptr;
    HANDLE m_hProcess = nullptr;
    HANDLE m_hThread = nullptr;
    std::vector<uint8_t> m_pcm_buf;
    std::vector<uint8_t> m_partial_tail;
};

static input_singletrack_factory_t<ffmpeg_media_input> g_ffmpeg_media_input_factory;

} // namespace

#endif // FB2K_PLUGIN_BUILD

} // namespace fb2k_playsound
