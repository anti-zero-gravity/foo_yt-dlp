#include "../src/plugin/stdafx.h"
#include "../src/plugin/config.h"
#include "../src/plugin/playsound_runner.h"
#include "../src/plugin/wav_renderer.h"
#include "../src/plugin/youtube_utils.h"
#include "../src/plugin/ffmpeg_media_input.h"

#include <shellapi.h>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <limits>

using namespace fb2k_playsound;

namespace {

int g_failures = 0;
int g_checks = 0;

void check_impl(bool cond, const char* expr, int line) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::cerr << "[FAIL] Line " << line << ": " << expr << "\n";
    }
}

#define CHECK(expr) check_impl(static_cast<bool>(expr), #expr, __LINE__)

int32_t read_pcm24_le(const uint8_t* p) {
    int32_t v = static_cast<int32_t>(p[0]) |
                (static_cast<int32_t>(p[1]) << 8) |
                (static_cast<int32_t>(p[2]) << 16);
    if (v & 0x00800000) {
        v |= ~0x00FFFFFF; // sign-extend 24-bit -> 32-bit
    }
    return v;
}

bool pe_dll_exports_symbol(const std::wstring& dll_path, const char* symbol_name) {
    HANDLE hFile = CreateFileW(dll_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(hFile, nullptr);
    if (sz < 512 || sz == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return false;
    }
    std::vector<uint8_t> buf(sz);
    DWORD rd = 0;
    bool ok = ReadFile(hFile, buf.data(), sz, &rd, nullptr) && (rd == sz);
    CloseHandle(hFile);
    if (!ok) return false;

    auto rva_to_off = [&](uint32_t rva, uint32_t pe_off, uint16_t num_sec, uint16_t opt_sz) -> uint32_t {
        uint32_t sec_table = pe_off + 24 + opt_sz;
        for (uint16_t i = 0; i < num_sec; ++i) {
            uint32_t s = sec_table + i * 40;
            if (s + 40 > buf.size()) break;
            uint32_t va = *reinterpret_cast<const uint32_t*>(&buf[s + 12]);
            uint32_t vsz = *reinterpret_cast<const uint32_t*>(&buf[s + 8]);
            uint32_t raw_sz = *reinterpret_cast<const uint32_t*>(&buf[s + 16]);
            uint32_t raw_ptr = *reinterpret_cast<const uint32_t*>(&buf[s + 20]);
            uint32_t span = (vsz > raw_sz) ? vsz : raw_sz;
            if (rva >= va && rva < va + span) {
                return raw_ptr + (rva - va);
            }
        }
        return 0;
    };

    uint32_t pe_off = *reinterpret_cast<const uint32_t*>(&buf[0x3C]);
    if (pe_off + 264 > buf.size()) return false;
    uint16_t num_sec = *reinterpret_cast<const uint16_t*>(&buf[pe_off + 6]);
    uint16_t opt_sz = *reinterpret_cast<const uint16_t*>(&buf[pe_off + 20]);
    uint16_t magic = *reinterpret_cast<const uint16_t*>(&buf[pe_off + 24]);

    uint32_t exp_rva = 0;
    if (magic == 0x20B) { // PE32+ (x64)
        exp_rva = *reinterpret_cast<const uint32_t*>(&buf[pe_off + 24 + 112]);
    } else if (magic == 0x10B) { // PE32 (x86)
        exp_rva = *reinterpret_cast<const uint32_t*>(&buf[pe_off + 24 + 96]);
    }
    if (exp_rva == 0) return false;

    uint32_t exp_off = rva_to_off(exp_rva, pe_off, num_sec, opt_sz);
    if (exp_off == 0 || exp_off + 40 > buf.size()) return false;

    uint32_t num_names = *reinterpret_cast<const uint32_t*>(&buf[exp_off + 24]);
    uint32_t names_rva = *reinterpret_cast<const uint32_t*>(&buf[exp_off + 32]);
    uint32_t names_off = rva_to_off(names_rva, pe_off, num_sec, opt_sz);
    if (names_off == 0 || names_off + num_names * 4 > buf.size()) return false;

    for (uint32_t i = 0; i < num_names; ++i) {
        uint32_t n_rva = *reinterpret_cast<const uint32_t*>(&buf[names_off + i * 4]);
        uint32_t n_off = rva_to_off(n_rva, pe_off, num_sec, opt_sz);
        if (n_off > 0 && n_off < buf.size()) {
            const char* name = reinterpret_cast<const char*>(&buf[n_off]);
            if (std::strcmp(name, symbol_name) == 0) return true;
        }
    }
    return false;
}

void test_affinity_mask_parsing() {
    bool fb = false;
    // Fallback / invalid inputs -> 0u (All CPU Cores) with fb=true
    CHECK(parse_affinity_mask(nullptr, &fb) == 0u && fb);
    CHECK(parse_affinity_mask("", &fb) == 0u && fb);
    CHECK(parse_affinity_mask("   \t\r\n  ", &fb) == 0u && fb);
    CHECK(parse_affinity_mask("-2", &fb) == 0u && fb);
    CHECK(parse_affinity_mask("+2", &fb) == 0u && fb);
    CHECK(parse_affinity_mask("16abc", &fb) == 0u && fb);
    CHECK(parse_affinity_mask("33", &fb) == 0u && fb);           // >32 decimal core out of range
    CHECK(parse_affinity_mask("4294967296", &fb) == 0u && fb);   // overflow
    CHECK(parse_affinity_mask("&h100000000", &fb) == 0u && fb);  // 2^32 hex overflow
    CHECK(parse_affinity_mask("0x100000000", &fb) == 0u && fb);  // 2^32 hex overflow
    CHECK(parse_affinity_mask("&h", &fb) == 0u && fb);

    // 0 / &h0 / 0x0 -> All CPU Cores (0u, not fallback)
    CHECK(parse_affinity_mask("0", &fb) == 0u && !fb);
    CHECK(parse_affinity_mask("&h0", &fb) == 0u && !fb);
    CHECK(parse_affinity_mask("0x0", &fb) == 0u && !fb);
    CHECK(format_affinity_summary("0") == L"All CPU Cores");

    // Plain decimal 1..32 -> 1-based Core #1..#32 (bit N-1)
    CHECK(parse_affinity_mask("1", &fb) == 0x1u && !fb);
    CHECK(parse_affinity_mask("2", &fb) == 0x2u && !fb);
    CHECK(parse_affinity_mask("11", &fb) == 0x400u && !fb);
    CHECK(parse_affinity_mask("32", &fb) == 0x80000000u && !fb);

    // &h / 0x hex bitmask mode
    CHECK(parse_affinity_mask("&hB", &fb) == 0xBu && !fb);
    CHECK(parse_affinity_mask("  &H800  ", &fb) == 0x800u && !fb);
    CHECK(parse_affinity_mask("  0x800  ", &fb) == 0x800u && !fb);
    CHECK(parse_affinity_mask("0X80000000", &fb) == 0x80000000u && !fb);
    CHECK(parse_affinity_mask("&hFFFFFFFF", &fb) == 0xFFFFFFFFu && !fb);

    // Summary & playsound arg checks
    CHECK(format_affinity_summary("1") == L"Core #1 (0x1)");
    CHECK(format_affinity_summary("99") == L"All CPU Cores (core not found)");
    CHECK(format_affinity_summary("abc") == L"All CPU Cores (invalid)");
    CHECK(format_affinity_arg_for_playsound("1") == L"0x1");
    CHECK(!format_affinity_arg_for_playsound("0").empty());
    CHECK(format_affinity_arg_for_playsound("0") != L"0x0");
}

void test_paths_and_quoting(const std::wstring& repo_root) {
    // UTF-8 <-> UTF-16 roundtrip with Japanese + spaces
    const std::wstring orig = L"D:\\音楽 ライブラリ\\テスト アルバム\\01 曲名.flac";
    CHECK(utf8_to_wide(wide_to_utf8(orig)) == orig);

    // Pasted quoted path + env expansion
    std::wstring expanded = expand_and_trim_path(L"  \"%SystemRoot%\\System32\"  ");
    CHECK(!expanded.empty() && expanded.front() != L'"' && dir_exists_w(expanded));

    // CommandLineToArgvW verification for tricky paths (spaces, quotes, trailing backslash)
    const std::vector<std::wstring> tricky_args = {
        L"simple.wav",
        L"C:\\Music Folder\\image.wav",
        L"C:\\Trailing Slash\\",
        L"arg with \"inner\" quotes\\"
    };
    std::wstring cmd = L"\"dummy.exe\"";
    for (const auto& a : tricky_args) {
        cmd += L" " + quote_win32_arg(a);
    }
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmd.c_str(), &argc);
    CHECK(argv != nullptr && argc == static_cast<int>(tricky_args.size() + 1));
    if (argv) {
        for (size_t i = 0; i < tricky_args.size(); ++i) {
            CHECK(tricky_args[i] == argv[i + 1]);
        }
        LocalFree(argv);
    }

    // playsound.exe resolution: build\playsound.exe and build\x64 -> parent fallback
    std::wstring build_dir = join_path_w(repo_root, L"build");
    std::wstring build_x64_dir = join_path_w(build_dir, L"x64");
    CHECK(!resolve_playsound_exe_path(L"", build_dir).empty());
    CHECK(!resolve_playsound_exe_path(L"", build_x64_dir).empty());
    CHECK(resolve_playsound_exe_path(L"C:\\nonexistent_dir_12345\\playsound.exe", build_dir).empty());
}

