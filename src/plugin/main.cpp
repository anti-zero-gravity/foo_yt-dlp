#include "stdafx.h"
#include "config.h"
#include "wav_renderer.h"
#include "youtube_manager.h"

DECLARE_COMPONENT_VERSION(
    "YT-DLP Audio Bridge",
    "0.2.0",
    "YT-DLP Audio Bridge (foo_yt-dlp.dll)\n"
    "Direct yt-dlp YouTube integration, FFmpeg media audio decoder, and 24-bit PCM WAV (pcm_s24le) + playsound.exe output bridge for foobar2000 v2.0+.");

VALIDATE_COMPONENT_FILENAME("foo_yt-dlp.dll");

FOOBAR2000_IMPLEMENT_CFG_VAR_DOWNGRADE;

namespace fb2k_playsound {

void shutdown_active_output_on_quit();

namespace {

class fb2k_playsound_initquit : public initquit {
public:
    void on_init() override {
        refresh_cached_dsp_config_main_thread();

        // If user already configured a custom WAV directory, keep the sound alias registry synced at startup
        if (!cfg_wav_dir.get().is_empty()) {
            std::wstring target_wav = get_target_wav_path_w();
            sync_sound_alias_registry(target_wav, nullptr, nullptr);
        }

        YoutubeManager::instance().on_init_main_thread();
    }

    void on_quit() override {
        YoutubeManager::instance().shutdown();
        shutdown_active_output_on_quit();
    }
};

FB2K_SERVICE_FACTORY(fb2k_playsound_initquit);

} // namespace
} // namespace fb2k_playsound
