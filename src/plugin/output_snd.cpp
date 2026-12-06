#include "stdafx.h"
#include "config.h"
#include "guids.h"
#include "playsound_runner.h"
#include "wav_renderer.h"

#include <SDK/output.h>
#include <SDK/play_callback.h>
#include <SDK/playback_control.h>

namespace fb2k_playsound {

namespace {

// Full-track virtual buffer ceiling: allows foobar2000 to decode the entire track upfront
// in one burst and sleep completely (0% decoder CPU / 0 disk I/O) while playsound.exe plays.
constexpr double kFullTrackBufferSec = (sizeof(void*) >= 8) ? 3600.0 : 1200.0; // 60 min (x64) / 20 min (x86)
constexpr DWORD  kHeartbeatTimerMs   = 250;    // Low-frequency 4 Hz fallback heartbeat (UI uses live QPC)
constexpr double kSeekWaitMaxSec     = 0.065;  // Max wait after flush() for main-thread on_playback_seek(t)
constexpr double kEosTailGraceSec    = 1.500;  // Max tail wait at track EOF for playsound.exe SND_SYNC natural exit

uint64_t qpc_now() {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return static_cast<uint64_t>(li.QuadPart);
}

double qpc_elapsed_sec(uint64_t start_ticks, uint64_t end_ticks) {
    if (end_ticks <= start_ticks) return 0.0;
    static const double s_inv_freq = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return (f.QuadPart > 0) ? (1.0 / static_cast<double>(f.QuadPart)) : 0.0;
    }();
    return static_cast<double>(end_ticks - start_ticks) * s_inv_freq;
}

class output_snd;

struct SharedPlaybackBridge {
    std::mutex mutex;
    output_snd* active_output = nullptr;
    metadb_handle_ptr last_cb_track;
    uint64_t cb_track_seq = 0;
    double last_seek_sec = 0.0;
    uint64_t seek_seq = 0;
};

SharedPlaybackBridge& bridge() {
    static SharedPlaybackBridge s_bridge;
    return s_bridge;
}

std::atomic<bool> g_prompted_ffmpeg_once{false};

void maybe_offer_ffmpeg_install_async() {
    bool expected = false;
    if (!g_prompted_ffmpeg_once.compare_exchange_strong(expected, true)) {
        return;
    }
    fb2k::inMainThread([]() {
        std::wstring already = get_effective_ffmpeg_exe_w();
        if (!already.empty()) return;

        std::wstring tools_dir = join_path_w(join_path_w(get_fb2k_profile_dir_w(), L"fb2k-snd"), L"tools");
        std::wstring installed;
        std::wstring msg;
        if (install_ffmpeg_interactive(core_api::get_main_window(), tools_dir, installed, msg)) {
            cfg_ffmpeg_path = wide_to_utf8(installed).c_str();
            FB2K_console_formatter() << "fb2k-snd: " << wide_to_utf8(msg).c_str();
        } else if (!msg.empty()) {
            FB2K_console_formatter() << "fb2k-snd: " << wide_to_utf8(msg).c_str();
        }
    });
}

class output_snd : public output_impl {
public:
    output_snd(const GUID& p_device, double p_buffer_length, bool p_dither, t_uint32 p_bitdepth) {
        (void)p_device;
        (void)p_dither;
        (void)p_bitdepth;

        (void)p_buffer_length;

        m_requested_buffer_sec = kFullTrackBufferSec;

        m_trigger_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (m_trigger_event) {
            CreateTimerQueueTimer(
                &m_timer_handle,
                nullptr,
                &output_snd::timer_tick_proc,
                m_trigger_event,
                kHeartbeatTimerMs,
                kHeartbeatTimerMs,
                WT_EXECUTEINTIMERTHREAD);
        }

        std::lock_guard<std::mutex> g(bridge().mutex);
        bridge().active_output = this;
        m_consumed_seek_seq = bridge().seek_seq;
        m_consumed_cb_track_seq = bridge().cb_track_seq;
        if (bridge().last_cb_track.is_valid()) {
            m_fallback_track = bridge().last_cb_track;
        }
    }