void test_registry_isolated() {
    // Capture live sound alias before test to prove we NEVER mutate it
    std::wstring live_before;
    bool had_live_before = read_sound_alias_registry(live_before);

    const wchar_t* kTestSubkey = L"Software\\fb2k_playsound_unit_test_isolated\\Current";
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\fb2k_playsound_unit_test_isolated");

    bool updated = false;
    std::wstring err;

    // Empty path rejected
    CHECK(!sync_sound_alias_registry(L"", &updated, &err, kTestSubkey));
    CHECK(!err.empty());

    // Initial write (Unicode path)
    const std::wstring path1 = L"Y:\\M\\playsound\\日本語テスト\\image.wav";
    CHECK(sync_sound_alias_registry(path1, &updated, &err, kTestSubkey) && updated);

    std::wstring read_back;
    CHECK(read_sound_alias_registry(read_back, kTestSubkey) && read_back == path1);

    // Idempotent write (no redundant write)
    CHECK(sync_sound_alias_registry(path1, &updated, &err, kTestSubkey) && !updated);

    // Update to new path
    const std::wstring path2 = L"R:\\ramdisk\\image.wav";
    CHECK(sync_sound_alias_registry(path2, &updated, &err, kTestSubkey) && updated);
    CHECK(read_sound_alias_registry(read_back, kTestSubkey) && read_back == path2);

    // Cleanup disposable test key
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\fb2k_playsound_unit_test_isolated");

    // Verify live sound alias registry was NOT touched
    std::wstring live_after;
    bool had_live_after = read_sound_alias_registry(live_after);
    CHECK(had_live_before == had_live_after && live_before == live_after);
}

