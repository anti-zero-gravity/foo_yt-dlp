#include "stdafx.h"
#include "config.h"

#include <cctype>
#include <cerrno>
#include <cwchar>

namespace fb2k_playsound {

#ifdef FB2K_PLUGIN_BUILD
cfg_string cfg_wav_dir(guid_cfg_wav_dir, "");
cfg_string cfg_playsound_path(guid_cfg_playsound_path, "");
cfg_string cfg_ffmpeg_path(guid_cfg_ffmpeg_path, "");
cfg_string cfg_affinity_mask(guid_cfg_affinity_mask, "2");
cfg_uint   cfg_render_mode(guid_cfg_render_mode, static_cast<t_uint32>(RenderMode::FfmpegDirect));
cfg_string cfg_youtube_dir(guid_cfg_youtube_dir, "");
cfg_uint   cfg_flying_overlap_ms(guid_cfg_flying_overlap_ms, 80);
cfg_bool   cfg_auto_play_on_add(guid_cfg_auto_play_on_add, true);
#endif

std::wstring utf8_to_wide(const char* str) {
    if (!str || !*str) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, str, -1, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str, -1, out.data(), needed);
    return out;
}

std::wstring utf8_to_wide(const std::string& str) {
    return utf8_to_wide(str.c_str());
}

std::string wide_to_utf8(const std::wstring& wstr) {
    if (wstr.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, out.data(), needed, nullptr, nullptr);
    return out;
}

static std::wstring trim_quotes_and_spaces(const std::wstring& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n')) ++b;
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r' || s[e - 1] == L'\n')) --e;
    if (e - b >= 2 && s[b] == L'"' && s[e - 1] == L'"') {
        ++b;
        --e;
        while (b < e && (s[b] == L' ' || s[b] == L'\t')) ++b;
        while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t')) --e;
    }
    return s.substr(b, e - b);
}

std::wstring expand_and_trim_path(const std::wstring& raw_path) {
    std::wstring trimmed = trim_quotes_and_spaces(raw_path);
    if (trimmed.empty()) return {};
    if (trimmed.find(L'%') != std::wstring::npos) {
        DWORD needed = ExpandEnvironmentStringsW(trimmed.c_str(), nullptr, 0);
        if (needed > 1) {
            std::wstring expanded(static_cast<size_t>(needed - 1), L'\0');
            DWORD written = ExpandEnvironmentStringsW(trimmed.c_str(), expanded.data(), needed);
            if (written > 0) {
                trimmed = trim_quotes_and_spaces(expanded);
            }
        }
    }
    return trimmed;
}

bool file_exists_w(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

bool dir_exists_w(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

std::wstring join_path_w(const std::wstring& dir, const std::wstring& leaf) {
    if (dir.empty()) return leaf;
    if (leaf.empty()) return dir;
    std::wstring out = dir;
    while (!out.empty() && (out.back() == L'\\' || out.back() == L'/')) {
        if (out.size() == 3 && out[1] == L':') break; // preserve "C:\"
        out.pop_back();
    }
    if (!out.empty() && out.back() != L'\\' && out.back() != L'/') {
        out.push_back(L'\\');
    }
    size_t b = 0;
    while (b < leaf.size() && (leaf[b] == L'\\' || leaf[b] == L'/')) ++b;
    out.append(leaf.substr(b));
    return out;
}

std::wstring get_parent_dir_w(const std::wstring& path) {
    if (path.empty()) return {};
    std::wstring clean = path;
    while (clean.size() > 3 && (clean.back() == L'\\' || clean.back() == L'/')) {
        clean.pop_back();
    }
    size_t pos = clean.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return {};
    if (pos == 2 && clean.size() >= 3 && clean[1] == L':') {
        return clean.substr(0, 3);
    }
    return clean.substr(0, pos);
}

std::wstring get_full_path_w(const std::wstring& path) {
    if (path.empty()) return {};
    DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed <= 1) return path;
    std::wstring buf(static_cast<size_t>(needed - 1), L'\0');
    DWORD len = GetFullPathNameW(path.c_str(), needed, buf.data(), nullptr);
    if (len == 0 || len >= needed) return path;
    buf.resize(len);
    return buf;
}

static void module_anchor_symbol() {}

std::wstring get_this_module_dir_w() {
    HMODULE hMod = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&module_anchor_symbol),
            &hMod)) {
        hMod = nullptr;
    }
    std::wstring buf(1024, L'\0');
    DWORD len = GetModuleFileNameW(hMod, buf.data(), static_cast<DWORD>(buf.size()));
    while (len == buf.size() && buf.size() < 32768) {
        buf.resize(buf.size() * 2);
        len = GetModuleFileNameW(hMod, buf.data(), static_cast<DWORD>(buf.size()));
    }
    if (len == 0) return {};
    buf.resize(len);
    return get_parent_dir_w(buf);
}