    ~output_snd() {
        {
            std::lock_guard<std::mutex> g(bridge().mutex);
            if (bridge().active_output == this) {
                bridge().active_output = nullptr;
            }
        }

        if (m_timer_handle) {
            DeleteTimerQueueTimer(nullptr, m_timer_handle, INVALID_HANDLE_VALUE);
            m_timer_handle = nullptr;
        }

        cancel_prepare_and_stop_audio();

        if (m_trigger_event) {
            CloseHandle(m_trigger_event);
            m_trigger_event = nullptr;
        }
    }

    static void g_enum_devices(output_device_enum_callback& p_callback) {
        p_callback.on_device(guid_device_fb2k_playsound, "fb2k-snd (playsound.exe)");
    }

    static GUID g_get_guid() {
        return guid_output_fb2k_playsound;
    }

    static const char* g_get_name() {
        return "fb2k-snd (playsound.exe)";
    }

    static bool g_advanced_settings_query() { return false; }
    static bool g_needs_bitdepth_config() { return false; }
    static bool g_needs_dither_config() { return false; }
    static bool g_needs_device_list_prefixes() { return false; }
    static bool g_supports_multiple_streams() { return false; }
    static bool g_is_high_latency() { return false; }

    pfc::eventHandle_t get_trigger_event() override {
        return m_trigger_event ? m_trigger_event : pfc::eventInvalid;
    }

    void hint_source(fb2k::objRef audioSource) override {
        m_saw_hint_source = true;
        metadb_handle_ptr track;
        if (!(track &= audioSource) || track.is_empty()) {
            return;
        }

        if (m_state == PlayState::Idle || m_awaiting_track_after_flush) {
            m_awaiting_track_after_flush = false;
            m_has_pending_track = false;
            m_pending_track.release();
            begin_prepare(track, 0.0, false);
            return;
        }

        // Right after seek (on_flush), foobar2000 rewinds its decoder from pre-opened next track
        // back to the seeked current track and calls hint_source(current_track) before writing samples.
        if (m_state == PlayState::WaitingSeekTime) {
            m_current_track = track;
            return;
        }
        if (total_written_samples() == 0 && m_current_track.is_valid() && track == m_current_track) {
            return;
        }

        // Gapless pre-open of next track after current track's samples have been written
        m_pending_track = track;
        m_has_pending_track = true;
        m_pending_since_qpc = 0;
    }

    // Non-blocking notifications from Main Thread play_callback (never blocks UI thread)
    void on_main_thread_new_track(const metadb_handle_ptr& track, uint64_t seq) {
        {
            std::lock_guard<std::mutex> g(m_async_mutex);
            m_fallback_track = track;
            m_latest_cb_track_seq = seq;
        }
        signal_trigger();
    }

    void on_main_thread_seek(double target_sec, uint64_t seq) {
        {
            std::lock_guard<std::mutex> g(m_async_mutex);
            m_pending_seek_sec = target_sec;
            m_latest_seek_seq = seq;
        }
        signal_trigger();
    }

protected:
    void open(audio_chunk::spec_t const& p_spec) override {
        m_spec = p_spec;
        const size_t cap = static_cast<size_t>(
            std::llrint(static_cast<double>(p_spec.sampleRate) * m_requested_buffer_sec));
        m_max_buffer_samples = (cap > 4096) ? cap : 4096;

        std::lock_guard<std::mutex> lk(m_clock_mutex);
        m_sample_rate = p_spec.sampleRate;
    }

