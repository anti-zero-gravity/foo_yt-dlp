#include <windows.h>
#include <stdlib.h>
#pragma comment(lib, "winmm.lib")

int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR lpCmdLine, _In_ int)
{
    HANDLE hProcess = GetCurrentProcess(); // 現在のプロセスのハンドルを取得
    DWORD_PTR m = strtoul(lpCmdLine, 0, 0); SetProcessAffinityMask(hProcess, m ? m : 2); // 引数マスク適用(未指定時はCPU#1=2)
    SetProcessPriorityBoost(hProcess, TRUE); // プロセスの優先度ブーストを無効化

    HANDLE hThread = GetCurrentThread();   // 現在のスレッドのハンドルを取得
    SetThreadPriority(hThread, THREAD_PRIORITY_IDLE);       // スレッドのCPU優先度を「アイドル」（最低）に設定

    SetThreadPriorityBoost(hThread, TRUE);                  // スレッドの優先度ブーストを有効化

    SetPriorityClass(hProcess, PROCESS_MODE_BACKGROUND_BEGIN); // プロセスのI/O優先度を「バックグラウンド」（最低）に設定
    SetThreadPriority(hThread, THREAD_MODE_BACKGROUND_BEGIN);  // スレッドのI/O優先度を「バックグラウンド」（最低）に設定

    sndPlaySoundA("Notification.Looping.Call10", SND_ALIAS | SND_SYNC); // サウンドを再生

    return 0; // プログラムを終了
}