std::wstring resolve_playsound_exe_path(
    const std::wstring& configured_path,
    const std::wstring& module_dir) {

    std::wstring custom = expand_and_trim_path(configured_path);
    if (!custom.empty()) {
        if (file_exists_w(custom)) {
            return get_full_path_w(custom);
        }
        return {};
    }

    if (!module_dir.empty()) {
        std::wstring same_dir = join_path_w(module_dir, L"playsound.exe");
        if (file_exists_w(same_dir)) {
            return get_full_path_w(same_dir);
        }
        std::wstring parent_dir = get_parent_dir_w(module_dir);
        if (!parent_dir.empty()) {
            std::wstring up_one = join_path_w(parent_dir, L"playsound.exe");
            if (file_exists_w(up_one)) {
                return get_full_path_w(up_one);
            }
        }
    }
    return {};
}

static std::wstring find_ffmpeg_recursive(const std::wstring& root_dir, int max_depth) {
    if (max_depth < 0 || !dir_exists_w(root_dir)) return {};

    std::wstring direct = join_path_w(root_dir, L"ffmpeg.exe");
    if (file_exists_w(direct)) return get_full_path_w(direct);

    std::wstring bin_direct = join_path_w(join_path_w(root_dir, L"bin"), L"ffmpeg.exe");
    if (file_exists_w(bin_direct)) return get_full_path_w(bin_direct);

    if (max_depth == 0) return {};

    std::wstring pattern = join_path_w(root_dir, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return {};

    std::wstring found;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            found = find_ffmpeg_recursive(join_path_w(root_dir, fd.cFileName), max_depth - 1);
            if (!found.empty()) break;
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    return found;
}

std::wstring resolve_ffmpeg_exe_path(
    const std::wstring& configured_path,
    const std::wstring& module_dir,
    const std::wstring& profile_dir) {

    // 1. User-configured path
    std::wstring custom = expand_and_trim_path(configured_path);
    if (!custom.empty() && file_exists_w(custom)) {
        return get_full_path_w(custom);
    }

    // 2. Component directory / tools subfolder
    if (!module_dir.empty()) {
        std::wstring mod_tools = find_ffmpeg_recursive(join_path_w(module_dir, L"tools"), 2);
        if (!mod_tools.empty()) return mod_tools;

        std::wstring mod_direct = join_path_w(module_dir, L"ffmpeg.exe");
        if (file_exists_w(mod_direct)) return get_full_path_w(mod_direct);

        std::wstring parent_dir = get_parent_dir_w(module_dir);
        if (!parent_dir.empty()) {
            std::wstring parent_tools = find_ffmpeg_recursive(join_path_w(parent_dir, L"tools"), 2);
            if (!parent_tools.empty()) return parent_tools;
        }
    }

    // 3. foobar2000 profile folder / fb2k-playsound\tools (and legacy fb2k-snd\tools fallback)
    if (!profile_dir.empty()) {
        std::wstring prof_tools = find_ffmpeg_recursive(
            join_path_w(join_path_w(profile_dir, L"fb2k-playsound"), L"tools"), 3);
        if (!prof_tools.empty()) return prof_tools;
        std::wstring legacy_tools = find_ffmpeg_recursive(
            join_path_w(join_path_w(profile_dir, L"fb2k-snd"), L"tools"), 3);
        if (!legacy_tools.empty()) return legacy_tools;
    }

    // 4. Environment PATH (SearchPathW)
    {
        std::wstring buf(1024, L'\0');
        DWORD len = SearchPathW(nullptr, L"ffmpeg.exe", nullptr, static_cast<DWORD>(buf.size()), buf.data(), nullptr);
        if (len > buf.size()) {
            buf.resize(len + 1);
            len = SearchPathW(nullptr, L"ffmpeg.exe", nullptr, static_cast<DWORD>(buf.size()), buf.data(), nullptr);
        }
        if (len > 0 && len < buf.size()) {
            buf.resize(len);
            if (file_exists_w(buf)) return get_full_path_w(buf);
        }
    }

    // 5. WinGet Links & WinGet Packages
    std::wstring local_app_data = expand_and_trim_path(L"%LOCALAPPDATA%");
    if (!local_app_data.empty() && local_app_data.find(L'%') == std::wstring::npos) {
        std::wstring winget_link = join_path_w(local_app_data, L"Microsoft\\WinGet\\Links\\ffmpeg.exe");
        if (file_exists_w(winget_link)) return get_full_path_w(winget_link);

        std::wstring winget_pkgs = join_path_w(local_app_data, L"Microsoft\\WinGet\\Packages");
        if (dir_exists_w(winget_pkgs)) {
            WIN32_FIND_DATAW fd{};
            std::wstring pat = join_path_w(winget_pkgs, L"*FFmpeg*");
            HANDLE hFind = FindFirstFileW(pat.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                        std::wstring hit = find_ffmpeg_recursive(join_path_w(winget_pkgs, fd.cFileName), 3);
                        if (!hit.empty()) {
                            FindClose(hFind);
                            return hit;
                        }
                    }
                } while (FindNextFileW(hFind, &fd));
                FindClose(hFind);
            }
        }
    }

    // 6. Common package manager shims (Scoop / Chocolatey)
    std::wstring scoop_shim = expand_and_trim_path(L"%USERPROFILE%\\scoop\\shims\\ffmpeg.exe");
    if (file_exists_w(scoop_shim)) return get_full_path_w(scoop_shim);

    std::wstring choco_bin = expand_and_trim_path(L"%ProgramData%\\chocolatey\\bin\\ffmpeg.exe");
    if (file_exists_w(choco_bin)) return get_full_path_w(choco_bin);

    return {};
}