    void on_update() override {
        const uint64_t now = qpc_now();

        // 1. Consume async main-thread seek / fallback new-track signals
        double seek_target = -1.0;
        bool has_new_seek = false;
        metadb_handle_ptr cb_track;
        bool has_cb_track = false;
        {
            std::lock_guard<std::mutex> g(m_async_mutex);
            if (m_latest_seek_seq != m_consumed_seek_seq) {
                m_consumed_seek_seq = m_latest_seek_seq;
                seek_target = m_pending_seek_sec;
                has_new_seek = true;
            }
            if (!m_saw_hint_source && m_latest_cb_track_seq != m_consumed_cb_track_seq) {
                m_consumed_cb_track_seq = m_latest_cb_track_seq;
                cb_track = m_fallback_track;
                has_cb_track = cb_track.is_valid();
            }
        }

        // Fallback track start for older hosts without output_v7::hint_source
        if (has_cb_track && !m_saw_hint_source) {
            if (m_state == PlayState::Idle || m_awaiting_track_after_flush) {
                m_awaiting_track_after_flush = false;
                begin_prepare(cb_track, 0.0, false);
            } else {
                m_pending_track = cb_track;
                m_has_pending_track = true;
                m_pending_since_qpc = 0;
            }
        }

        // 2. Apply seek target
        if (has_new_seek && m_current_track.is_valid()) {
            const double clamped_seek = (seek_target >= 0.0) ? seek_target : 0.0;
            m_active_offset_sec = clamped_seek;
            if (m_paused) {
                m_paused_pos_sec = clamped_seek;
                reset_clock_stream(false);
                m_state = PlayState::Paused;
            } else {
                begin_prepare(m_current_track, clamped_seek, false);
            }
            return;
        }

        // 3. Handle flush() when no seek callback arrived (e.g. live DSP chain edit)
        if (m_state == PlayState::WaitingSeekTime) {
            if (qpc_elapsed_sec(m_flush_qpc, now) >= kSeekWaitMaxSec) {
                if (m_current_track.is_valid() && !m_paused) {
                    begin_prepare(m_current_track, m_active_offset_sec, false);
                } else {
                    m_state = m_paused ? PlayState::Paused : PlayState::Idle;
                }
            }
            return;
        }

        // 4. Poll background WAV render + playsound.exe launch completion
        if (m_state == PlayState::Preparing) {
            const int prep_res = m_prep_result.load(std::memory_order_acquire);
            if (prep_res == 1) {
                join_prep_thread();
                const uint64_t launch_qpc = m_prep_launch_qpc.load(std::memory_order_acquire);
                const double rendered_dur = m_prep_rendered_dur.load(std::memory_order_acquire);
                m_rendered_duration_sec = rendered_dur;

                if (m_paused) {
                    m_runner.stop();
                    m_state = PlayState::Paused;
                } else {
                    start_clock_at(launch_qpc ? launch_qpc : now);
                    m_state = PlayState::Playing;
                }
            } else if (prep_res == -1) {
                join_prep_thread();
                m_rendered_duration_sec = 0.0;
                if (m_paused) {
                    m_state = PlayState::Paused;
                } else {
                    start_clock_at(now);
                    m_state = PlayState::Failed;
                }
            } else {
                return;
            }
        }

        // 5. Monitor active playback & sequential track transitions
        if ((m_state == PlayState::Playing || m_state == PlayState::Failed) && !m_paused) {
            const bool ps_running = (m_state == PlayState::Playing) ? m_runner.is_running() : false;
            const double seg_elapsed = current_segment_elapsed_sec(now);

            // Detect external termination (e.g. Task Manager kill) vs natural EOF exit of playsound.exe.
            // With full-track buffering, foobar2000 finishes feeding the whole track immediately at t~0.1s,
            // so distinguish natural completion via exit code 0 + non-immediate exit rather than m_eos_signaled.
            if (m_state == PlayState::Playing && !ps_running) {
                const DWORD exit_code = m_runner.last_exit_code();
                const double expected_dur = expected_segment_duration_sec();
                const bool immediate_snd_failure = (expected_dur > 1.5) && (seg_elapsed < 0.5);
                const bool natural_eof =
                    m_runner.finished_naturally() &&
                    (exit_code == 0) &&
                    !immediate_snd_failure;

                if (natural_eof) {
                    // Release any sub-second sample rounding remainder so track completes cleanly
                    std::lock_guard<std::mutex> lk(m_clock_mutex);
                    m_force_zero_latency = true;
                    m_hold_eos_tail = false;
                } else {
                    // External mid-track kill or immediate exit of playsound.exe -> stop foobar2000 cleanly
                    FB2K_console_formatter() << "fb2k-snd: playsound.exe exited early (code="
                                             << static_cast<uint32_t>(exit_code)
                                             << ", elapsed=" << seg_elapsed << "s); stopping playback.";
                    freeze_clock_at(now);
                    m_state = PlayState::Idle;
                    if (!m_requested_host_stop.exchange(true)) {
                        fb2k::inMainThread([]() {
                            playback_control::get()->stop();
                        });
                    }
                    return;
                }
            } else {
                std::lock_guard<std::mutex> lk(m_clock_mutex);
                m_hold_eos_tail = (m_eos_signaled && m_state == PlayState::Playing && ps_running);
            }

            // Transition to queued next track once current track's pre-buffered samples have finished playing
            if (m_has_pending_track && remaining_buffered_samples(now) == 0) {
                if (m_pending_since_qpc == 0) {
                    m_pending_since_qpc = now;
                }
                const bool grace_expired = qpc_elapsed_sec(m_pending_since_qpc, now) >= kEosTailGraceSec;
                if (!ps_running || grace_expired) {
                    metadb_handle_ptr next = m_pending_track;
                    m_pending_track.release();
                    m_has_pending_track = false;
                    m_pending_since_qpc = 0;
                    m_eos_signaled = false;
                    begin_prepare(next, 0.0, false);
                }
            }
        }
    }