void test_pcm24_wav_writer(const std::wstring& tmp_dir) {
    ensure_directory_exists(tmp_dir);

    // 1. Stereo 48kHz boundary clamping + NaN handling
    const std::wstring wav_stereo = join_path_w(tmp_dir, L"writer_stereo.wav");
    {
        Pcm24WavWriter w;
        std::wstring err;
        CHECK(w.open(wav_stereo, 48000, 2, 0, &err));
        const float samples[8] = {
            -2.0f,
            -1.0f,
            -0.5f,
            0.0f,
            0.5f,
            1.0f,
            2.0f,
            std::numeric_limits<float>::quiet_NaN()
        };
        CHECK(w.write_samples(samples, 8, &err));
        CHECK(w.frames_written() == 4);
        CHECK(w.finalize(&err));
    }

    {
        HANDLE h = CreateFileW(wav_stereo.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD sz = GetFileSize(h, nullptr);
            CHECK(sz == 68 + 24);
            std::vector<uint8_t> b(sz);
            DWORD rd = 0;
            CHECK(ReadFile(h, b.data(), sz, &rd, nullptr) && rd == sz);
            CloseHandle(h);

            CHECK(std::memcmp(&b[0], "RIFF", 4) == 0);
            CHECK(*reinterpret_cast<uint32_t*>(&b[4]) == 84u);
            CHECK(std::memcmp(&b[8], "WAVE", 4) == 0);
            CHECK(std::memcmp(&b[12], "fmt ", 4) == 0);
            CHECK(*reinterpret_cast<uint32_t*>(&b[16]) == 40u);
            CHECK(*reinterpret_cast<uint16_t*>(&b[20]) == 0xFFFEu);
            CHECK(*reinterpret_cast<uint16_t*>(&b[22]) == 2u);
            CHECK(*reinterpret_cast<uint32_t*>(&b[24]) == 48000u);
            CHECK(*reinterpret_cast<uint16_t*>(&b[34]) == 24u);
            CHECK(std::memcmp(&b[60], "data", 4) == 0);
            CHECK(*reinterpret_cast<uint32_t*>(&b[64]) == 24u);

            CHECK(read_pcm24_le(&b[68 + 0])  == -8388608);
            CHECK(read_pcm24_le(&b[68 + 3])  == -8388608);
            CHECK(read_pcm24_le(&b[68 + 6])  == -4194304);
            CHECK(read_pcm24_le(&b[68 + 9])  == 0);
            CHECK(read_pcm24_le(&b[68 + 12]) == 4194304);
            CHECK(read_pcm24_le(&b[68 + 15]) == 8388607);
            CHECK(read_pcm24_le(&b[68 + 18]) == 8388607);
            CHECK(read_pcm24_le(&b[68 + 21]) == 0); // NaN -> 0
        }
    }

    // 2. Mono odd-byte RIFF word-alignment pad check (3 samples = 9 bytes + 1 pad byte)
    const std::wstring wav_mono = join_path_w(tmp_dir, L"writer_mono_odd.wav");
    {
        Pcm24WavWriter w;
        CHECK(w.open(wav_mono, 44100, 1));
        const double mono_samples[3] = { 0.25, -0.25, 0.0 };
        CHECK(w.write_samples(mono_samples, 3));
        CHECK(w.finalize());

        WIN32_FILE_ATTRIBUTE_DATA fad{};
        CHECK(GetFileAttributesExW(wav_mono.c_str(), GetFileExInfoStandard, &fad));
        CHECK(fad.nFileSizeLow == 68u + 9u + 1u); // 78 bytes (even-aligned)
    }

    // 3. abort_and_delete removes partial file
    const std::wstring wav_aborted = join_path_w(tmp_dir, L"writer_aborted.wav");
    {
        Pcm24WavWriter w;
        CHECK(w.open(wav_aborted, 48000, 2));
        const float s[2] = { 0.1f, -0.1f };
        CHECK(w.write_samples(s, 2));
        w.abort_and_delete();
        CHECK(!file_exists_w(wav_aborted));
    }
}

