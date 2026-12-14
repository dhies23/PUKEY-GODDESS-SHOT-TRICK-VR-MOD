// pukevr_inject.exe <dllpath> [process-name]
// Finds the game process, injects the DLL with CreateRemoteThread(LoadLibraryW).
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

static DWORD find_pid(const char* exeName)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32 pe;
    pe.dwSize = sizeof(pe);
    DWORD found = 0;
    if (Process32First(snap, &pe))
    {
        do
        {
            if (_stricmp(pe.szExeFile, exeName) == 0)
            {
                found = pe.th32ProcessID;
                printf("found %s pid=%lu\n", exeName, found);
                break;
            }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2)
    {
        printf("usage: pukevr_inject.exe <dllpath> [process-name]\n");
        return 2;
    }
    const wchar_t* dll = argv[1];
    char processName[512] = {};
    if (argc > 2) WideCharToMultiByte(CP_ACP, 0, argv[2], -1, processName, 512, nullptr, nullptr);
    const char* proc = (argc > 2) ? processName : "PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe";

    DWORD pid = find_pid(proc);
    if (!pid)
    {
        printf("process '%s' not running\n", proc);
        return 1;
    }

    WCHAR wideDll[32768];
    if (!GetFullPathNameW(dll, 32768, wideDll, nullptr))
    {
        printf("bad path\n");
        return 1;
    }

    HANDLE h = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                               PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                           FALSE, pid);
    if (!h)
    {
        printf("OpenProcess failed: %lu\n", GetLastError());
        return 1;
    }

    SIZE_T bytes = (wcslen(wideDll) + 1) * sizeof(WCHAR);
    LPVOID remote = VirtualAllocEx(h, NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote)
    {
        printf("VirtualAllocEx failed: %lu\n", GetLastError());
        return 1;
    }
    if (!WriteProcessMemory(h, remote, wideDll, bytes, NULL))
    {
        printf("WriteProcessMemory failed: %lu\n", GetLastError());
        return 1;
    }

    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    FARPROC loadLib = GetProcAddress(k32, "LoadLibraryW");
    HANDLE th = CreateRemoteThread(h, NULL, 0, (LPTHREAD_START_ROUTINE)loadLib, remote, 0, NULL);
    if (!th)
    {
        printf("CreateRemoteThread failed: %lu\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(th, 8000);
    DWORD code = 0;
    GetExitCodeThread(th, &code);
    printf("injected: thread exit code=0x%lx\n", code);
    CloseHandle(th);
    CloseHandle(h);
    return 0;
}
