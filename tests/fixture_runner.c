/* 对拍测试工具：按固定选项组调用 core 完成真实样本转换，供 tests/compare.ps1 与 Rust golden 比对。
 * 用法：ncm_fixture_runner convert <输出目录> <audio|tagged> <路径...>
 * 说明：不是产品 CLI，仅用于自动化回归。
 */

#include "../include/ncm_oui_core.h"
#include "../core/convert/ncm_task_meta.h"
#include "../core/net/ncm_http.h"
#include "../core/util/ncm_util.h"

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

static void print_usage(void)
{
    fprintf(stderr, "usage: ncm_fixture_runner convert <out-dir> <audio|tagged> <path>...\n");
}

/* 离线对拍：禁止真实联网（无内嵌封面的样本会自动尝试联网获取封面，这里统一快速失败并记 WARN，
 * 联网成功路径由 core 单元测试的 mock 覆盖）。 */
static int offline_transport(const char *url, const char *const *header_names,
                             const char *const *header_values, size_t header_count,
                             int *out_status, char **out_body, size_t *out_body_len, char *err,
                             size_t err_cap)
{
    (void)url;
    (void)header_names;
    (void)header_values;
    (void)header_count;
    if (out_status) *out_status = 0;
    if (out_body) *out_body = NULL;
    if (out_body_len) *out_body_len = 0;
    ncm_set_error(err, err_cap, "离线对拍模式禁用联网");
    return -1;
}

int wmain(int argc, wchar_t **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 5 || wcscmp(argv[1], L"convert") != 0) {
        print_usage();
        return 2;
    }
    const wchar_t *out_dir = argv[2];
    const wchar_t *mode = argv[3];
    ncm_http_set_handler(offline_transport);
    int tagged;
    if (wcscmp(mode, L"audio") == 0) {
        tagged = 0;
    } else if (wcscmp(mode, L"tagged") == 0) {
        tagged = 1;
    } else {
        print_usage();
        return 2;
    }

    ncm_file_list files;
    const wchar_t **roots = (const wchar_t **)&argv[4];
    if (ncm_collect_files(roots, (size_t)(argc - 4), &files) != 0) {
        fprintf(stderr, "collect failed\n");
        return 2;
    }
    if (files.count == 0) {
        fprintf(stderr, "no .ncm files found\n");
        ncm_file_list_free(&files);
        return 3;
    }

    ncm_options opt;
    ncm_options_default(&opt);
    opt.layout = 0;
    opt.name_format = 1;
    opt.conflict = 0;
    opt.source_cleanup = 0;
    if (tagged) {
        opt.tags = 1;
        opt.cover = 1;
        opt.save_lyrics = 1;
        opt.playlist = 1;
    } else {
        opt.tags = 0;
        opt.cover = 0;
        opt.save_lyrics = 0;
        opt.embed_lyrics = 0;
        opt.export_cover = 0;
        opt.playlist = 0;
    }

    ncm_task *tasks = (ncm_task *)calloc(files.count, sizeof(ncm_task));
    if (!tasks) {
        ncm_file_list_free(&files);
        return 2;
    }
    for (size_t i = 0; i < files.count; ++i) {
        ncm_task *task = &tasks[i];
        task->id = (unsigned long long)(i + 1);
        task->index = (unsigned)(i + 1);
        task->source = files.items[i].source;
        task->input_root = files.items[i].input_root;
        char *format = NULL;
        unsigned long long audio_size = 0;
        char err[256] = {0};
        if (ncm_task_fill_meta(task->source, &format, &audio_size, &task->metadata, err,
                               sizeof(err)) != 0) {
            /* 不可用的样本（损坏/非 NCM）：保留空元数据，让转换阶段报告失败 */
            fprintf(stderr, "inspect failed: %ls: %s\n", task->source, err);
            ncm_track_meta_free(&task->metadata);
            memset(&task->metadata, 0, sizeof(task->metadata));
            task->metadata.title = ncm_strdup("");
            task->metadata.artist = ncm_strdup("");
            task->metadata.album = ncm_strdup("");
            task->metadata.album_artist = ncm_strdup("");
            task->metadata.year = ncm_strdup("");
            task->metadata.cover_url = ncm_strdup("");
            format = ncm_strdup("mp3");
            audio_size = 0;
        }
        task->audio_format = format;
        task->audio_size = audio_size;
    }

    char serr[256] = {0};
    ncm_session *session = ncm_session_start(tasks, files.count, out_dir, &opt, 1, serr,
                                             sizeof(serr));
    int exit_code = 0;
    if (!session) {
        fprintf(stderr, "session start failed: %s\n", serr);
        exit_code = 2;
    } else {
        for (;;) {
            ncm_event ev;
            memset(&ev, 0, sizeof(ev));
            int rc = ncm_session_poll(session, &ev, 10000);
            if (rc != 1) break;
            if (ev.type == NCM_EVENT_FINISHED) {
                const char *state = "unknown";
                switch (ev.state) {
                case NCM_ROW_DONE: state = "done"; break;
                case NCM_ROW_SKIPPED: state = "skipped"; break;
                case NCM_ROW_FAILED: state = "failed"; break;
                case NCM_ROW_CANCELLED: state = "cancelled"; break;
                default: break;
                }
                char *out_utf8 = ev.output ? ncm_wide_to_utf8(ev.output) : NULL;
                printf("FINISHED id=%llu state=%s message=%s output=%s\n", ev.id, state,
                       ev.message ? ev.message : "", out_utf8 ? out_utf8 : "-");
                if (ev.state == NCM_ROW_FAILED || ev.state == NCM_ROW_CANCELLED) exit_code = 1;
                free(out_utf8);
            } else if (ev.type == NCM_EVENT_BATCH_DONE) {
                char *pl_utf8 = ev.playlist ? ncm_wide_to_utf8(ev.playlist) : NULL;
                printf("BATCH playlist=%s warning=%s\n", pl_utf8 ? pl_utf8 : "-",
                       ev.warning ? ev.warning : "-");
                free(pl_utf8);
            }
            ncm_event_free(&ev);
        }
        ncm_session_destroy(session);
    }

    for (size_t i = 0; i < files.count; ++i) {
        free((void *)tasks[i].audio_format);
        ncm_track_meta_free(&tasks[i].metadata);
    }
    free(tasks);
    ncm_file_list_free(&files);
    return exit_code;
}