void test_ffmpeg_renderer(const std::wstring& repo_root, const std::wstring& tmp_dir) {
    std::wstring ff = resolve_ffmpeg_exe_path(L"", join_path_w(repo_root, L"build"), tmp_dir);
    CHECK(!ff.empty());
    if (ff.empty()) return;

    const std::wstring unicode_sub = join_path_w(tmp_dir, L"日本語 スペース テスト");
    ensure_directory_exists(unicode_sub);

    // Create a 1.0s 48kHz stereo source FLAC using Pcm24WavWriter -> ffmpeg
    const std::wstring src_wav = join_path_w(unicode_sub, L"src_1sec.wav");
    {
        Pcm24WavWriter w;
        CHECK(w.open(src_wav, 48000, 2));
        std::vector<float> pcm(48000 * 2, 0.125f);
        CHECK(w.write_samples(pcm.data(), pcm.size()));
        CHECK(w.finalize());
    }

    // Render sliced 0.40s segment starting at 0.25s
    const std::wstring out_wav = join_path_w(unicode_sub, L"image.wav");
    FfmpegRenderRequest req;
    req.ffmpeg_exe = ff;
    req.input_path = src_wav;
    req.output_wav_path = out_wav;
    req.start_sec = 0.25;
    req.duration_sec = 0.40;

    std::atomic<bool> cancel{false};
    std::wstring err;
    CHECK(render_wav_with_ffmpeg(req, &cancel, &err));
    CHECK(file_exists_w(out_wav));

    // Verify rendered segment size (~19200 frames * 6 bytes = 115200 data bytes)
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    CHECK(GetFileAttributesExW(out_wav.c_str(), GetFileExInfoStandard, &fad));
    CHECK(fad.nFileSizeLow >= 115000u && fad.nFileSizeLow <= 116000u);

    // Error path: nonexistent input file deletes existing out_wav or fails cleanly without leaving corrupt WAV
    FfmpegRenderRequest bad_req = req;
    bad_req.input_path = join_path_w(unicode_sub, L"missing_input.flac");
    CHECK(!render_wav_with_ffmpeg(bad_req, &cancel, &err));
    CHECK(!err.empty());

    // Pre-cancelled flag
    cancel.store(true);
    CHECK(!render_wav_with_ffmpeg(req, &cancel, &err));
}