    t_size can_write_samples() override {
        if (!m_spec.is_valid() || m_paused) return 0;
        if (m_has_pending_track) return 0;

        // Pre-buffer up to m_max_buffer_samples during Preparing, Playing, and Failed
        if (m_state != PlayState::Preparing &&
            m_state != PlayState::Playing &&
            m_state != PlayState::Failed) {
            return 0;
        }

        const size_t buffered = remaining_buffered_samples(qpc_now());
        if (buffered >= m_max_buffer_samples) return 0;
        return m_max_buffer_samples - buffered;
    }

    void write(const audio_chunk& p_data) override {
        const size_t n = p_data.get_sample_count();
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        m_written_samples += static_cast<uint64_t>(n);
    }

    // Queried directly at 60/144fps by UI / Waveform Seekbar: computes exact QPC-interpolated latency
    t_size get_latency_samples() override {
        const uint64_t now = qpc_now();
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        const uint64_t played = compute_played_samples_locked(now);
        const uint64_t remaining = (m_written_samples > played) ? (m_written_samples - played) : 0;
        if (remaining > 0) {
            return static_cast<t_size>(remaining);
        }
        if (m_hold_eos_tail && !m_force_zero_latency) {
            if (m_eos_drained_qpc == 0) {
                m_eos_drained_qpc = now;
            }
            if (qpc_elapsed_sec(m_eos_drained_qpc, now) < kEosTailGraceSec) {
                return 1;
            }
        }
        return 0;
    }

    void on_flush() override {
        // Seek within current track (or live DSP chain flush):
        // discard any pre-buffered next-track reservation so can_write_samples() accepts post-seek samples.
        const double cur_pos = current_track_pos_sec(qpc_now());
        cancel_prepare_and_stop_audio();
        reset_clock_stream(false);
        m_eos_signaled = false;
        m_has_pending_track = false;
        m_pending_track.release();
        m_pending_since_qpc = 0;
        m_active_offset_sec = cur_pos;
        m_flush_qpc = qpc_now();
        m_state = PlayState::WaitingSeekTime;
    }

    void on_flush_changing_track() override {
        // Manual track change (Play / Next / Prev / playlist double-click)
        cancel_prepare_and_stop_audio();
        reset_clock_stream(false);
        m_eos_signaled = false;
        m_has_pending_track = false;
        m_pending_track.release();
        m_active_offset_sec = 0.0;
        m_awaiting_track_after_flush = true;
        m_state = PlayState::Idle;
    }

    void on_force_play() override {
        m_eos_signaled = true;
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        m_eos_drained_qpc = 0;
        m_hold_eos_tail = (m_state == PlayState::Playing && m_clock_running);
    }

    void pause(bool p_state) override {
        if (p_state == m_paused) return;
        const uint64_t now = qpc_now();
        m_paused = p_state;

        if (m_paused) {
            m_paused_pos_sec = current_track_pos_sec(now);
            freeze_clock_at(now);
            cancel_prepare_and_stop_audio();
            m_state = PlayState::Paused;
        } else {
            if (m_current_track.is_valid()) {
                // Preserve m_written_samples & m_base_played_samples because foobar2000 does not flush on unpause
                begin_prepare(m_current_track, m_paused_pos_sec, true);
            } else {
                m_state = PlayState::Idle;
            }
        }
        signal_trigger();
    }

