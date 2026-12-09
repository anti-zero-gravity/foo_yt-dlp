#include "stdafx.h"
#include "config.h"
#include "resource.h"

#include <helpers/atl-misc.h>
#include <helpers/DarkMode.h>

namespace fb2k_playsound {
namespace {

class CFb2kPlaysoundPreferences
    : public CDialogImpl<CFb2kPlaysoundPreferences>
    , public preferences_page_instance {
public:
    explicit CFb2kPlaysoundPreferences(preferences_page_callback::ptr callback)
        : m_callback(callback) {}

    enum { IDD = IDD_PREFS_FB2K_PLAYSOUND };

    t_uint32 get_state() override {
        t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
        if (HasChanged()) state |= preferences_state::changed;
        return state;
    }

    void apply() override {
        std::string wav_dir = GetItemUtf8(IDC_EDIT_WAV_DIR);
        std::string ps_path = GetItemUtf8(IDC_EDIT_PLAYSOUND_PATH);
        std::string ff_path = GetItemUtf8(IDC_EDIT_FFMPEG_PATH);
        std::string mask_str = GetItemUtf8(IDC_EDIT_AFFINITY_MASK);
        std::string yt_dir = GetItemUtf8(IDC_EDIT_YT_DIR);
        std::string browser_path = GetItemUtf8(IDC_EDIT_BROWSER_PATH);
        std::string flying_str = GetItemUtf8(IDC_EDIT_FLYING_MS);
        std::string delay_str = GetItemUtf8(IDC_EDIT_SEEKBAR_DELAY_MS);

        if (expand_and_trim_path(utf8_to_wide(mask_str)).empty()) {
            mask_str = "0";
            SetItemUtf8(IDC_EDIT_AFFINITY_MASK, mask_str);
        }

        uint32_t flying_ms = ParseFlyingOverlapMs(flying_str);
        SetItemUtf8(IDC_EDIT_FLYING_MS, std::to_string(flying_ms));
        uint32_t delay_ms = ParseSeekbarDelayMs(delay_str);
        if (!delay_str.empty()) SetItemUtf8(IDC_EDIT_SEEKBAR_DELAY_MS, std::to_string(delay_ms));

        int sel = static_cast<int>(SendDlgItemMessageW(IDC_CMB_RENDER_MODE, CB_GETCURSEL, 0, 0));
        if (sel < 0) sel = 0;

        cfg_wav_dir = wav_dir.c_str();
        cfg_playsound_path = ps_path.c_str();
        cfg_ffmpeg_path = ff_path.c_str();
        cfg_affinity_mask = mask_str.c_str();
        cfg_render_mode = static_cast<t_uint32>(sel);
        cfg_youtube_dir = yt_dir.c_str();
        cfg_browser_path = browser_path.c_str();
        cfg_flying_overlap_ms = flying_ms;
        cfg_seekbar_delay_ms = delay_ms;

        std::wstring eff_dir = get_effective_wav_dir_w();
        if (!eff_dir.empty()) {
            SHCreateDirectoryExW(nullptr, eff_dir.c_str(), nullptr);
        }
        std::wstring eff_yt_dir = get_effective_youtube_dir_w();
        if (!eff_yt_dir.empty()) {
            SHCreateDirectoryExW(nullptr, eff_yt_dir.c_str(), nullptr);
        }

        std::wstring target_wav = get_target_wav_path_w();
        std::wstring reg_err;
        if (!sync_sound_alias_registry(target_wav, nullptr, &reg_err)) {
            FB2K_console_formatter() << "foo_yt-dlp: Failed to update sound alias registry: "
                                     << wide_to_utf8(reg_err).c_str();
        }

        UpdatePreviewLabels();
        OnChanged();
    }

    void reset() override {
        m_loading = true;
        SetItemUtf8(IDC_EDIT_WAV_DIR, "");
        SetItemUtf8(IDC_EDIT_PLAYSOUND_PATH, "");
        SetItemUtf8(IDC_EDIT_FFMPEG_PATH, "");
        SetItemUtf8(IDC_EDIT_AFFINITY_MASK, "0");
        SetItemUtf8(IDC_EDIT_YT_DIR, "");
        SetItemUtf8(IDC_EDIT_BROWSER_PATH, "");
        SetItemUtf8(IDC_EDIT_FLYING_MS, "210");
        SetItemUtf8(IDC_EDIT_SEEKBAR_DELAY_MS, "");
        SendDlgItemMessageW(IDC_CMB_RENDER_MODE, CB_SETCURSEL, 0, 0);
        m_loading = false;

        UpdatePreviewLabels();
        OnChanged();
    }

    BEGIN_MSG_MAP_EX(CFb2kPlaysoundPreferences)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_HANDLER_EX(IDC_EDIT_WAV_DIR, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_PLAYSOUND_PATH, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_FFMPEG_PATH, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_AFFINITY_MASK, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_YT_DIR, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_BROWSER_PATH, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_FLYING_MS, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_EDIT_SEEKBAR_DELAY_MS, EN_CHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_CMB_RENDER_MODE, CBN_SELCHANGE, OnAnyEditChange)
        COMMAND_HANDLER_EX(IDC_BTN_BROWSE_WAV_DIR, BN_CLICKED, OnBrowseWavDir)
        COMMAND_HANDLER_EX(IDC_BTN_BROWSE_PLAYSOUND, BN_CLICKED, OnBrowsePlaysound)
        COMMAND_HANDLER_EX(IDC_BTN_BROWSE_FFMPEG, BN_CLICKED, OnBrowseFfmpeg)
        COMMAND_HANDLER_EX(IDC_BTN_DETECT_FFMPEG, BN_CLICKED, OnDetectOrInstallFfmpeg)
        COMMAND_HANDLER_EX(IDC_BTN_SYNC_REGISTRY, BN_CLICKED, OnSyncRegistryNow)
        COMMAND_HANDLER_EX(IDC_BTN_BROWSE_YT_DIR, BN_CLICKED, OnBrowseYoutubeDir)
        COMMAND_HANDLER_EX(IDC_BTN_BROWSE_BROWSER, BN_CLICKED, OnBrowseBrowser)
    END_MSG_MAP()

private:
    BOOL OnInitDialog(CWindow, LPARAM) {
        m_dark.AddDialogWithControls(*this);

        m_loading = true;
        SendDlgItemMessageW(
            IDC_CMB_RENDER_MODE,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(L"FFmpeg Direct (pcm_s24le, auto-fallback to fb2k)"));
        SendDlgItemMessageW(
            IDC_CMB_RENDER_MODE,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(L"foobar2000 Decoder + Active DSP Chain (EQ etc.)"));

        SetItemUtf8(IDC_EDIT_WAV_DIR, cfg_wav_dir.get().c_str());
        SetItemUtf8(IDC_EDIT_PLAYSOUND_PATH, cfg_playsound_path.get().c_str());
        SetItemUtf8(IDC_EDIT_FFMPEG_PATH, cfg_ffmpeg_path.get().c_str());
        SetItemUtf8(IDC_EDIT_AFFINITY_MASK, cfg_affinity_mask.get().c_str());
        SetItemUtf8(IDC_EDIT_YT_DIR, cfg_youtube_dir.get().c_str());
        SetItemUtf8(IDC_EDIT_BROWSER_PATH, cfg_browser_path.get().c_str());
        SetItemUtf8(IDC_EDIT_FLYING_MS, std::to_string(get_effective_flying_overlap_ms()));
        uint32_t cur_delay = get_effective_seekbar_delay_ms();
        SetItemUtf8(IDC_EDIT_SEEKBAR_DELAY_MS, (cur_delay > 0u) ? std::to_string(cur_delay) : "");
        SendDlgItemMessageW(IDC_EDIT_YT_DIR, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"YouTube WebM cache directory (blank = default)"));
        SendDlgItemMessageW(IDC_EDIT_BROWSER_PATH, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"blank = default browser"));