void test_playsound_runner_lifecycle() {
    std::wstring cmd_exe = expand_and_trim_path(L"%SystemRoot%\\System32\\cmd.exe");
    CHECK(file_exists_w(cmd_exe));

    // 1. Natural exit fires callback and sets finished_naturally() == true
    {
        PlaysoundRunner runner;
        std::atomic<int> cb_count{0};
        HANDLE hDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);

        std::wstring err;
        CHECK(runner.start(cmd_exe, L"/c exit 0", [&](DWORD code) {
            if (code == 0) cb_count.fetch_add(1);
            SetEvent(hDone);
        }, &err));

        CHECK(WaitForSingleObject(hDone, 5000) == WAIT_OBJECT_0);
        CloseHandle(hDone);
        CHECK(cb_count.load() == 1);
        CHECK(runner.finished_naturally());
        CHECK(runner.last_exit_code() == 0);
    }

    // 2. Manual stop terminates long-running process fast and does NOT fire natural-exit callback
    {
        PlaysoundRunner runner;
        std::atomic<int> cb_count{0};
        CHECK(runner.start(cmd_exe, L"/c ping -n 6 127.0.0.1 >nul", [&](DWORD) {
            cb_count.fetch_add(1);
        }));
        Sleep(80);
        CHECK(runner.is_running());

        auto t0 = std::chrono::steady_clock::now();
        runner.stop();
        auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();

        CHECK(!runner.is_running());
        CHECK(!runner.finished_naturally());
        CHECK(cb_count.load() == 0);
        CHECK(elapsed_ms < 1500);
    }

    // 3. Rapid start/restart stress test
    {
        PlaysoundRunner runner;
        for (int i = 0; i < 8; ++i) {
            CHECK(runner.start(cmd_exe, L"/c ping -n 4 127.0.0.1 >nul"));
        }
        runner.stop();
        CHECK(!runner.is_running());
    }
}

void test_built_dlls(const std::wstring& repo_root) {
    const std::wstring dll_x64 = join_path_w(repo_root, L"build\\x64\\foo_yt-dlp.dll");
    const std::wstring dll_x86 = join_path_w(repo_root, L"build\\x86\\foo_yt-dlp.dll");

    CHECK(file_exists_w(dll_x64));
    CHECK(file_exists_w(dll_x86));
    CHECK(pe_dll_exports_symbol(dll_x64, "foobar2000_get_interface"));
    CHECK(pe_dll_exports_symbol(dll_x86, "foobar2000_get_interface"));

#if defined(_M_X64)
    // Read-only dynamic load test using shared.dll from D:\music\foobar2000 if present
    const std::wstring fb2k_dir = L"D:\\music\\foobar2000";
    if (file_exists_w(join_path_w(fb2k_dir, L"shared.dll"))) {
        SetDllDirectoryW(fb2k_dir.c_str());
        HMODULE hMod = LoadLibraryW(dll_x64.c_str());
        CHECK(hMod != nullptr);
        if (hMod) {
            FARPROC proc = GetProcAddress(hMod, "foobar2000_get_interface");
            CHECK(proc != nullptr);
            FreeLibrary(hMod);
        }
        SetDllDirectoryW(nullptr);
    }
#endif
}

