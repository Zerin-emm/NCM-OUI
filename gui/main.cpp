// NCM-OUI 图形界面入口：DPI、命令行、单实例管道转发。
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <ole2.h>

#include <string>
#include <vector>

#include "app.h"
#include "config.h"

namespace {

const wchar_t *const kPipeName = L"\\\\.\\pipe\\ncm-oui-open-files";

bool forward_to_existing(const std::vector<std::wstring> &paths)
{
    for (int attempt = 0; attempt < 8; ++attempt) {
        HANDLE handle = CreateFileW(kPipeName, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (handle != INVALID_HANDLE_VALUE) {
            std::string data;
            for (const auto &path : paths) data += to_utf8(path) + "\n";
            if (!data.empty()) {
                DWORD written = 0;
                WriteFile(handle, data.data(), (DWORD)data.size(), &written, NULL);
            }
            CloseHandle(handle);
            return true;
        }
        Sleep(120);
    }
    return false;
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev;
    (void)cmd;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT com = OleInitialize(NULL);

    GuiLaunch launch;
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--selftest") == 0) {
                launch.selftest = true;
            } else if (wcscmp(argv[i], L"--convert") == 0) {
                launch.selftest_convert = true;
            } else if (wcscmp(argv[i], L"--out") == 0 && i + 1 < argc) {
                launch.selftest_out = argv[++i];
            } else if (wcscmp(argv[i], L"--config") == 0 && i + 1 < argc) {
                SetEnvironmentVariableW(L"NCM_OUI_CONFIG_DIR", argv[++i]);
            } else if (argv[i][0] != L'-' &&
                       (file_exists(argv[i]) || directory_exists(argv[i]))) {
                launch.paths.push_back(argv[i]);
            }
        }
        LocalFree(argv);
    }

    HANDLE pipe = NULL;
    if (!launch.selftest) {
        pipe = CreateNamedPipeW(kPipeName,
                                PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                                    PIPE_REJECT_REMOTE_CLIENTS,
                                1, 0, 64 * 1024, 0, NULL);
        if (pipe == INVALID_HANDLE_VALUE) {
            DWORD err = GetLastError();
            pipe = NULL;
            if (err == ERROR_ACCESS_DENIED || err == ERROR_PIPE_BUSY || err == ERROR_PIPE_CONNECTED) {
                if (forward_to_existing(launch.paths)) return 0;
            }
        }
    }
    launch.pipe = pipe;

    int code = gui_run(inst, launch);
    if (SUCCEEDED(com)) OleUninitialize();
    (void)show;
    return code;
}