        int mode_idx = (get_effective_render_mode() == RenderMode::Fb2kDsp) ? 1 : 0;
        SendDlgItemMessageW(IDC_CMB_RENDER_MODE, CB_SETCURSEL, mode_idx, 0);
        m_loading = false;

        UpdatePreviewLabels();
        return FALSE;
    }

    void OnAnyEditChange(UINT, int, CWindow) {
        if (m_loading) return;
        UpdatePreviewLabels();
        OnChanged();
    }

    void OnBrowseWavDir(UINT, int, CWindow) {
        if (!modal_dialog_scope::can_create()) return;
        pfc::string8 current(GetItemUtf8(IDC_EDIT_WAV_DIR).c_str());
        if (current.is_empty()) {
            current = wide_to_utf8(get_effective_wav_dir_w()).c_str();
        }
        if (uBrowseForFolder(*this, "Select WAV Output Directory (for image.wav)", current)) {
            SetItemUtf8(IDC_EDIT_WAV_DIR, current.c_str());
        }
    }

    void OnBrowsePlaysound(UINT, int, CWindow) {
        if (!modal_dialog_scope::can_create()) return;
        pfc::string8 filename(GetItemUtf8(IDC_EDIT_PLAYSOUND_PATH).c_str());
        pfc::string8 init_dir(wide_to_utf8(get_this_module_dir_w()).c_str());
        if (uGetOpenFileName(
                *this,
                "playsound.exe|playsound.exe|Executable files (*.exe)|*.exe|All files (*.*)|*.*",
                0,
                "exe",
                "Select 32-bit playsound.exe",
                init_dir,
                filename,
                FALSE)) {
            SetItemUtf8(IDC_EDIT_PLAYSOUND_PATH, filename.c_str());
        }
    }