void test_youtube_utils(const std::wstring& tmp_dir) {
    CHECK(is_youtube_url("https://www.youtube.com/watch?v=8_09QVEGpeE"));
    CHECK(is_youtube_url("https://youtu.be/8_09QVEGpeE"));
    CHECK(is_youtube_url("https://music.youtube.com/watch?v=8_09QVEGpeE&list=PL12345"));
    CHECK(is_youtube_url("https://www.youtube.com/playlist?list=PL1234567890"));
    CHECK(is_youtube_url("yt+https://www.youtube.com/watch?v=8_09QVEGpeE"));
    CHECK(!is_youtube_url("https://example.com/watch?v=8_09QVEGpeE"));
    CHECK(!is_youtube_url("file://C:/music/test.flac"));

    CHECK(!is_youtube_playlist_only_url("https://www.youtube.com/watch?v=8_09QVEGpeE&list=PL123"));
    CHECK(is_youtube_playlist_only_url("https://www.youtube.com/playlist?list=PL123"));

    CHECK(extract_video_id("https://www.youtube.com/watch?v=8_09QVEGpeE") == "8_09QVEGpeE");
    CHECK(extract_video_id("https://youtu.be/8_09QVEGpeE?t=42") == "8_09QVEGpeE");
    CHECK(extract_video_id("yt+https://www.youtube.com/watch?v=8_09QVEGpeE") == "8_09QVEGpeE");
    CHECK(extract_video_id("261207_113610_[8_09QVEGpeE][aron!][title][3m35s][opus][48k][128].webm") == "8_09QVEGpeE");

    CHECK(format_duration_ms_style(151) == L"2m31s");
    CHECK(format_duration_ms_style(5172) == L"86m12s");
    CHECK(format_duration_ms_style(5) == L"0m05s");
    CHECK(format_asr_khz(48000) == L"48k");
    CHECK(format_asr_khz(44100) == L"44.1k");
    CHECK(sanitize_filename_field(L"a/b:c*[MV]?") == L"a_b_c_(MV)");

    SYSTEMTIME st{};
    st.wYear = 2026; st.wMonth = 12; st.wDay = 7;
    st.wHour = 11; st.wMinute = 36; st.wSecond = 10;
    CHECK(format_timestamp_yymmdd_hhmmss(st) == L"261207_113610");

    std::wstring fn = build_youtube_cache_filename(
        L"261207_113610", "8_09QVEGpeE", L"aron!", L"Song [MV]", 151, L"opus", 48000, 128, L"webm");
    CHECK(fn == L"261207_113610_[8_09QVEGpeE][aron!][Song (MV)][2m31s][opus][48k][128].webm");

    int wait_s = 0;
    CHECK(parse_ytdlp_sleep_line("[download] Sleeping 5.00 seconds as required by the site...", wait_s));
    CHECK(wait_s == 5);

    double pct = 0.0;
    std::string eta;
    CHECK(parse_ytdlp_progress_line("[download]  15.2% of    3.28MiB at   20.22MiB/s ETA 00:02", pct, eta));
    CHECK(pct > 15.1 && pct < 15.3);
    CHECK(eta == "00:02");
    CHECK(parse_ytdlp_progress_line("[download]   0.0% of    3.28MiB at  Unknown B/s ETA Unknown", pct, eta));
    CHECK(eta == "--:--");

    // JSON parsing (single + playlist with unicode escape)
    std::vector<YoutubeTrackMeta> entries;
    std::string pl_title;
    const char* single_json =
        R"({"id":"8_09QVEGpeE","title":"Macram\u00e9 \u30c6\u30b9\u30c8","uploader":"aron!","upload_date":"20260508","duration":216})";
    CHECK(parse_ytdlp_flat_json(single_json, entries, &pl_title));
    CHECK(entries.size() == 1);
    CHECK(entries[0].video_id == "8_09QVEGpeE");
    CHECK(entries[0].uploader == "aron!");
    CHECK(entries[0].upload_date == "20260508");
    CHECK(entries[0].duration_sec == 216.0);

    const char* pl_json =
        R"({"title":"My Playlist","entries":[{"id":"aaaaaaaaaaa","title":"Track 1","channel":"Ch1","duration":120},{"id":"bbbbbbbbbbb","title":"Track 2","uploader":"Up2","duration":245}]})";
    CHECK(parse_ytdlp_flat_json(pl_json, entries, &pl_title));
    CHECK(pl_title == "My Playlist");
    CHECK(entries.size() == 2);
    CHECK(entries[0].video_id == "aaaaaaaaaaa");
    CHECK(entries[0].uploader == "Ch1");
    CHECK(entries[1].video_id == "bbbbbbbbbbb");
    CHECK(entries[1].duration_sec == 245.0);

    // Cache lookup test
    std::wstring yt_dir = join_path_w(tmp_dir, L"yt_cache");
    ensure_directory_exists(yt_dir);
    std::wstring part_file = join_path_w(yt_dir, L"261207_113610_[8_09QVEGpeE].webm.part");
    HANDLE hPart = CreateFileW(part_file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hPart != INVALID_HANDLE_VALUE) CloseHandle(hPart);
    CHECK(find_cached_youtube_audio(yt_dir, "8_09QVEGpeE").empty());

    // Staging & un-renamed intermediate files must be ignored
    std::wstring stage_file = join_path_w(yt_dir, L".staging_261207_141512_8_09QVEGpeE.webm");
    HANDLE hStage = CreateFileW(stage_file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hStage != INVALID_HANDLE_VALUE) CloseHandle(hStage);
    std::wstring inter_file = join_path_w(yt_dir, L"261207_141512_[8_09QVEGpeE].webm");
    HANDLE hInter = CreateFileW(inter_file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hInter != INVALID_HANDLE_VALUE) CloseHandle(hInter);
    CHECK(find_cached_youtube_audio(yt_dir, "8_09QVEGpeE").empty());

    std::wstring real_file = join_path_w(yt_dir, fn);
    HANDLE hReal = CreateFileW(real_file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hReal != INVALID_HANDLE_VALUE) CloseHandle(hReal);
    CHECK(find_cached_youtube_audio(yt_dir, "8_09QVEGpeE") == real_file);

    // Query placeholder URL & 100% completed progress line tests
    std::string q_url = make_yt_query_placeholder_url("q_42");
    CHECK(is_yt_scheme_url(q_url));
    CHECK(is_yt_query_placeholder_url(q_url));
    CHECK(extract_yt_query_token(q_url) == "q_42");
    CHECK(extract_video_id(q_url).empty());
    CHECK(!is_yt_query_placeholder_url("yt+https://www.youtube.com/watch?v=8_09QVEGpeE"));

    double pct100 = 0.0;
    std::string eta100;
    CHECK(parse_ytdlp_progress_line("[download] 100% of    3.28MiB in 00:00:00 at 44.37MiB/s", pct100, eta100));
    CHECK(pct100 >= 99.9);
    CHECK(eta100 == "00:00");

    // read_wav_duration_seconds & read_wav_all_samples_float test using a 0.5s 48kHz 2ch 24-bit WAV
    std::wstring dur_wav = join_path_w(tmp_dir, L"dur_probe.wav");
    {
        Pcm24WavWriter w;
        CHECK(w.open(dur_wav, 48000, 2));
        std::vector<float> samples(24000 * 2, 0.0f);
        samples[0] = 0.5f;
        samples[1] = -0.25f;
        CHECK(w.write_samples(samples.data(), samples.size()));
        CHECK(w.finalize());
    }
    double measured_dur = 0.0;
    CHECK(read_wav_duration_seconds(dur_wav, measured_dur));
    CHECK(measured_dur > 0.49 && measured_dur < 0.51);

    std::vector<float> loaded_samples;
    uint32_t loaded_srate = 0, loaded_ch = 0, loaded_mask = 0;
    CHECK(read_wav_all_samples_float(dur_wav, loaded_samples, loaded_srate, loaded_ch, loaded_mask));
    CHECK(loaded_srate == 48000);
    CHECK(loaded_ch == 2);
    CHECK(loaded_samples.size() == 24000 * 2);
    CHECK(std::fabs(loaded_samples[0] - 0.5f) < 1e-5f);
    CHECK(std::fabs(loaded_samples[1] - (-0.25f)) < 1e-5f);
}