    void volume_set(double p_val) override {
        // Bit-exact playsound.exe (sndPlaySoundA) bypasses foobar2000 digital volume attenuation
        (void)p_val;
    }

    bool is_progressing() override {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        return m_clock_running;
    }

private:
    enum class PlayState {
        Idle,
        WaitingSeekTime,
        Preparing,
        Playing,
        Paused,
        Failed,
    };

    static VOID CALLBACK timer_tick_proc(PVOID lpParameter, BOOLEAN) {
        HANDLE hEv = static_cast<HANDLE>(lpParameter);
        if (hEv) SetEvent(hEv);
    }

    void signal_trigger() {
        if (m_trigger_event) {
            SetEvent(m_trigger_event);
        }
    }

    uint64_t compute_played_samples_locked(uint64_t now_qpc) const {
        if (m_force_zero_latency) {
            return m_written_samples;
        }
        uint64_t total = m_base_played_samples;
        if (m_clock_running && m_play_start_qpc != 0 && m_sample_rate > 0) {
            const double elapsed = qpc_elapsed_sec(m_play_start_qpc, now_qpc);
            if (elapsed > 0.0) {
                total += static_cast<uint64_t>(elapsed * static_cast<double>(m_sample_rate) + 0.5);
            }
        }
        return (total < m_written_samples) ? total : m_written_samples;
    }

    uint64_t total_written_samples() const {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        return m_written_samples;
    }

    size_t remaining_buffered_samples(uint64_t now_qpc) const {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        const uint64_t played = compute_played_samples_locked(now_qpc);
        return (m_written_samples > played) ? static_cast<size_t>(m_written_samples - played) : 0;
    }

    double current_segment_elapsed_sec(uint64_t now_qpc) const {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        if (!m_clock_running || m_play_start_qpc == 0) return 0.0;
        return qpc_elapsed_sec(m_play_start_qpc, now_qpc);
    }

    double expected_segment_duration_sec() const {
        double decoded_rem_sec = 0.0;
        {
            std::lock_guard<std::mutex> lk(m_clock_mutex);
            if (m_sample_rate > 0 && m_written_samples > m_base_played_samples) {
                decoded_rem_sec = static_cast<double>(m_written_samples - m_base_played_samples) /
                                  static_cast<double>(m_sample_rate);
            }
        }
        if (m_rendered_duration_sec > 0.0 && decoded_rem_sec > 0.0) {
            return (m_rendered_duration_sec < decoded_rem_sec) ? m_rendered_duration_sec : decoded_rem_sec;
        }
        return (m_rendered_duration_sec > 0.0) ? m_rendered_duration_sec : decoded_rem_sec;
    }

    double current_track_pos_sec(uint64_t now_qpc) const {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        double pos = m_active_offset_sec;
        if (m_clock_running && m_play_start_qpc != 0) {
            pos += qpc_elapsed_sec(m_play_start_qpc, now_qpc);
        }
        return pos;
    }

    void reset_clock_stream(bool preserve_paused_buffer) {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        if (!preserve_paused_buffer) {
            m_written_samples = 0;
            m_base_played_samples = 0;
        }
        m_play_start_qpc = 0;
        m_clock_running = false;
        m_force_zero_latency = false;
        m_hold_eos_tail = false;
        m_eos_drained_qpc = 0;
    }

    void start_clock_at(uint64_t start_qpc) {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        m_play_start_qpc = start_qpc;
        m_clock_running = true;
        m_force_zero_latency = false;
        m_eos_drained_qpc = 0;
        m_hold_eos_tail = m_eos_signaled;
    }

    void freeze_clock_at(uint64_t now_qpc) {
        std::lock_guard<std::mutex> lk(m_clock_mutex);
        m_base_played_samples = compute_played_samples_locked(now_qpc);
        m_play_start_qpc = 0;
        m_clock_running = false;
        m_hold_eos_tail = false;
    }