static bool run_hidden_command_wait(const std::wstring& cmdline, DWORD timeout_ms, DWORD* out_exit_code) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;
    if (!CreateProcessW(
            nullptr,
            mutable_cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        return false;
    }

    CloseHandle(pi.hThread);
    DWORD wait_res = WaitForSingleObject(pi.hProcess, timeout_ms);
    if (wait_res != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hProcess);
        return false;
    }

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    if (out_exit_code) *out_exit_code = code;
    return true;
}

bool install_ffmpeg_interactive(
    HWND parent_wnd,
    const std::wstring& tools_dir,
    std::wstring& out_ffmpeg_path,
    std::wstring& out_status_msg) {

    const wchar_t* prompt =
        L"ffmpeg.exe was not found in the configured path or system PATH.\n\n"
        L"Would you like to automatically download and install FFmpeg now?\n"
        L"(Tries WinGet first, or downloads official release ZIP into the plugin tools folder.)";

    if (MessageBoxW(parent_wnd, prompt, L"fb2k-playsound: Install FFmpeg", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        out_status_msg = L"FFmpeg installation cancelled by user.";
        return false;
    }

    HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));

    // Attempt 1: winget if available on system
    std::wstring winget_buf(512, L'\0');
    DWORD wg_len = SearchPathW(nullptr, L"winget.exe", nullptr, static_cast<DWORD>(winget_buf.size()), winget_buf.data(), nullptr);
    if (wg_len > 0 && wg_len < winget_buf.size()) {
        winget_buf.resize(wg_len);
        std::wstring cmd = L"\"" + winget_buf +
            L"\" install --id Gyan.FFmpeg -e --accept-source-agreements --accept-package-agreements --silent";
        DWORD code = 1;
        if (run_hidden_command_wait(cmd, 180000, &code) && code == 0) {
            std::wstring detected = resolve_ffmpeg_exe_path(L"", get_this_module_dir_w(), get_parent_dir_w(tools_dir));
            if (!detected.empty()) {
                SetCursor(old_cursor);
                out_ffmpeg_path = detected;
                out_status_msg = L"Installed FFmpeg via WinGet: " + detected;
                return true;
            }
        }
    }

    // Attempt 2: Download official release essentials ZIP into tools_dir and extract with Windows tar.exe
    if (!tools_dir.empty()) {
        SHCreateDirectoryExW(nullptr, tools_dir.c_str(), nullptr);
        std::wstring zip_path = join_path_w(tools_dir, L"ffmpeg-release-essentials.zip");
        const wchar_t* url = L"https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip";

        HRESULT hr = URLDownloadToFileW(nullptr, url, zip_path.c_str(), 0, nullptr);
        if (SUCCEEDED(hr) && file_exists_w(zip_path)) {
            std::wstring tar_exe = expand_and_trim_path(L"%SystemRoot%\\System32\\tar.exe");
            if (file_exists_w(tar_exe)) {
                std::wstring extract_cmd = L"\"" + tar_exe + L"\" -xf \"" + zip_path + L"\" -C \"" + tools_dir + L"\"";
                DWORD code = 1;
                run_hidden_command_wait(extract_cmd, 120000, &code);
            }
            DeleteFileW(zip_path.c_str());

            std::wstring found = find_ffmpeg_recursive(tools_dir, 3);
            if (!found.empty()) {
                SetCursor(old_cursor);
                out_ffmpeg_path = found;
                out_status_msg = L"Downloaded FFmpeg into tools folder: " + found;
                return true;
            }
        } else {
            DeleteFileW(zip_path.c_str());
        }
    }

    SetCursor(old_cursor);
    out_status_msg = L"Automatic FFmpeg download failed. Please install FFmpeg manually or browse to ffmpeg.exe.";
    return false;
}

