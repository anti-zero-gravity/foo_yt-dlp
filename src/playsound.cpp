#include <windows.h>
#include <stdlib.h>
#pragma comment(lib, "winmm.lib")

int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)
{
    HANDLE hProcess = GetCurrentProcess(); // Get handle to the current process
    DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2); // Apply affinity mask argument (fallback to CPU#1 = 2 when omitted/0)
    SetProcessPriorityBoost(hProcess, TRUE); // Disable process priority boost

    HANDLE hThread = GetCurrentThread();   // Get handle to the current thread
    SetThreadPriority(hThread, THREAD_PRIORITY_IDLE);       // Set thread CPU priority to idle (lowest)

    SetThreadPriorityBoost(hThread, TRUE);                  // Disable thread priority boost

    SetPriorityClass(hProcess, PROCESS_MODE_BACKGROUND_BEGIN); // Set process I/O priority to background (lowest)
    SetThreadPriority(hThread, THREAD_MODE_BACKGROUND_BEGIN);  // Set thread I/O priority to background (lowest)

    sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC); // Play sound synchronously

    return 0; // Exit process
}
