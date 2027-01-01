// NCM-OUI GUI 入口声明。
#pragma once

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

#include <string>
#include <vector>

struct GuiLaunch {
    std::vector<std::wstring> paths;
    bool selftest = false;
    bool selftest_convert = false;
    std::wstring selftest_out;
    HANDLE pipe = NULL; // 首实例命名管道句柄（可为 NULL）
};

int gui_run(HINSTANCE inst, const GuiLaunch &launch);
