#pragma once
#include "stdafx.h"

namespace fb2k_playsound {

class PlaysoundRunner {
public:
    using NaturalExitCallback = std::function<void(DWORD exit_code)>;

    PlaysoundRunner();
    ~PlaysoundRunner();

    PlaysoundRunner(const PlaysoundRunner&) = delete;
    PlaysoundRunner& operator=(const PlaysoundRunner&) = delete;

    // Stops any running instance and launches: "<exe_path>" <args>
    bool start(
        const std::wstring& exe_path,
        const std::wstring& args,
        NaturalExitCallback on_natural_exit = nullptr,
        std::wstring* out_error = nullptr);

    // Terminates running process (if any) and waits for clean exit without UI/worker deadlock.
    void stop();

    bool is_running() const;
    bool finished_naturally() const;
    DWORD last_exit_code() const;

    // Best-effort helper to attach any child process (e.g. ffmpeg.exe) to KILL_ON_JOB_CLOSE
    static void assign_to_kill_on_close_job(HANDLE hProcess);

private:
    mutable std::mutex m_mutex;
    HANDLE m_hProcess = nullptr;
    HANDLE m_stop_event = nullptr;
    std::thread m_watcher;
    uint64_t m_generation = 0;
    bool m_running = false;
    bool m_stopping = false;
    bool m_finished_naturally = false;
    DWORD m_last_exit_code = 0;
};

} // namespace fb2k_playsound