uint32_t parse_affinity_mask(const char* text, bool* out_used_fallback) {
    if (out_used_fallback) *out_used_fallback = false;
    if (!text) {
        if (out_used_fallback) *out_used_fallback = true;
        return kDefaultAffinityMask;
    }

    while (*text && std::isspace(static_cast<unsigned char>(*text))) ++text;
    if (*text == '\0' || *text == '-' || *text == '+') {
        if (out_used_fallback) *out_used_fallback = true;
        return kDefaultAffinityMask;
    }

    errno = 0;
    char* end_ptr = nullptr;
    unsigned long long val = std::strtoull(text, &end_ptr, 0);
    if (end_ptr == text || errno == ERANGE) {
        if (out_used_fallback) *out_used_fallback = true;
        return kDefaultAffinityMask;
    }
    while (*end_ptr && std::isspace(static_cast<unsigned char>(*end_ptr))) ++end_ptr;
    if (*end_ptr != '\0' || val == 0ULL || val > 0xFFFFFFFFULL) {
        if (out_used_fallback) *out_used_fallback = true;
        return kDefaultAffinityMask;
    }

    return static_cast<uint32_t>(val);
}

std::wstring format_affinity_summary(const char* raw_text) {
    bool fallback = false;
    uint32_t mask = parse_affinity_mask(raw_text, &fallback);

    std::wstring cores;
    int count = 0;
    for (int bit = 0; bit < 32; ++bit) {
        if ((mask & (1u << bit)) != 0) {
            if (!cores.empty()) cores += L", ";
            if (count < 4) {
                cores += L"#" + std::to_wstring(bit);
            }
            ++count;
        }
    }
    if (count > 4) {
        cores += L"... (" + std::to_wstring(count) + L" cores)";
    }

    wchar_t hex_buf[32]{};
    swprintf_s(hex_buf, L"0x%X", mask);

    std::wstring summary = L"CPU " + cores + L" (" + hex_buf + L")";
    if (fallback) {
        summary += L" [fallback]";
    }
    return summary;
}

std::wstring format_affinity_arg_for_playsound(const char* raw_text) {
    uint32_t mask = parse_affinity_mask(raw_text, nullptr);
    wchar_t buf[32]{};
    swprintf_s(buf, L"0x%X", mask);
    return buf;
}

bool read_sound_alias_registry(std::wstring& out_wav_path, const wchar_t* reg_subkey) {
    out_wav_path.clear();
    const wchar_t* subkey = (reg_subkey && *reg_subkey) ? reg_subkey : kDefaultSoundAliasRegSubkey;

    HKEY hKey = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_QUERY_VALUE, &hKey);
    if (rc != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD cb_data = 0;
    rc = RegQueryValueExW(hKey, nullptr, nullptr, &type, nullptr, &cb_data);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb_data < sizeof(wchar_t)) {
        RegCloseKey(hKey);
        return false;
    }

    std::vector<wchar_t> buf((cb_data / sizeof(wchar_t)) + 2, L'\0');
    rc = RegQueryValueExW(hKey, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb_data);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS) {
        return false;
    }

    out_wav_path.assign(buf.data());
    return true;
}

