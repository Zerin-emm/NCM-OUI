/* NCM-OUI-Core.dll 调用示例与冒烟测试（ctest）。
 * 工作目录为仓库根（CMake 设置 WORKING_DIRECTORY），仅使用公开头中的 C API。
 */

#define NCM_OUI_USE_DLL
#include "../include/ncm_oui_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static int g_checks;
static int g_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            g_failures++;                                                                          \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                 \
        }                                                                                          \
    } while (0)

static int wide_file_exists(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static void delete_dir_files(const wchar_t *dir)
{
    wchar_t pattern[MAX_PATH];
    _snwprintf(pattern, MAX_PATH - 1, L"%s\\*", dir);
    pattern[MAX_PATH - 1] = 0;
    WIN32_FIND_DATAW found;
    HANDLE handle = FindFirstFileW(pattern, &found);
    if (handle == INVALID_HANDLE_VALUE) return;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        wchar_t path[MAX_PATH];
        _snwprintf(path, MAX_PATH - 1, L"%s\\%s", dir, found.cFileName);
        path[MAX_PATH - 1] = 0;
        DeleteFileW(path);
    } while (FindNextFileW(handle, &found));
    FindClose(handle);
}

int wmain(void)
{
    SetConsoleOutputCP(CP_UTF8);
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    wchar_t out_dir[MAX_PATH];
    _snwprintf(out_dir, MAX_PATH - 1, L"%sncm-oui-dll-demo-%lu", temp_root,
               (unsigned long)GetCurrentProcessId());
    out_dir[MAX_PATH - 1] = 0;
    CreateDirectoryW(out_dir, NULL);

    const wchar_t *fixture_flac = L"tests\\fixtures\\潮汐练习曲 - 合成乐师.ncm";
    const wchar_t *fixture_wav = L"tests\\fixtures\\海边白噪 - 合成乐师.ncm";

    /* 1) 内置默认选项 */
    ncm_options opt;
    ncm_options_default(&opt);
    CHECK(opt.tags == 1 && opt.cover == 1 && opt.export_cover == 0);
    CHECK(opt.layout == 0 && opt.name_format == 1 && opt.conflict == 0 && opt.template != NULL);

    /* 2) 单文件便捷转换（自动读取源 NCM 元数据；样本自带内嵌封面，不联网） */
    {
        ncm_result result;
        char err[512] = {0};
        int rc = ncm_convert_file(fixture_flac, out_dir, &opt, &result, err, sizeof(err));
        CHECK(rc == 0);
        if (rc == 0) {
            CHECK(result.path != NULL && wide_file_exists(result.path));
            CHECK(result.audio_bytes > 0);
            CHECK(result.skipped == 0);
            CHECK(result.warnings.count == 0);
            CHECK(result.format && strcmp(result.format, "flac") == 0);
            if (result.path) {
                const wchar_t *name = result.path;
                for (const wchar_t *p = result.path; *p; ++p) {
                    if (*p == L'\\' || *p == L'/') name = p + 1;
                }
                CHECK(wcscmp(name, L"潮汐练习曲-合成乐师.flac") == 0);
            }
            ncm_result_free(&result);
        } else {
            printf("ncm_convert_file error: %s\n", err);
        }
    }

    /* 3) 扫描 + 读取任务元数据 + 批量会话（线程池与事件） */
    {
        const wchar_t *roots[2] = {fixture_flac, fixture_wav};
        ncm_file_list files;
        memset(&files, 0, sizeof(files));
        CHECK(ncm_collect_files(roots, 2, &files) == 0);
        CHECK(files.count == 2);
        ncm_task *tasks = (ncm_task *)calloc(files.count ? files.count : 1, sizeof(ncm_task));
        CHECK(tasks != NULL);
        if (tasks && files.count == 2) {
            for (size_t i = 0; i < files.count; ++i) {
                tasks[i].id = (unsigned long long)(i + 1);
                tasks[i].index = (unsigned)(i + 1);
                tasks[i].source = files.items[i].source;
                tasks[i].input_root = files.items[i].input_root;
                char *fmt = NULL;
                unsigned long long audio_size = 0;
                char meta_err[256] = {0};
                CHECK(ncm_task_fill_meta(tasks[i].source, &fmt, &audio_size, &tasks[i].metadata,
                                         meta_err, sizeof(meta_err)) == 0);
                tasks[i].audio_format = fmt;
                tasks[i].audio_size = audio_size;
            }
            wchar_t batch_dir[MAX_PATH];
            _snwprintf(batch_dir, MAX_PATH - 1, L"%s\\batch", out_dir);
            batch_dir[MAX_PATH - 1] = 0;
            CreateDirectoryW(batch_dir, NULL);
            ncm_options batch_opt = opt;
            batch_opt.playlist = 1;
            char serr[512] = {0};
            ncm_session *session =
                ncm_session_start(tasks, files.count, batch_dir, &batch_opt, 2, serr, sizeof(serr));
            CHECK(session != NULL);
            if (session) {
                int finished = 0;
                int done = 0;
                int batch_done = 0;
                int stage = 0;
                for (;;) {
                    ncm_event ev;
                    memset(&ev, 0, sizeof(ev));
                    int rc = ncm_session_poll(session, &ev, 5000);
                    if (rc != 1) break;
                    if (ev.type == NCM_EVENT_FINISHED) {
                        finished++;
                        if (ev.state == NCM_ROW_DONE) {
                            done++;
                            CHECK(ev.output != NULL && wide_file_exists(ev.output));
                        }
                    } else if (ev.type == NCM_EVENT_BATCH_DONE) {
                        batch_done = 1;
                    } else if (ev.type == NCM_EVENT_STAGE) {
                        stage = 1;
                    }
                    ncm_event_free(&ev);
                }
                CHECK(finished == 2 && done == 2);
                CHECK(batch_done == 1);
                (void)stage;
                ncm_session_destroy(session);
            }
        }
        if (tasks) {
            for (size_t i = 0; i < files.count; ++i) {
                free((void *)tasks[i].audio_format);
                ncm_track_meta_free(&tasks[i].metadata);
            }
            free(tasks);
        }
        ncm_file_list_free(&files);
    }

    /* 清理临时输出 */
    {
        wchar_t batch_dir[MAX_PATH];
        _snwprintf(batch_dir, MAX_PATH - 1, L"%s\\batch", out_dir);
        batch_dir[MAX_PATH - 1] = 0;
        delete_dir_files(batch_dir);
        RemoveDirectoryW(batch_dir);
        delete_dir_files(out_dir);
        RemoveDirectoryW(out_dir);
    }

    printf("dll demo: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