    void join_prep_thread() {
        std::thread t;
        {
            std::lock_guard<std::mutex> g(m_prep_mutex);
            if (m_prep_thread.joinable()) {
                t = std::move(m_prep_thread);
            }
        }
        if (t.joinable()) {
            if (t.get_id() == std::this_thread::get_id()) {
                t.detach();
            } else {
                t.join();
            }
        }
    }

    void cancel_prepare_and_stop_audio() {
        m_cancel_prep.store(true, std::memory_order_release);
        join_prep_thread();
        m_runner.stop();
    }

    void begin_prepare(const metadb_handle_ptr& track, double start_offset_sec, bool preserve_paused_buffer) {
        cancel_prepare_and_stop_audio();
        reset_clock_stream(preserve_paused_buffer);

        m_current_track = track;
        m_active_offset_sec = (start_offset_sec >= 0.0) ? start_offset_sec : 0.0;
        m_rendered_duration_sec = 0.0;
        m_requested_host_stop.store(false, std::memory_order_release);
        if (!preserve_paused_buffer) {
            m_eos_signaled = false;
        }

        if (track.is_empty()) {
            m_state = PlayState::Failed;
            return;
        }

        const RenderMode mode = get_effective_render_mode();
        const std::wstring target_wav = get_target_wav_path_w();
        const std::wstring playsound_exe = get_effective_playsound_exe_w();
        const std::wstring ffmpeg_exe = get_effective_ffmpeg_exe_w();
        const std::wstring affinity_arg = format_affinity_arg_for_playsound(cfg_affinity_mask.get().c_str());

        if (mode == RenderMode::FfmpegDirect && ffmpeg_exe.empty()) {
            maybe_offer_ffmpeg_install_async();
        }

        m_cancel_prep.store(false, std::memory_order_release);
        m_prep_launch_qpc.store(0, std::memory_order_release);
        m_prep_rendered_dur.store(0.0, std::memory_order_release);
        m_prep_result.store(0, std::memory_order_release);
        m_state = PlayState::Preparing;

        std::lock_guard<std::mutex> g(m_prep_mutex);
        m_prep_thread = std::thread([this, track, offset = m_active_offset_sec, mode, target_wav, playsound_exe, ffmpeg_exe, affinity_arg]() {
            if (playsound_exe.empty() || !file_exists_w(playsound_exe)) {
                FB2K_console_formatter() << "fb2k-snd: playsound.exe not found! Check Preferences > Tools > fb2k-snd.";
                m_prep_result.store(-1, std::memory_order_release);
                signal_trigger();
                return;
            }

            std::wstring reg_err;
            if (!sync_sound_alias_registry(target_wav, nullptr, &reg_err)) {
                FB2K_console_formatter() << "fb2k-snd: Registry sync failed: " << wide_to_utf8(reg_err).c_str();
                m_prep_result.store(-1, std::memory_order_release);
                signal_trigger();
                return;
            }

            double rendered_dur = 0.0;
            std::wstring render_err;
            if (!render_track_to_wav(
                    track,
                    offset,
                    mode,
                    ffmpeg_exe,
                    target_wav,
                    m_cancel_prep,
                    &rendered_dur,
                    &render_err)) {
                if (!m_cancel_prep.load(std::memory_order_acquire)) {
                    FB2K_console_formatter() << "fb2k-snd: WAV render failed: " << wide_to_utf8(render_err).c_str();
                }
                m_prep_result.store(-1, std::memory_order_release);
                signal_trigger();
                return;
            }

            if (m_cancel_prep.load(std::memory_order_acquire)) {
                m_prep_result.store(-1, std::memory_order_release);
                signal_trigger();
                return;
            }

            std::wstring ps_err;
            HANDLE trig = m_trigger_event;
            if (!m_runner.start(
                    playsound_exe,
                    affinity_arg,
                    [trig](DWORD) {
                        if (trig) SetEvent(trig);
                    },
                    &ps_err)) {
                FB2K_console_formatter() << "fb2k-snd: Failed to start playsound.exe: " << wide_to_utf8(ps_err).c_str();
                m_prep_result.store(-1, std::memory_order_release);
                signal_trigger();
                return;
            }

            m_prep_rendered_dur.store(rendered_dur, std::memory_order_release);
            m_prep_launch_qpc.store(qpc_now(), std::memory_order_release);
            m_prep_result.store(1, std::memory_order_release);
            signal_trigger();
        });
    }