bool sync_sound_alias_registry(
    const std::wstring& wav_full_path,
    bool* out_was_updated,
    std::wstring* out_error,
    const wchar_t* reg_subkey) {

    if (out_was_updated) *out_was_updated = false;
    if (out_error) out_error->clear();

    if (wav_full_path.empty()) {
        if (out_error) *out_error = L"Target WAV path is empty.";
        return false;
    }

    const wchar_t* subkey = (reg_subkey && *reg_subkey) ? reg_subkey : kDefaultSoundAliasRegSubkey;

    std::wstring existing;
    if (read_sound_alias_registry(existing, subkey) && existing == wav_full_path) {
        return true; // Already identical; avoid redundant registry write
    }

    HKEY hKey = nullptr;
    DWORD disp = 0;
    LONG rc = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        subkey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE,
        nullptr,
        &hKey,
        &disp);
    if (rc != ERROR_SUCCESS) {
        if (out_error) *out_error = L"RegCreateKeyExW failed (code " + std::to_wstring(rc) + L").";
        return false;
    }

    const DWORD cb_bytes = static_cast<DWORD>((wav_full_path.size() + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(
        hKey,
        nullptr,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(wav_full_path.c_str()),
        cb_bytes);
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS) {
        if (out_error) *out_error = L"RegSetValueExW failed (code " + std::to_wstring(rc) + L").";
        return false;
    }

    if (out_was_updated) *out_was_updated = true;
    return true;
}

#ifdef FB2K_PLUGIN_BUILD
std::wstring get_fb2k_profile_dir_w() {
    try {
        const char* raw = core_api::get_profile_path();
        if (raw && *raw) {
            pfc::string8 native;
            if (filesystem::g_get_native_path(raw, native)) {
                return get_full_path_w(utf8_to_wide(native.c_str()));
            }
            if (strncmp(raw, "file://", 7) == 0) {
                return get_full_path_w(utf8_to_wide(raw + 7));
            }
            return get_full_path_w(utf8_to_wide(raw));
        }
    } catch (...) {
    }
    return expand_and_trim_path(L"%TEMP%");
}

std::wstring get_effective_wav_dir_w(const char* override_utf8) {
    std::wstring raw = override_utf8 ? utf8_to_wide(override_utf8) : utf8_to_wide(cfg_wav_dir.get().c_str());
    std::wstring dir = expand_and_trim_path(raw);
    if (!dir.empty()) {
        return get_full_path_w(dir);
    }
    std::wstring prof = get_fb2k_profile_dir_w();
    return join_path_w(prof, L"fb2k-playsound");
}

std::wstring get_target_wav_path_w(const char* override_wav_dir_utf8) {
    return join_path_w(get_effective_wav_dir_w(override_wav_dir_utf8), L"image.wav");
}

std::wstring get_next_wav_path_w(const char* override_wav_dir_utf8) {
    return join_path_w(get_effective_wav_dir_w(override_wav_dir_utf8), L"image_next.wav");
}

std::wstring get_effective_playsound_exe_w(const char* override_utf8) {
    std::wstring raw = override_utf8 ? utf8_to_wide(override_utf8) : utf8_to_wide(cfg_playsound_path.get().c_str());
    return resolve_playsound_exe_path(raw, get_this_module_dir_w());
}

std::wstring get_effective_ffmpeg_exe_w(const char* override_utf8) {
    std::wstring raw = override_utf8 ? utf8_to_wide(override_utf8) : utf8_to_wide(cfg_ffmpeg_path.get().c_str());
    return resolve_ffmpeg_exe_path(raw, get_this_module_dir_w(), get_fb2k_profile_dir_w());
}

std::wstring get_effective_youtube_dir_w(const char* override_utf8) {
    std::wstring raw = override_utf8 ? utf8_to_wide(override_utf8) : utf8_to_wide(cfg_youtube_dir.get().c_str());
    std::wstring dir = expand_and_trim_path(raw);
    if (dir.empty()) {
        dir = join_path_w(join_path_w(get_fb2k_profile_dir_w(), L"fb2k-playsound"), L"youtube_cache");
    } else {
        dir = get_full_path_w(dir);
    }
    return dir;
}

std::wstring get_ytdlp_exe_path_w() {
    return join_path_w(join_path_w(join_path_w(get_fb2k_profile_dir_w(), L"fb2k-playsound"), L"tools"), L"yt-dlp.exe");
}

uint32_t get_effective_flying_overlap_ms() {
    uint32_t v = static_cast<uint32_t>(cfg_flying_overlap_ms.get_value());
    return (v > 1000u) ? 1000u : v;
}

RenderMode get_effective_render_mode() {
    int64_t v = cfg_render_mode.get_value();
    if (v == static_cast<int64_t>(RenderMode::Fb2kDsp)) {
        return RenderMode::Fb2kDsp;
    }
    return RenderMode::FfmpegDirect;
}
#endif

} // namespace fb2k_playsound