    void OnBrowseFfmpeg(UINT, int, CWindow) {
        if (!modal_dialog_scope::can_create()) return;
        pfc::string8 filename(GetItemUtf8(IDC_EDIT_FFMPEG_PATH).c_str());
        if (uGetOpenFileName(
                *this,
                "ffmpeg.exe|ffmpeg.exe|Executable files (*.exe)|*.exe|All files (*.*)|*.*",
                0,
                "exe",
                "Select ffmpeg.exe",
                nullptr,
                filename,
                FALSE)) {
            SetItemUtf8(IDC_EDIT_FFMPEG_PATH, filename.c_str());
        }
    }

    void OnDetectOrInstallFfmpeg(UINT, int, CWindow) {
        std::wstring detected = resolve_ffmpeg_exe_path(
            L"",
            get_this_module_dir_w(),
            get_fb2k_profile_dir_w());

        if (!detected.empty()) {
            SetItemUtf8(IDC_EDIT_FFMPEG_PATH, wide_to_utf8(detected));
            std::wstring msg = L"Detected ffmpeg.exe:\n" + detected;
            show_centered_messagebox(*this, msg.c_str(), L"yt-dlp Audio Bridge: FFmpeg Auto-Detected", MB_OK | MB_ICONINFORMATION);
            return;
        }

        std::wstring tools_dir = join_path_w(join_path_w(get_fb2k_profile_dir_w(), L"foo_yt-dlp"), L"tools");
        std::wstring installed_path;
        std::wstring status_msg;
        if (install_ffmpeg_interactive(*this, tools_dir, installed_path, status_msg)) {
            SetItemUtf8(IDC_EDIT_FFMPEG_PATH, wide_to_utf8(installed_path));
            show_centered_messagebox(*this, status_msg.c_str(), L"yt-dlp Audio Bridge: FFmpeg Ready", MB_OK | MB_ICONINFORMATION);
        } else if (!status_msg.empty()) {
            show_centered_messagebox(*this, status_msg.c_str(), L"yt-dlp Audio Bridge: FFmpeg Setup", MB_OK | MB_ICONWARNING);
        }
        UpdatePreviewLabels();
    }

    void OnBrowseYoutubeDir(UINT, int, CWindow) {
        std::wstring initial = get_effective_youtube_dir_w(GetItemUtf8(IDC_EDIT_YT_DIR).c_str());
        pfc::string8 out_dir;
        if (uBrowseForFolder(*this, "Select YouTube Cache Directory", out_dir)) {
            SetItemUtf8(IDC_EDIT_YT_DIR, out_dir.c_str());
        } else {
            (void)initial;
        }
    }