    HANDLE m_trigger_event = nullptr;
    HANDLE m_timer_handle = nullptr;

    audio_chunk::spec_t m_spec{};
    double m_requested_buffer_sec = kFullTrackBufferSec;
    size_t m_max_buffer_samples = 44100 * 600;

    mutable std::mutex m_clock_mutex;
    uint32_t m_sample_rate = 0;
    uint64_t m_written_samples = 0;
    uint64_t m_base_played_samples = 0;
    uint64_t m_play_start_qpc = 0;
    bool m_clock_running = false;
    bool m_force_zero_latency = false;
    bool m_hold_eos_tail = false;
    mutable uint64_t m_eos_drained_qpc = 0;

    uint64_t m_flush_qpc = 0;
    uint64_t m_pending_since_qpc = 0;

    PlayState m_state = PlayState::Idle;
    bool m_paused = false;
    bool m_eos_signaled = false;
    bool m_saw_hint_source = false;
    bool m_awaiting_track_after_flush = false;

    metadb_handle_ptr m_current_track;
    double m_active_offset_sec = 0.0;
    double m_paused_pos_sec = 0.0;
    double m_rendered_duration_sec = 0.0;
    std::atomic<bool> m_requested_host_stop{false};

    bool m_has_pending_track = false;
    metadb_handle_ptr m_pending_track;

    std::mutex m_async_mutex;
    metadb_handle_ptr m_fallback_track;
    uint64_t m_latest_cb_track_seq = 0;
    uint64_t m_consumed_cb_track_seq = 0;
    double m_pending_seek_sec = 0.0;
    uint64_t m_latest_seek_seq = 0;
    uint64_t m_consumed_seek_seq = 0;

    std::mutex m_prep_mutex;
    std::atomic<bool> m_cancel_prep{false};
    std::atomic<int> m_prep_result{0};
    std::atomic<uint64_t> m_prep_launch_qpc{0};
    std::atomic<double> m_prep_rendered_dur{0.0};
    std::thread m_prep_thread;
    PlaysoundRunner m_runner;
};

static output_factory_t<output_snd> g_output_snd_factory;

class playback_bridge_callback : public play_callback_static {
public:
    unsigned get_flags() override {
        return flag_on_playback_new_track | flag_on_playback_seek | flag_on_playback_stop;
    }

    void on_playback_starting(play_control::t_track_command, bool) override {}

    void on_playback_new_track(metadb_handle_ptr p_track) override {
        std::lock_guard<std::mutex> g(bridge().mutex);
        bridge().last_cb_track = p_track;
        const uint64_t seq = ++bridge().cb_track_seq;
        if (bridge().active_output) {
            bridge().active_output->on_main_thread_new_track(p_track, seq);
        }
    }

    void on_playback_seek(double p_time) override {
        std::lock_guard<std::mutex> g(bridge().mutex);
        bridge().last_seek_sec = p_time;
        const uint64_t seq = ++bridge().seek_seq;
        if (bridge().active_output) {
            bridge().active_output->on_main_thread_seek(p_time, seq);
        }
    }

    void on_playback_stop(play_control::t_stop_reason p_reason) override {
        // Never touch active_output from Main Thread on stop: foobar2000 destroys output_snd on Output Thread.
        (void)p_reason;
        std::lock_guard<std::mutex> g(bridge().mutex);
        bridge().last_cb_track.release();
    }

    void on_playback_pause(bool) override {}
    void on_playback_edited(metadb_handle_ptr) override {}
    void on_playback_dynamic_info(const file_info&) override {}
    void on_playback_dynamic_info_track(const file_info&) override {}
    void on_playback_time(double) override {}
    void on_volume_change(float) override {}
};

FB2K_SERVICE_FACTORY(playback_bridge_callback);

} // namespace

void shutdown_active_output_on_quit() {
    std::lock_guard<std::mutex> g(bridge().mutex);
    bridge().last_cb_track.release();
}

} // namespace fb2k_playsound