void test_ffmpeg_media_input() {
    CHECK(kDefaultFlyingOverlapMs == 210u);

    // Supported video / broadcast container extensions
    CHECK(is_ffmpeg_media_extension("ts"));
    CHECK(is_ffmpeg_media_extension(".TS"));
    CHECK(is_ffmpeg_media_extension("m2ts"));
    CHECK(is_ffmpeg_media_extension("mts"));
    CHECK(is_ffmpeg_media_extension("avi"));
    CHECK(is_ffmpeg_media_extension("flv"));
    CHECK(is_ffmpeg_media_extension("mov"));
    CHECK(is_ffmpeg_media_extension("wmv"));
    CHECK(is_ffmpeg_media_extension("vob"));
    CHECK(is_ffmpeg_media_extension("rmvb"));

    // Native foobar2000 formats must NOT be hijacked
    CHECK(!is_ffmpeg_media_extension("mp3"));
    CHECK(!is_ffmpeg_media_extension("flac"));
    CHECK(!is_ffmpeg_media_extension("wav"));
    CHECK(!is_ffmpeg_media_extension("mp4"));
    CHECK(!is_ffmpeg_media_extension("m4a"));
    CHECK(!is_ffmpeg_media_extension("mkv"));
    CHECK(!is_ffmpeg_media_extension("webm"));
    CHECK(!is_ffmpeg_media_extension("txt"));
    CHECK(!is_ffmpeg_media_extension(""));
    CHECK(!is_ffmpeg_media_extension(nullptr));

    // Parse realistic MPEG-TS probe output
    const std::string ts_stderr =
        "Input #0, mpegts, from 'E:\\YK-PC\\Desktop\\Everyday.ts':\n"
        "  Metadata:\n"
        "    title           : Everyday Live\n"
        "    artist          : Sample Band\n"
        "  Duration: 00:04:12.50, start: 1.400000, bitrate: 8420 kb/s\n"
        "  Program 1\n"
        "  Stream #0:0[0x100]: Video: h264 (High), yuv420p, 1920x1080, 29.97 fps\n"
        "  Stream #0:1[0x101](jpn): Audio: aac (LC) ([15][0][0][0] / 0x000F), 48000 Hz, stereo, fltp, 192 kb/s\n";

    FfmpegMediaProbeInfo info;
    CHECK(parse_ffmpeg_probe_stderr(ts_stderr, info));
    CHECK(info.has_audio);
    CHECK(std::fabs(info.duration_sec - 252.50) < 0.01);
    CHECK(info.sample_rate == 48000u);
    CHECK(info.channels == 2u);
    CHECK(info.bitrate_kbps == 192u);
    CHECK(info.audio_codec == "aac");
    CHECK(info.title == "Everyday Live");
    CHECK(info.artist == "Sample Band");

    // Video-only file must return false
    const std::string video_only =
        "Input #0, avi, from 'silent.avi':\n"
        "  Duration: 00:00:10.00, start: 0.000000, bitrate: 1000 kb/s\n"
        "  Stream #0:0: Video: mpeg4, yuv420p, 640x480, 30 fps\n";
    FfmpegMediaProbeInfo no_aud;
    CHECK(!parse_ffmpeg_probe_stderr(video_only, no_aud));
    CHECK(!no_aud.has_audio);
}

} // namespace

