#include "stdafx.h"
#include "playsound_runner.h"
#include "config.h"

namespace fb2k_playsound {

namespace {

HANDLE get_shared_kill_job() {
    static HANDLE s_job = []() -> HANDLE {
        HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
        if (hJob) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
                CloseHandle(hJob);
                return nullptr;
            }
        }
        return hJob;
    }();
    return s_job;
}

} // namespace

void PlaysoundRunner::assign_to_kill_on_close_job(HANDLE hProcess) {
    if (!hProcess) return;
    HANDLE hJob = get_shared_kill_job();
    if (hJob) {
        AssignProcessToJobObject(hJob, hProcess);
    }
}

PlaysoundRunner::PlaysoundRunner() = default;

PlaysoundRunner::~PlaysoundRunner() {
    stop();
}

bool PlaysoundRunner::start(
    const std::wstring& exe_path,
    const std::wstring& args,
    NaturalExitCallback on_natural_exit,
    std::wstring* out_error) {

    if (out_error) out_error->clear();

    stop();

    if (exe_path.empty() || !file_exists_w(exe_path)) {
        if (out_error) {
            *out_error = L"Executable not found: " + exe_path;
        }
        return false;
    }

    std::wstring cmdline = L"\"" + exe_path + L"\"";
    if (!args.empty()) {
        cmdline += L" " + args;
    }

    std::wstring work_dir = get_parent_dir_w(exe_path);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;

    BOOL created = CreateProcessW(
        exe_path.c_str(),
        mutable_cmd.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        work_dir.empty() ? nullptr : work_dir.c_str(),
        &si,
        &pi);

    if (!created) {
        DWORD err = GetLastError();
        if (out_error) {
            *out_error = L"CreateProcessW failed for playsound.exe (error " + std::to_wstring(err) + L").";
        }
        return false;
    }

    CloseHandle(pi.hThread);
    assign_to_kill_on_close_job(pi.hProcess);

    HANDLE hWaitProc = nullptr;
    if (!DuplicateHandle(
            GetCurrentProcess(),
            pi.hProcess,
            GetCurrentProcess(),
            &hWaitProc,
            SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            0)) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        if (out_error) *out_error = L"DuplicateHandle failed.";
        return false;
    }

    HANDLE hStopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hWatchStopEv = nullptr;
    if (!hStopEv || !DuplicateHandle(
            GetCurrentProcess(),
            hStopEv,
            GetCurrentProcess(),
            &hWatchStopEv,
            SYNCHRONIZE,
            FALSE,
            0)) {
        if (hStopEv) CloseHandle(hStopEv);
        CloseHandle(hWaitProc);
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        if (out_error) *out_error = L"Failed to create stop event.";
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const uint64_t gen = ++m_generation;
    m_hProcess = pi.hProcess;
    m_stop_event = hStopEv;
    m_running = true;
    m_stopping = false;
    m_finished_naturally = false;
    m_last_exit_code = STILL_ACTIVE;

    // 0% CPU kernel wait on either natural process exit or explicit stop event
    m_watcher = std::thread([this, hWaitProc, hWatchStopEv, gen, cb = std::move(on_natural_exit)]() mutable {
        HANDLE waits[2] = { hWaitProc, hWatchStopEv };
        DWORD wait_rc = WaitForMultipleObjects(2, waits, FALSE, INFINITE);

        DWORD code = 0;
        if (wait_rc == WAIT_OBJECT_0) {
            GetExitCodeProcess(hWaitProc, &code);
        }
        CloseHandle(hWaitProc);
        CloseHandle(hWatchStopEv);

        bool fire_natural = false;
        {
            std::lock_guard<std::mutex> g(m_mutex);
            if (gen == m_generation) {
                fire_natural = (!m_stopping && wait_rc == WAIT_OBJECT_0);
                m_running = false;
                m_finished_naturally = fire_natural;
                m_last_exit_code = code;
                if (m_hProcess) {
                    CloseHandle(m_hProcess);
                    m_hProcess = nullptr;
                }
                if (m_stop_event) {
                    CloseHandle(m_stop_event);
                    m_stop_event = nullptr;
                }
            }
        }

        if (fire_natural && cb) {
            cb(code);
        }
    });

    return true;
}

void PlaysoundRunner::stop() {
    std::thread watcher_to_join;
    HANDLE proc_to_kill = nullptr;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopping = true;
        m_running = false;
        if (m_stop_event) {
            SetEvent(m_stop_event);
            CloseHandle(m_stop_event);
            m_stop_event = nullptr;
        }
        if (m_hProcess) {
            DuplicateHandle(
                GetCurrentProcess(),
                m_hProcess,
                GetCurrentProcess(),
                &proc_to_kill,
                PROCESS_TERMINATE | PROCESS_SET_INFORMATION | SYNCHRONIZE,
                FALSE,
                0);
            CloseHandle(m_hProcess);
            m_hProcess = nullptr;
        }
        if (m_watcher.joinable()) {
            watcher_to_join = std::move(m_watcher);
        }
    }

    if (proc_to_kill) {
        // Restore normal scheduling right before termination so IDLE/background APC rundown cannot stall
        SetPriorityClass(proc_to_kill, NORMAL_PRIORITY_CLASS);
        TerminateProcess(proc_to_kill, 0);
        DWORD waited = WaitForSingleObject(proc_to_kill, 50);
        if (waited == WAIT_OBJECT_0) {
            CloseHandle(proc_to_kill);
        } else {
            // Reap asynchronously if kernel audio driver cleanup takes >50ms, never blocking seek/flush
            std::thread([proc_to_kill]() {
                WaitForSingleObject(proc_to_kill, 5000);
                CloseHandle(proc_to_kill);
            }).detach();
        }
    }

    if (watcher_to_join.joinable()) {
        if (watcher_to_join.get_id() == std::this_thread::get_id()) {
            watcher_to_join.detach();
        } else {
            watcher_to_join.join();
        }
    }
}

bool PlaysoundRunner::is_running() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_running;
}

bool PlaysoundRunner::finished_naturally() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_finished_naturally;
}

DWORD PlaysoundRunner::last_exit_code() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_last_exit_code;
}

} // namespace fb2k_playsound