    void OnBrowseBrowser(UINT, int, CWindow) {
        if (!modal_dialog_scope::can_create()) return;
        pfc::string8 filename(GetItemUtf8(IDC_EDIT_BROWSER_PATH).c_str());
        if (uGetOpenFileName(
                *this,
                "Executable files (*.exe)|*.exe|All files (*.*)|*.*",
                0,
                "exe",
                "Select Web Browser Executable",
                nullptr,
                filename,
                FALSE)) {
            SetItemUtf8(IDC_EDIT_BROWSER_PATH, filename.c_str());
        }
    }

    void OnSyncRegistryNow(UINT, int, CWindow) {
        std::string cur_dir_utf8 = GetItemUtf8(IDC_EDIT_WAV_DIR);
        std::wstring target_wav = get_target_wav_path_w(cur_dir_utf8.c_str());
        std::wstring eff_dir = get_effective_wav_dir_w(cur_dir_utf8.c_str());
        if (!eff_dir.empty()) {
            SHCreateDirectoryExW(nullptr, eff_dir.c_str(), nullptr);
        }

        bool updated = false;
        std::wstring err;
        if (sync_sound_alias_registry(target_wav, &updated, &err)) {
            UpdatePreviewLabels();
            std::wstring msg = (updated ? L"Registry updated to:\n" : L"Registry already matches:\n") + target_wav;
            show_centered_messagebox(*this, msg.c_str(), L"yt-dlp Audio Bridge: Registry Sync", MB_OK | MB_ICONINFORMATION);
        } else {
            show_centered_messagebox(*this, err.c_str(), L"yt-dlp Audio Bridge: Registry Sync Failed", MB_OK | MB_ICONERROR);
        }
    }

    void UpdatePreviewLabels() {
        std::string wav_dir_u8 = GetItemUtf8(IDC_EDIT_WAV_DIR);
        std::string ps_u8 = GetItemUtf8(IDC_EDIT_PLAYSOUND_PATH);
        std::string ff_u8 = GetItemUtf8(IDC_EDIT_FFMPEG_PATH);
        std::string mask_u8 = GetItemUtf8(IDC_EDIT_AFFINITY_MASK);

        std::wstring target_wav = get_target_wav_path_w(wav_dir_u8.c_str());
        std::wstring wav_lbl = L"Target WAV: " + target_wav;
        SetDlgItemTextW(IDC_LBL_EFFECTIVE_WAV, wav_lbl.c_str());

        std::wstring resolved_ps = get_effective_playsound_exe_w(ps_u8.c_str());
        if (!resolved_ps.empty()) {
            std::wstring ps_lbl = L"Resolved: " + resolved_ps;
            SetDlgItemTextW(IDC_LBL_PLAYSOUND_STATUS, ps_lbl.c_str());
        } else {
            SetDlgItemTextW(IDC_LBL_PLAYSOUND_STATUS, L"Resolved: [NOT FOUND - check path or component bundle]");
        }

        std::wstring custom_ff = expand_and_trim_path(utf8_to_wide(ff_u8));
        std::wstring resolved_ff = get_effective_ffmpeg_exe_w(ff_u8.c_str());
        if (!resolved_ff.empty()) {
            std::wstring ff_lbl = L"Resolved: " + resolved_ff;
            if (!custom_ff.empty() && !file_exists_w(custom_ff)) {
                ff_lbl += L" (fallback)";
            }
            SetDlgItemTextW(IDC_LBL_FFMPEG_STATUS, ff_lbl.c_str());
        } else {
            SetDlgItemTextW(IDC_LBL_FFMPEG_STATUS, L"Resolved: [NOT FOUND - click Auto / Install or Browse]");
        }

        std::wstring aff_summary = format_affinity_summary(mask_u8.c_str());
        SetDlgItemTextW(IDC_LBL_AFFINITY_INFO, aff_summary.c_str());

        std::wstring reg_val;
        if (read_sound_alias_registry(reg_val)) {
            SetDlgItemTextW(IDC_EDIT_REG_STATUS, reg_val.c_str());
        } else {
            SetDlgItemTextW(IDC_EDIT_REG_STATUS, L"[Unset]");
        }

        std::string yt_u8 = GetItemUtf8(IDC_EDIT_YT_DIR);
        std::wstring yt_lbl = L"Cache Dir: " + get_effective_youtube_dir_w(yt_u8.c_str());
        SetDlgItemTextW(IDC_LBL_YT_DIR_STATUS, yt_lbl.c_str());
    }