int wmain() {
    std::wstring exe_dir = get_this_module_dir_w();
    // exe is in <repo>\build\tests\<arch>\test_core.exe -> 3 levels up is <repo>
    std::wstring repo_root = get_parent_dir_w(get_parent_dir_w(get_parent_dir_w(exe_dir)));
    std::wstring tmp_dir = join_path_w(repo_root, L"build\\tests\\tmp_" + std::to_wstring(GetCurrentProcessId()));

    std::cout << "Running fb2k-snd core test suite (" << (sizeof(void*) == 8 ? "x64" : "x86") << ")...\n";

    test_affinity_mask_parsing();
    test_paths_and_quoting(repo_root);
    test_registry_isolated();
    test_pcm24_wav_writer(tmp_dir);
    test_ffmpeg_renderer(repo_root, tmp_dir);
    test_playsound_runner_lifecycle();
    test_youtube_utils(tmp_dir);
    test_ffmpeg_media_input();
    test_built_dlls(repo_root);

    // Clean up temporary test files
    std::wstring cleanup_cmd = L"\"" + expand_and_trim_path(L"%SystemRoot%\\System32\\cmd.exe") +
                               L"\" /c rmdir /s /q " + quote_win32_arg(tmp_dir);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cleanup_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    std::cout << "Completed " << g_checks << " assertions, " << g_failures << " failure(s).\n";
    return (g_failures == 0) ? 0 : 1;
}