    static uint32_t ParseFlyingOverlapMs(const std::string& raw) {
        std::string trimmed;
        for (char c : raw) {
            if (c >= '0' && c <= '9') trimmed.push_back(c);
        }
        if (trimmed.empty()) return kDefaultFlyingOverlapMs;
        try {
            unsigned long v = std::stoul(trimmed);
            return (v > 1000ul) ? 1000u : static_cast<uint32_t>(v);
        } catch (...) {
            return kDefaultFlyingOverlapMs;
        }
    }

    static uint32_t ParseSeekbarDelayMs(const std::string& raw) {
        std::string trimmed;
        for (char c : raw) {
            if (c >= '0' && c <= '9') trimmed.push_back(c);
        }
        if (trimmed.empty()) return 0u;
        try {
            unsigned long v = std::stoul(trimmed);
            return (v > 999ul) ? 999u : static_cast<uint32_t>(v);
        } catch (...) {
            return 0u;
        }
    }

    std::string GetItemUtf8(int id) const {
        HWND hCtrl = GetDlgItem(id);
        if (!hCtrl) return {};
        int len = ::GetWindowTextLengthW(hCtrl);
        if (len <= 0) return {};
        std::wstring wbuf(static_cast<size_t>(len), L'\0');
        ::GetWindowTextW(hCtrl, wbuf.data(), len + 1);
        return wide_to_utf8(wbuf);
    }

    void SetItemUtf8(int id, const std::string& s) {
        std::wstring ws = utf8_to_wide(s);
        SetDlgItemTextW(id, ws.c_str());
    }

    bool HasChanged() const {
        int sel = static_cast<int>(::SendMessageW(GetDlgItem(IDC_CMB_RENDER_MODE), CB_GETCURSEL, 0, 0));
        if (sel < 0) sel = 0;

        return GetItemUtf8(IDC_EDIT_WAV_DIR) != std::string(cfg_wav_dir.get().c_str()) ||
               GetItemUtf8(IDC_EDIT_PLAYSOUND_PATH) != std::string(cfg_playsound_path.get().c_str()) ||
               GetItemUtf8(IDC_EDIT_FFMPEG_PATH) != std::string(cfg_ffmpeg_path.get().c_str()) ||
               GetItemUtf8(IDC_EDIT_AFFINITY_MASK) != std::string(cfg_affinity_mask.get().c_str()) ||
               GetItemUtf8(IDC_EDIT_YT_DIR) != std::string(cfg_youtube_dir.get().c_str()) ||
               GetItemUtf8(IDC_EDIT_BROWSER_PATH) != std::string(cfg_browser_path.get().c_str()) ||
               ParseFlyingOverlapMs(GetItemUtf8(IDC_EDIT_FLYING_MS)) != get_effective_flying_overlap_ms() ||
               ParseSeekbarDelayMs(GetItemUtf8(IDC_EDIT_SEEKBAR_DELAY_MS)) != get_effective_seekbar_delay_ms() ||
               static_cast<t_uint32>(sel) != cfg_render_mode.get_value();
    }

    void OnChanged() {
        m_callback->on_state_changed();
    }

    const preferences_page_callback::ptr m_callback;
    fb2k::CDarkModeHooks m_dark;
    bool m_loading = false;
};

class preferences_page_fb2k_playsound : public preferences_page_impl<CFb2kPlaysoundPreferences> {
public:
    const char* get_name() override {
        return "yt-dlp Audio Bridge";
    }
    GUID get_guid() override {
        return guid_prefs_fb2k_playsound;
    }
    GUID get_parent_guid() override {
        return guid_tools;
    }
};

static preferences_page_factory_t<preferences_page_fb2k_playsound> g_prefs_fb2k_playsound_factory;

} // namespace
} // namespace fb2k_playsound
