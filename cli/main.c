/* NCM-OUI-CLI：命令行转换工具（纯 C11，不读取本地配置文件；内置默认 + 显式参数覆盖）。
 * 退出码：0 全部成功；1 存在失败或不支持项；2 参数/路径错误；3 无输入或无可用项；
 *         4 输出目录/配置校验失败；130 用户中断（Ctrl+C）。
 */

#include "../include/ncm_oui_core.h"
#include "../core/convert/ncm_task_meta.h"
#include "../core/json/ncm_json.h"
#include "../core/ncm/ncm.h"
#include "../core/plan/ncm_plan.h"
#include "../core/probe/ncm_probe.h"
#include "../core/util/ncm_util.h"

#include <stdarg.h>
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

#define TOOL_NAME "NCM-OUI-CLI"

enum {
    EXIT_OK = 0,
    EXIT_PARTIAL_FAILURE = 1,
    EXIT_USAGE = 2,
    EXIT_NOTHING = 3,
    EXIT_CONFIG = 4,
    EXIT_INTERRUPTED = 130
};

typedef struct cli_ctx {
    int json;
    int quiet;
    int verbose;
    const wchar_t *log_file;
} cli_ctx;

static cli_ctx g_cli;
static FILE *g_log;
static volatile LONG g_interrupt;

static void print_usage(FILE *out);
static void print_convert_help(FILE *out);
static void print_info_help(FILE *out);
static void print_export_help(FILE *out);
static void print_detect_help(FILE *out);
static void print_config_help(FILE *out);

/* ================= 基础工具 ================= */

static void print_error(const char *fmt, ...)
{
    va_list ap;
    fputs("ERROR: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static void print_warn(const char *fmt, ...)
{
    va_list ap;
    fputs("WARN: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static char *w2u(const wchar_t *text)
{
    if (!text) return ncm_strdup("");
    char *utf8 = ncm_wide_to_utf8(text);
    return utf8 ? utf8 : ncm_strdup("");
}

static wchar_t *u2w(const char *text)
{
    if (!text) return NULL;
    return ncm_utf8_to_wide(text);
}

static char *dup_utf8(const char *text)
{
    return ncm_strdup(text ? text : "");
}

static void log_line(const char *level, const char *fmt, ...)
{
    if (!g_log) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_log, "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%s] ", st.wYear, st.wMonth, st.wDay,
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, level);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void log_info(const char *fmt, ...)
{
    char buffer[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);
    log_line("INFO", "%s", buffer);
    if (g_cli.verbose) fprintf(stderr, "[INFO] %s\n", buffer);
}

static void log_error(const char *fmt, ...)
{
    char buffer[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);
    log_line("ERROR", "%s", buffer);
}

static void log_open(void)
{
    if (!g_cli.log_file) return;
    g_log = _wfopen(g_cli.log_file, L"wb");
    if (!g_log) {
        char *path = w2u(g_cli.log_file);
        print_error("无法打开日志文件：%s", path);
        free(path);
        exit(EXIT_CONFIG);
    }
}

static void log_close(void)
{
    if (g_log) {
        fclose(g_log);
        g_log = NULL;
    }
}

/* 选项匹配：--name value 或 --name=value；缺值直接按参数错误退出 */
static int opt_take(int argc, wchar_t **argv, int *index, const wchar_t *name,
                    const wchar_t **value)
{
    const wchar_t *arg = argv[*index];
    size_t len = wcslen(name);
    if (wcsncmp(arg, name, len) != 0) return 0;
    if (arg[len] == L'=') {
        *value = arg + len + 1;
        (*index)++;
        return 1;
    }
    if (arg[len] == 0) {
        if (*index + 1 >= argc) {
            char *nm = w2u(name);
            print_error("选项 %s 缺少参数值", nm);
            free(nm);
            exit(EXIT_USAGE);
        }
        *value = argv[*index + 1];
        *index += 2;
        return 1;
    }
    return 0;
}

static int consume_global(int argc, wchar_t **argv, int *index)
{
    const wchar_t *arg = argv[*index];
    if (wcscmp(arg, L"--json") == 0) {
        g_cli.json = 1;
        (*index)++;
        return 1;
    }
    if (wcscmp(arg, L"-q") == 0 || wcscmp(arg, L"--quiet") == 0) {
        g_cli.quiet = 1;
        (*index)++;
        return 1;
    }
    if (wcscmp(arg, L"-v") == 0 || wcscmp(arg, L"--verbose") == 0) {
        g_cli.verbose = 1;
        (*index)++;
        return 1;
    }
    const wchar_t *value = NULL;
    if (opt_take(argc, argv, index, L"--log-file", &value)) {
        g_cli.log_file = value;
        return 1;
    }
    return 0;
}

static void paths_push(const wchar_t ***items, size_t *count, size_t *cap, const wchar_t *path)
{
    if (*count == *cap) {
        size_t next = *cap ? *cap * 2 : 8;
        const wchar_t **grown = (const wchar_t **)realloc(*items, next * sizeof(*grown));
        if (!grown) {
            print_error("内存不足");
            exit(EXIT_CONFIG);
        }
        *items = grown;
        *cap = next;
    }
    (*items)[(*count)++] = path;
}

/* ================= 枚举值与文案 ================= */

static int parse_layout_arg(const char *value, int *out)
{
    if (strcmp(value, "current") == 0) *out = 0;
    else if (strcmp(value, "source") == 0) *out = 1;
    else if (strcmp(value, "artist-album") == 0) *out = 2;
    else if (strcmp(value, "playlist") == 0) *out = 3;
    else if (strcmp(value, "custom") == 0) *out = 4;
    else return 0;
    return 1;
}

static int parse_name_format_arg(const char *value, int *out)
{
    if (strcmp(value, "title") == 0) *out = 0;
    else if (strcmp(value, "title-artist") == 0) *out = 1;
    else if (strcmp(value, "artist-title") == 0) *out = 2;
    else return 0;
    return 1;
}

static int parse_conflict_arg(const char *value, int *out)
{
    if (strcmp(value, "rename") == 0) *out = 0;
    else if (strcmp(value, "skip") == 0) *out = 1;
    else if (strcmp(value, "overwrite") == 0) *out = 2;
    else return 0;
    return 1;
}

static int parse_cleanup_arg(const char *value, int *out)
{
    if (strcmp(value, "keep") == 0) *out = 0;
    else if (strcmp(value, "trash") == 0) *out = 1;
    else if (strcmp(value, "delete") == 0) *out = 2;
    else return 0;
    return 1;
}

static const char *layout_label(int layout)
{
    switch (layout) {
    case 0: return "保持现状";
    case 1: return "保留输入目录结构";
    case 2: return "按歌手 / 专辑整理";
    case 3: return "按歌单整理";
    default: return "自定义模板";
    }
}

static const char *layout_key(int layout)
{
    switch (layout) {
    case 0: return "current";
    case 1: return "source";
    case 2: return "artist-album";
    case 3: return "playlist";
    default: return "custom";
    }
}

static const char *name_format_label(int format)
{
    switch (format) {
    case 0: return "歌曲名";
    case 1: return "歌曲名-歌手";
    default: return "歌手-歌曲名";
    }
}

static const char *name_format_key(int format)
{
    switch (format) {
    case 0: return "title";
    case 1: return "title-artist";
    default: return "artist-title";
    }
}

static const char *conflict_label(int conflict)
{
    switch (conflict) {
    case 0: return "自动重命名";
    case 1: return "跳过已存在";
    default: return "覆盖已有文件";
    }
}

static const char *conflict_key(int conflict)
{
    switch (conflict) {
    case 0: return "rename";
    case 1: return "skip";
    default: return "overwrite";
    }
}

static const char *cleanup_label(int mode)
{
    switch (mode) {
    case 0: return "保留原 NCM 文件";
    case 1: return "移入系统回收站";
    default: return "直接删除原文件";
    }
}

static const char *cleanup_key(int mode)
{
    switch (mode) {
    case 0: return "keep";
    case 1: return "trash";
    default: return "delete";
    }
}

static const char *row_state_key(ncm_row_state state)
{
    switch (state) {
    case NCM_ROW_DONE: return "done";
    case NCM_ROW_SKIPPED: return "skipped";
    case NCM_ROW_FAILED: return "failed";
    case NCM_ROW_CANCELLED: return "cancelled";
    default: return "failed";
    }
}

static const char *row_state_label(ncm_row_state state)
{
    switch (state) {
    case NCM_ROW_DONE: return "已完成";
    case NCM_ROW_SKIPPED: return "已跳过";
    case NCM_ROW_FAILED: return "失败";
    case NCM_ROW_CANCELLED: return "已取消";
    default: return "未知";
    }
}

static const char *profile_key(int profile)
{
    switch (profile) {
    case NCM_PROFILE_CLASSIC: return "CLASSIC_NCM";
    case NCM_PROFILE_NOT_NCM: return "NOT_NCM";
    case NCM_PROFILE_DAMAGED: return "DAMAGED";
    case NCM_PROFILE_UNSUPPORTED_VARIANT: return "UNSUPPORTED_VARIANT";
    default: return "DAMAGED";
    }
}

/* ================= 默认目录与目录创建 ================= */

static int read_music_registry(const wchar_t *subkey, wchar_t *out, size_t cap)
{
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return 0;
    wchar_t buffer[MAX_PATH * 2];
    DWORD type = 0;
    DWORD size = (DWORD)(sizeof(buffer) - sizeof(wchar_t));
    LONG rc = RegQueryValueExW(key, L"My Music", NULL, &type, (LPBYTE)buffer, &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t)) {
        return 0;
    }
    size_t len = size / sizeof(wchar_t);
    buffer[len < (sizeof(buffer) / sizeof(buffer[0])) ? len : (sizeof(buffer) / sizeof(buffer[0])) - 1] = 0;
    if (buffer[0] == 0) return 0;
    if (type == REG_EXPAND_SZ) {
        wchar_t expanded[MAX_PATH * 2];
        DWORD n = ExpandEnvironmentStringsW(buffer, expanded,
                                            (DWORD)(sizeof(expanded) / sizeof(expanded[0])));
        if (n > 0 && n <= (DWORD)(sizeof(expanded) / sizeof(expanded[0]))) {
            wcsncpy(buffer, expanded, sizeof(buffer) / sizeof(buffer[0]) - 1);
            buffer[(sizeof(buffer) / sizeof(buffer[0])) - 1] = 0;
        }
    }
    if (!(buffer[0] == L'\\' || (buffer[1] == L':' && buffer[2] == L'\\'))) return 0;
    wcsncpy(out, buffer, cap - 1);
    out[cap - 1] = 0;
    return out[0] != 0;
}

static wchar_t *default_output_dir(void)
{
    wchar_t music[MAX_PATH * 2] = {0};
    int found = read_music_registry(
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders", music,
        sizeof(music) / sizeof(music[0]));
    if (!found) {
        found = read_music_registry(
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders", music,
            sizeof(music) / sizeof(music[0]));
    }
    if (!found) {
        wchar_t profile[MAX_PATH] = {0};
        DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            _snwprintf(music, sizeof(music) / sizeof(music[0]) - 1, L"%s\\Music", profile);
        } else {
            wcsncpy(music, L"Music", sizeof(music) / sizeof(music[0]) - 1);
        }
        music[(sizeof(music) / sizeof(music[0])) - 1] = 0;
    }
    size_t len = wcslen(music);
    while (len > 0 && (music[len - 1] == L'\\' || music[len - 1] == L'/')) music[--len] = 0;
    size_t need = len + 12;
    wchar_t *out = (wchar_t *)malloc(need * sizeof(wchar_t));
    if (!out) {
        print_error("内存不足");
        exit(EXIT_CONFIG);
    }
    _snwprintf(out, need - 1, L"%s\\NCM Output", music);
    out[need - 1] = 0;
    return out;
}

static int ensure_dir_wide(const wchar_t *path)
{
    wchar_t *full = ncm_plan_normalize(path);
    if (!full) return -1;
    size_t len = wcslen(full);
    int ok = 0;
    for (size_t i = 1; i <= len; ++i) {
        if (i == len || full[i] == L'\\' || full[i] == L'/') {
            wchar_t saved = full[i];
            full[i] = 0;
            size_t seg_len = wcslen(full);
            if (seg_len > 0 && !(seg_len == 2 && full[1] == L':')) {
                if (!CreateDirectoryW(full, NULL)) {
                    DWORD error = GetLastError();
                    if (error != ERROR_ALREADY_EXISTS) {
                        DWORD attrs = GetFileAttributesW(full);
                        if (attrs == INVALID_FILE_ATTRIBUTES ||
                            !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                            ok = -1;
                            break;
                        }
                    }
                }
            }
            full[i] = saved;
            if (i == len) break;
        }
    }
    free(full);
    return ok;
}

/* ================= 选项到 planning 结构 ================= */

static void plan_options_from(const ncm_options *options, ncm_plan_options *out)
{
    memset(out, 0, sizeof(*out));
    out->layout = (ncm_layout)options->layout;
    out->name_format = (ncm_name_format)options->name_format;
    out->conflict = (ncm_conflict_policy)options->conflict;
    out->source_cleanup = (ncm_source_cleanup)options->source_cleanup;
    out->template =
        options->template ? options->template : "{artist}/{album}/{track} - {title}";
}

static void plan_meta_from(const ncm_track_meta *meta, ncm_plan_meta *out)
{
    memset(out, 0, sizeof(*out));
    out->song_id = meta->song_id;
    out->title = meta->title;
    out->artist = meta->artist;
    out->album = meta->album;
    out->album_artist = meta->album_artist;
    out->track = meta->track;
    out->disc = meta->disc;
    out->duration_ms = meta->duration_ms;
}

static int validate_options(const ncm_options *options, char *err, size_t cap)
{
    ncm_plan_options po;
    plan_options_from(options, &po);
    return ncm_plan_validate(&po, err, cap);
}

/* ================= 输入校验与任务构建 ================= */

static int validate_inputs(const wchar_t *const *paths, size_t count)
{
    int any_exists = 0;
    for (size_t i = 0; i < count; ++i) {
        if (GetFileAttributesW(paths[i]) != INVALID_FILE_ATTRIBUTES) {
            any_exists = 1;
        } else {
            char *path = w2u(paths[i]);
            print_error("路径不存在：%s", path);
            free(path);
        }
    }
    return any_exists;
}

static int inspection_convertible(const ncm_inspection *insp)
{
    return insp->profile == NCM_PROFILE_CLASSIC && strcmp(insp->audio_format, "unknown") != 0;
}

static int fill_task(const wchar_t *source, const wchar_t *input_root, unsigned long long id,
                     unsigned index, ncm_task *task)
{
    memset(task, 0, sizeof(*task));
    task->id = id;
    task->index = index;
    task->source = source;
    task->input_root = input_root;
    char *fmt = NULL;
    unsigned long long audio_size = 0;
    char err[256] = {0};
    if (ncm_task_fill_meta(source, &fmt, &audio_size, &task->metadata, err, sizeof(err)) != 0) {
        return -1;
    }
    task->audio_format = fmt;
    task->audio_size = audio_size;
    return 0;
}

static void free_task(ncm_task *task)
{
    free((void *)task->audio_format);
    task->audio_format = NULL;
    ncm_track_meta_free(&task->metadata);
}

/* ================= 结果汇总与输出 ================= */

typedef struct item_result {
    const wchar_t *source;
    const char *state;
    const char *message;
    wchar_t *output;
} item_result;

typedef struct finish_summary {
    const char *command;
    const wchar_t *output_dir;
    int dry_run;
    int cancelled;
    int interrupted;
    const wchar_t *playlist;
    const char *warning;
    unsigned long long elapsed_ms;
} finish_summary;

static void json_out_string(FILE *out, const char *text)
{
    ncm_buf buffer;
    ncm_buf_init(&buffer);
    if (ncm_json_append_escaped(&buffer, text ? text : "") == 0 && buffer.data) {
        fwrite(buffer.data, 1, buffer.len, out);
    } else {
        fputs("\"\"", out);
    }
    ncm_buf_free(&buffer);
}

static void json_out_wide(FILE *out, const wchar_t *text)
{
    if (!text) {
        fputs("null", out);
        return;
    }
    char *utf8 = w2u(text);
    json_out_string(out, utf8);
    free(utf8);
}

static void json_out_string_or_null(FILE *out, const char *text)
{
    if (!text) {
        fputs("null", out);
        return;
    }
    json_out_string(out, text);
}

static void item_result_free(item_result *item)
{
    free((void *)item->message);
    item->message = NULL;
    free(item->output);
    item->output = NULL;
}

static void print_item_line(const item_result *item)
{
    char *source = w2u(item->source);
    char *output = item->output ? w2u(item->output) : NULL;
    const char *state = item->state;
    const char *message = item->message ? item->message : "";
    if (strcmp(state, "done") == 0) {
        if (!message[0] || strcmp(message, "已完成") == 0) {
            printf("[已完成] %s -> %s\n", source, output ? output : "");
        } else {
            printf("[已完成] %s -> %s（%s）\n", source, output ? output : "", message);
        }
    } else if (strcmp(state, "skipped") == 0) {
        printf("[已跳过] %s -> %s（目标文件已存在）\n", source, output ? output : "");
    } else if (strcmp(state, "planned") == 0) {
        printf("[计划] %s -> %s\n", source, output ? output : "");
    } else if (strcmp(state, "failed") == 0) {
        printf("[失败] %s：%s\n", source, message);
    } else if (strcmp(state, "unsupported") == 0) {
        printf("[不支持] %s：%s\n", source, message);
    } else if (strcmp(state, "cancelled") == 0) {
        printf("[已取消] %s\n", source);
    } else {
        printf("[%s] %s\n", state, source);
    }
    free(source);
    free(output);
}

static int finish_command(item_result *items, size_t count, const finish_summary *summary)
{
    size_t success = 0, skipped = 0, failed = 0, unsupported = 0, cancelled = 0, planned = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *state = items[i].state;
        if (strcmp(state, "done") == 0) success++;
        else if (strcmp(state, "skipped") == 0) skipped++;
        else if (strcmp(state, "failed") == 0) failed++;
        else if (strcmp(state, "unsupported") == 0) unsupported++;
        else if (strcmp(state, "cancelled") == 0) cancelled++;
        else if (strcmp(state, "planned") == 0) planned++;
    }
    if (g_cli.json) {
        printf("{\n");
        printf("  \"tool\": \"%s\",\n", TOOL_NAME);
        printf("  \"version\": \"%s\",\n", NCM_OUI_VERSION);
        printf("  \"command\": \"%s\",\n", summary->command);
        fputs("  \"output_dir\": ", stdout);
        json_out_wide(stdout, summary->output_dir);
        printf(",\n  \"dry_run\": %s,\n", summary->dry_run ? "true" : "false");
        printf("  \"cancelled\": %s,\n", (summary->cancelled || summary->interrupted) ? "true" : "false");
        printf("  \"total\": %zu,\n", count);
        printf("  \"success\": %zu,\n", success);
        printf("  \"skipped\": %zu,\n", skipped);
        printf("  \"failed\": %zu,\n", failed);
        printf("  \"unsupported\": %zu,\n", unsupported);
        printf("  \"planned\": %zu,\n", planned);
        printf("  \"duration_ms\": %llu,\n", summary->elapsed_ms);
        fputs("  \"playlist\": ", stdout);
        json_out_wide(stdout, summary->playlist);
        fputs(",\n  \"warning\": ", stdout);
        json_out_string_or_null(stdout, summary->warning);
        fputs(",\n  \"items\": [", stdout);
        if (count > 0) fputc('\n', stdout);
        for (size_t i = 0; i < count; ++i) {
            printf("    {\n      \"source\": ");
            json_out_wide(stdout, items[i].source);
            printf(",\n      \"state\": \"%s\",\n      \"output\": ", items[i].state);
            json_out_wide(stdout, items[i].output);
            fputs(",\n      \"message\": ", stdout);
            json_out_string(stdout, items[i].message ? items[i].message : "");
            printf("\n    }%s\n", i + 1 < count ? "," : "");
        }
        if (count > 0) fputs("  ", stdout);
        fputs("]\n}\n", stdout);
    } else {
        if (!g_cli.quiet) {
            for (size_t i = 0; i < count; ++i) print_item_line(&items[i]);
        }
        char *out_dir = w2u(summary->output_dir);
        printf("共 %zu 个文件：完成 %zu，跳过 %zu，失败 %zu，不支持 %zu", count, success, skipped,
               failed, unsupported);
        if (!summary->dry_run) printf("，耗时 %.2fs", (double)summary->elapsed_ms / 1000.0);
        if (!summary->dry_run) printf("；输出目录：%s", out_dir);
        fputc('\n', stdout);
        free(out_dir);
        if (cancelled > 0) printf("已取消 %zu 个任务\n", cancelled);
        if (summary->playlist) {
            char *pl = w2u(summary->playlist);
            printf("M3U8 已保存：%s\n", pl);
            free(pl);
        }
        if (summary->warning) print_warn("%s", summary->warning);
    }
    log_info("CLI %s 结束：完成 %zu，跳过 %zu，失败 %zu，不支持 %zu，耗时 %llums",
             summary->command, success, skipped, failed, unsupported, summary->elapsed_ms);
    if (summary->interrupted) return EXIT_INTERRUPTED;
    if (failed > 0 || unsupported > 0) return EXIT_PARTIAL_FAILURE;
    return EXIT_OK;
}

/* ================= convert 命令 ================= */

enum {
    F_TAGS = 0,
    F_COVER,
    F_REPLACE_EXISTING,
    F_SAVE_LYRICS,
    F_EMBED_LYRICS,
    F_TRANSLATION,
    F_ROMANIZATION,
    F_EXPORT_COVER,
    F_PLAYLIST,
    F_COUNT
};

typedef struct flag_map {
    const wchar_t *name;
    int field;
    int value;
} flag_map;

static const flag_map k_convert_flags[] = {
    {L"--tags", F_TAGS, 1},
    {L"--no-tags", F_TAGS, 0},
    {L"--cover", F_COVER, 1},
    {L"--no-cover", F_COVER, 0},
    {L"--replace-existing", F_REPLACE_EXISTING, 1},
    {L"--no-replace-existing", F_REPLACE_EXISTING, 0},
    {L"--save-lyrics", F_SAVE_LYRICS, 1},
    {L"--no-save-lyrics", F_SAVE_LYRICS, 0},
    {L"--embed-lyrics", F_EMBED_LYRICS, 1},
    {L"--no-embed-lyrics", F_EMBED_LYRICS, 0},
    {L"--translation", F_TRANSLATION, 1},
    {L"--no-translation", F_TRANSLATION, 0},
    {L"--romanization", F_ROMANIZATION, 1},
    {L"--no-romanization", F_ROMANIZATION, 0},
    {L"--export-cover", F_EXPORT_COVER, 1},
    {L"--no-export-cover", F_EXPORT_COVER, 0},
    {L"--playlist", F_PLAYLIST, 1},
    {L"--no-playlist", F_PLAYLIST, 0},
};

typedef struct convert_args {
    const wchar_t **paths;
    size_t path_count;
    size_t path_cap;
    const wchar_t *output;
    int threads;
    int layout;
    const char *tmpl_utf8;
    int name_format;
    int conflict;
    int source_cleanup;
    int flags[F_COUNT];
    int dry_run;
} convert_args;

static void convert_args_init(convert_args *args)
{
    memset(args, 0, sizeof(*args));
    args->layout = -1;
    args->name_format = -1;
    args->conflict = -1;
    args->source_cleanup = -1;
    for (int i = 0; i < F_COUNT; ++i) args->flags[i] = -1;
}

static void parse_convert_args(int argc, wchar_t **argv, convert_args *args)
{
    int i = 0;
    int end_of_options = 0;
    while (i < argc) {
        const wchar_t *arg = argv[i];
        if (!end_of_options && wcscmp(arg, L"--") == 0) {
            end_of_options = 1;
            i++;
            continue;
        }
        if (!end_of_options) {
            if (consume_global(argc, argv, &i)) continue;
            if (wcscmp(arg, L"-h") == 0 || wcscmp(arg, L"--help") == 0) {
                print_convert_help(stdout);
                exit(EXIT_OK);
            }
            const wchar_t *value = NULL;
            if (opt_take(argc, argv, &i, L"-o", &value) ||
                opt_take(argc, argv, &i, L"--output", &value)) {
                args->output = value;
                continue;
            }
            if (opt_take(argc, argv, &i, L"--threads", &value)) {
                char *text = w2u(value);
                char *end = NULL;
                long parsed = strtol(text, &end, 10);
                if (end == text || *end != 0 || parsed <= 0) {
                    print_error("--threads 需要正整数：%s", text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                args->threads = (int)parsed;
                continue;
            }
            if (opt_take(argc, argv, &i, L"--layout", &value)) {
                char *text = w2u(value);
                if (!parse_layout_arg(text, &args->layout)) {
                    print_error("未知目录结构：%s（可选 current|source|artist-album|playlist|custom）",
                                text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (opt_take(argc, argv, &i, L"--template", &value)) {
                args->tmpl_utf8 = ncm_wide_to_utf8(value);
                if (!args->tmpl_utf8) {
                    print_error("内存不足");
                    exit(EXIT_CONFIG);
                }
                continue;
            }
            if (opt_take(argc, argv, &i, L"--name-format", &value)) {
                char *text = w2u(value);
                if (!parse_name_format_arg(text, &args->name_format)) {
                    print_error("未知命名格式：%s（可选 title|title-artist|artist-title）", text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (opt_take(argc, argv, &i, L"--conflict", &value)) {
                char *text = w2u(value);
                if (!parse_conflict_arg(text, &args->conflict)) {
                    print_error("未知冲突策略：%s（可选 rename|skip|overwrite）", text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (opt_take(argc, argv, &i, L"--source-cleanup", &value)) {
                char *text = w2u(value);
                if (!parse_cleanup_arg(text, &args->source_cleanup)) {
                    print_error("未知原文件处理方式：%s（可选 keep|trash|delete）", text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (wcscmp(arg, L"--dry-run") == 0) {
                args->dry_run = 1;
                i++;
                continue;
            }
            int matched_flag = 0;
            for (size_t k = 0; k < sizeof(k_convert_flags) / sizeof(k_convert_flags[0]); ++k) {
                if (wcscmp(arg, k_convert_flags[k].name) == 0) {
                    args->flags[k_convert_flags[k].field] = k_convert_flags[k].value;
                    matched_flag = 1;
                    i++;
                    break;
                }
            }
            if (matched_flag) continue;
            if (arg[0] == L'-' && arg[1] != 0) {
                char *text = w2u(arg);
                print_error("未知选项：%s（使用 --help 查看用法）", text);
                free(text);
                exit(EXIT_USAGE);
            }
        }
        paths_push(&args->paths, &args->path_count, &args->path_cap, arg);
        i++;
    }
    if (args->path_count == 0) {
        print_error("缺少要转换的 .ncm 文件或目录（PATH...）");
        exit(EXIT_USAGE);
    }
}

static void apply_convert_options(const convert_args *args, ncm_options *opt)
{
    ncm_options_default(opt);
    if (args->layout >= 0) opt->layout = args->layout;
    if (args->tmpl_utf8) opt->template = args->tmpl_utf8;
    if (args->name_format >= 0) opt->name_format = args->name_format;
    if (args->conflict >= 0) opt->conflict = args->conflict;
    if (args->source_cleanup >= 0) opt->source_cleanup = args->source_cleanup;
    if (args->flags[F_TAGS] >= 0) opt->tags = args->flags[F_TAGS];
    if (args->flags[F_COVER] >= 0) opt->cover = args->flags[F_COVER];
    if (args->flags[F_REPLACE_EXISTING] >= 0) opt->replace_existing = args->flags[F_REPLACE_EXISTING];
    if (args->flags[F_SAVE_LYRICS] >= 0) opt->save_lyrics = args->flags[F_SAVE_LYRICS];
    if (args->flags[F_EMBED_LYRICS] >= 0) opt->embed_lyrics = args->flags[F_EMBED_LYRICS];
    if (args->flags[F_TRANSLATION] >= 0) opt->translation = args->flags[F_TRANSLATION];
    if (args->flags[F_ROMANIZATION] >= 0) opt->romanization = args->flags[F_ROMANIZATION];
    if (args->flags[F_EXPORT_COVER] >= 0) opt->export_cover = args->flags[F_EXPORT_COVER];
    if (args->flags[F_PLAYLIST] >= 0) opt->playlist = args->flags[F_PLAYLIST];
}

typedef struct planned_entry {
    const wchar_t *source;
    const wchar_t *input_root;
    int convertible;
    char *detail;
    unsigned long long task_id;
    unsigned index;
} planned_entry;

typedef struct task_slot {
    int have;
    ncm_row_state state;
    char *message;
    wchar_t *output;
} task_slot;

static int cmd_convert(int argc, wchar_t **argv)
{
    convert_args args;
    convert_args_init(&args);
    parse_convert_args(argc, argv, &args);
    log_open();
    unsigned long long started = GetTickCount64();

    ncm_options opt;
    apply_convert_options(&args, &opt);
    char validate_err[512] = {0};
    if (validate_options(&opt, validate_err, sizeof(validate_err)) != 0) {
        print_error("配置校验失败：%s", validate_err);
        log_error("配置校验失败：%s", validate_err);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }
    wchar_t *owned_output = NULL;
    const wchar_t *output_dir = args.output;
    if (!output_dir) {
        owned_output = default_output_dir();
        output_dir = owned_output;
    }
    if (!validate_inputs(args.paths, args.path_count)) {
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_USAGE;
    }

    ncm_file_list files;
    memset(&files, 0, sizeof(files));
    if (ncm_collect_files(args.paths, args.path_count, &files) != 0 || files.count == 0) {
        print_error("未找到 .ncm 文件");
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_NOTHING;
    }

    planned_entry *planned = (planned_entry *)calloc(files.count, sizeof(planned_entry));
    ncm_task *tasks = (ncm_task *)calloc(files.count, sizeof(ncm_task));
    if (!planned || !tasks) {
        print_error("内存不足");
        free(planned);
        free(tasks);
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }
    size_t task_count = 0;
    size_t index_counter = 0;
    for (size_t i = 0; i < files.count; ++i) {
        const wchar_t *source = files.items[i].source;
        const wchar_t *input_root = files.items[i].input_root;
        ncm_inspection insp;
        ncm_inspect(source, &insp);
        planned[i].source = source;
        planned[i].input_root = input_root;
        if (inspection_convertible(&insp)) {
            index_counter++;
            unsigned long long task_id = (unsigned long long)(task_count + 1);
            if (fill_task(source, input_root, task_id, (unsigned)index_counter,
                          &tasks[task_count]) != 0) {
                planned[i].convertible = 0;
                planned[i].detail = dup_utf8("无法读取元数据");
            } else {
                planned[i].convertible = 1;
                planned[i].task_id = task_id;
                planned[i].index = (unsigned)index_counter;
                task_count++;
            }
        } else {
            planned[i].convertible = 0;
            planned[i].detail = dup_utf8(insp.detail[0] ? insp.detail : "不可转换的 NCM 文件");
        }
        ncm_inspection_free(&insp);
    }
    log_info("扫描完成：共 %zu 个文件，可转换 %zu 个，不支持 %zu 个", files.count, task_count,
             files.count - task_count);
    {
        char *dir_utf8 = w2u(output_dir);
        log_info("CLI 开始转换：%zu 个输入来源下的 %zu 个 NCM 文件；输出目录：%s；并发：%s",
                 args.path_count, files.count, dir_utf8,
                 args.threads > 0 ? "指定线程数" : "默认");
        if (args.threads > 0) log_info("并发线程数：%d", args.threads);
        free(dir_utf8);
    }

    item_result *items = (item_result *)calloc(files.count, sizeof(item_result));
    if (!items) {
        print_error("内存不足");
        for (size_t i = 0; i < task_count; ++i) free_task(&tasks[i]);
        free(planned);
        free(tasks);
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }

    int exit_code = EXIT_OK;
    if (task_count == 0) {
        for (size_t i = 0; i < files.count; ++i) {
            items[i].source = planned[i].source;
            items[i].state = "unsupported";
            items[i].message = dup_utf8(planned[i].detail);
        }
        finish_summary summary;
        memset(&summary, 0, sizeof(summary));
        summary.command = "convert";
        summary.output_dir = output_dir;
        summary.dry_run = args.dry_run;
        summary.elapsed_ms = GetTickCount64() - started;
        exit_code = finish_command(items, files.count, &summary);
        for (size_t i = 0; i < files.count; ++i) {
            item_result_free(&items[i]);
            free(planned[i].detail);
        }
        free(items);
        free(planned);
        free(tasks);
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return exit_code;
    }

    if (args.dry_run) {
        for (size_t i = 0; i < files.count; ++i) {
            items[i].source = planned[i].source;
            if (!planned[i].convertible) {
                items[i].state = "unsupported";
                items[i].message = dup_utf8(planned[i].detail);
                continue;
            }
            const ncm_task *task = &tasks[planned[i].task_id - 1];
            ncm_plan_options plan_opts;
            plan_options_from(&opt, &plan_opts);
            ncm_plan_meta pmeta;
            plan_meta_from(&task->metadata, &pmeta);
            ncm_plan_context pctx;
            memset(&pctx, 0, sizeof(pctx));
            pctx.directory = output_dir;
            pctx.collection = "本地转换";
            pctx.index = task->index;
            pctx.source = task->source;
            pctx.input_root = task->input_root;
            wchar_t *desired = NULL;
            char plan_err[512] = {0};
            const char *format_hint =
                (task->audio_format && task->audio_format[0]) ? task->audio_format : "mp3";
            if (ncm_plan_path(&pctx, &pmeta, "", format_hint, &plan_opts, &desired, plan_err,
                              sizeof(plan_err)) == 0) {
                items[i].state = "planned";
                items[i].message = dup_utf8("");
                items[i].output = desired;
            } else {
                items[i].state = "failed";
                items[i].message = dup_utf8(plan_err[0] ? plan_err : "无法规划输出路径");
            }
        }
        finish_summary summary;
        memset(&summary, 0, sizeof(summary));
        summary.command = "convert";
        summary.output_dir = output_dir;
        summary.dry_run = 1;
        summary.elapsed_ms = GetTickCount64() - started;
        exit_code = finish_command(items, files.count, &summary);
        for (size_t i = 0; i < files.count; ++i) {
            item_result_free(&items[i]);
            free(planned[i].detail);
        }
        free(items);
        for (size_t i = 0; i < task_count; ++i) free_task(&tasks[i]);
        free(planned);
        free(tasks);
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return exit_code;
    }

    if (ensure_dir_wide(output_dir) != 0) {
        char *dir_utf8 = w2u(output_dir);
        print_error("无法创建输出目录：%s", dir_utf8);
        log_error("无法创建输出目录：%s", dir_utf8);
        free(dir_utf8);
        for (size_t i = 0; i < files.count; ++i) {
            item_result_free(&items[i]);
            free(planned[i].detail);
        }
        free(items);
        for (size_t i = 0; i < task_count; ++i) free_task(&tasks[i]);
        free(planned);
        free(tasks);
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }

    char session_err[512] = {0};
    ncm_session *session =
        ncm_session_start(tasks, task_count, output_dir, &opt, args.threads, session_err,
                          sizeof(session_err));
    if (!session) {
        print_error("无法启动转换会话：%s", session_err[0] ? session_err : "未知错误");
        log_error("无法启动转换会话：%s", session_err[0] ? session_err : "未知错误");
        for (size_t i = 0; i < files.count; ++i) {
            item_result_free(&items[i]);
            free(planned[i].detail);
        }
        free(items);
        for (size_t i = 0; i < task_count; ++i) free_task(&tasks[i]);
        free(planned);
        free(tasks);
        ncm_file_list_free(&files);
        free(owned_output);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }

    task_slot *slots = (task_slot *)calloc(task_count, sizeof(task_slot));
    wchar_t *playlist = NULL;
    char *warning = NULL;
    int cancelled_flag = 0;
    int interrupted = 0;
    size_t done_count = 0;
    for (;;) {
        ncm_event ev;
        memset(&ev, 0, sizeof(ev));
        int rc = ncm_session_poll(session, &ev, 100);
        if (rc == 1) {
            if (ev.type == NCM_EVENT_FINISHED && ev.id >= 1 && ev.id <= task_count) {
                task_slot *slot = &slots[ev.id - 1];
                slot->have = 1;
                slot->state = ev.state;
                slot->message = ev.message;
                ev.message = NULL;
                slot->output = ev.output;
                ev.output = NULL;
                done_count++;
                if (!g_cli.quiet) {
                    char *source = w2u(tasks[ev.id - 1].source);
                    if (g_cli.json) {
                        /* JSON 时进度仍写 stderr */
                    }
                    fprintf(stderr, "[%zu/%zu] %s %s\n", done_count, task_count,
                            row_state_label(slot->state), source);
                    free(source);
                }
                char *out_utf8 = slot->output ? w2u(slot->output) : ncm_strdup("");
                log_info("任务 %llu %s：%s -> %s", ev.id, row_state_key(slot->state),
                         slot->message ? slot->message : "", out_utf8);
                free(out_utf8);
            } else if (ev.type == NCM_EVENT_BATCH_DONE) {
                playlist = ev.playlist;
                ev.playlist = NULL;
                warning = ev.warning;
                ev.warning = NULL;
            } else if (ev.type == NCM_EVENT_STAGE && g_cli.verbose) {
                char *msg = ncm_strdup(ev.message ? ev.message : "");
                log_info("任务 %llu 阶段：%s", ev.id, msg);
                free(msg);
            }
            ncm_event_free(&ev);
        } else if (rc == -1) {
            break;
        } else if (!interrupted && InterlockedCompareExchange(&g_interrupt, 0, 0) != 0 &&
                   !cancelled_flag) {
            ncm_session_cancel(session);
            cancelled_flag = 1;
            interrupted = 1;
            fputs("\n收到中断信号，正在取消并清理临时文件…\n", stderr);
            log_info("收到中断信号，已请求取消");
        }
    }
    ncm_session_destroy(session);

    for (size_t i = 0; i < files.count; ++i) {
        items[i].source = planned[i].source;
        if (!planned[i].convertible) {
            items[i].state = "unsupported";
            items[i].message = dup_utf8(planned[i].detail);
            continue;
        }
        task_slot *slot = &slots[planned[i].task_id - 1];
        if (slot->have) {
            items[i].state = row_state_key(slot->state);
            items[i].message = dup_utf8(slot->message ? slot->message : "");
            items[i].output = slot->output;
            slot->output = NULL;
        } else if (cancelled_flag || interrupted) {
            items[i].state = "cancelled";
            items[i].message = dup_utf8("已取消");
        } else {
            items[i].state = "failed";
            items[i].message = dup_utf8("任务未执行");
        }
    }

    finish_summary summary;
    memset(&summary, 0, sizeof(summary));
    summary.command = "convert";
    summary.output_dir = output_dir;
    summary.dry_run = 0;
    summary.cancelled = cancelled_flag;
    summary.interrupted = interrupted;
    summary.playlist = playlist;
    summary.warning = warning;
    summary.elapsed_ms = GetTickCount64() - started;
    exit_code = finish_command(items, files.count, &summary);

    for (size_t i = 0; i < files.count; ++i) {
        item_result_free(&items[i]);
        free(planned[i].detail);
    }
    for (size_t i = 0; i < task_count; ++i) {
        free(slots[i].message);
        free(slots[i].output);
    }
    free(slots);
    free(items);
    free(playlist);
    free(warning);
    for (size_t i = 0; i < task_count; ++i) free_task(&tasks[i]);
    free(planned);
    free(tasks);
    ncm_file_list_free(&files);
    free(owned_output);
    free((void *)args.tmpl_utf8);
    free(args.paths);
    log_close();
    return exit_code;
}

/* ================= info 命令 ================= */

static int cmd_info(int argc, wchar_t **argv)
{
    const wchar_t **paths = NULL;
    size_t path_count = 0, path_cap = 0;
    int i = 0;
    int end_of_options = 0;
    while (i < argc) {
        const wchar_t *arg = argv[i];
        if (!end_of_options && wcscmp(arg, L"--") == 0) {
            end_of_options = 1;
            i++;
            continue;
        }
        if (!end_of_options) {
            if (consume_global(argc, argv, &i)) continue;
            if (wcscmp(arg, L"-h") == 0 || wcscmp(arg, L"--help") == 0) {
                print_info_help(stdout);
                exit(EXIT_OK);
            }
            if (arg[0] == L'-' && arg[1] != 0) {
                char *text = w2u(arg);
                print_error("未知选项：%s（使用 --help 查看用法）", text);
                free(text);
                exit(EXIT_USAGE);
            }
        }
        paths_push(&paths, &path_count, &path_cap, arg);
        i++;
    }
    if (path_count == 0) {
        print_error("缺少要查看的 .ncm 文件或目录（PATH...）");
        exit(EXIT_USAGE);
    }
    log_open();
    if (!validate_inputs(paths, path_count)) {
        free(paths);
        log_close();
        return EXIT_USAGE;
    }
    ncm_file_list files;
    memset(&files, 0, sizeof(files));
    if (ncm_collect_files(paths, path_count, &files) != 0 || files.count == 0) {
        print_error("未找到 .ncm 文件");
        ncm_file_list_free(&files);
        free(paths);
        log_close();
        return EXIT_NOTHING;
    }
    if (g_cli.json) {
        printf("{\n  \"tool\": \"%s\",\n  \"version\": \"%s\",\n  \"command\": \"info\",\n  \"total\": %zu,\n  \"items\": [",
               TOOL_NAME, NCM_OUI_VERSION, files.count);
        if (files.count > 0) fputc('\n', stdout);
    }
    for (size_t k = 0; k < files.count; ++k) {
        ncm_inspection insp;
        ncm_inspect(files.items[k].source, &insp);
        int convertible = inspection_convertible(&insp);
        const char *title = insp.has_metadata && insp.metadata.title ? insp.metadata.title : "";
        const char *artists = insp.has_metadata && insp.metadata.artists ? insp.metadata.artists : "";
        const char *album = insp.has_metadata && insp.metadata.album ? insp.metadata.album : "";
        if (g_cli.json) {
            fputs("    {\n      \"path\": ", stdout);
            json_out_wide(stdout, files.items[k].source);
            printf(",\n      \"profile\": \"%s\",\n      \"convertible\": %s,\n", profile_key(insp.profile),
                   convertible ? "true" : "false");
            fputs("      \"audio_format\": ", stdout);
            json_out_string(stdout, insp.audio_format);
            printf(",\n      \"audio_size\": %llu,\n", (unsigned long long)insp.audio_size);
            fputs("      \"cover_format\": ", stdout);
            json_out_string(stdout, insp.cover_format);
            printf(",\n      \"cover_size\": %llu,\n      \"source_size\": %llu,\n      \"title\": ",
                   (unsigned long long)insp.cover_size, (unsigned long long)insp.source_size);
            json_out_string(stdout, title);
            fputs(",\n      \"artists\": ", stdout);
            json_out_string(stdout, artists);
            fputs(",\n      \"album\": ", stdout);
            json_out_string(stdout, album);
            fputs(",\n      \"detail\": ", stdout);
            json_out_string(stdout, insp.detail);
            printf("\n    }%s\n", k + 1 < files.count ? "," : "");
        } else if (!g_cli.quiet) {
            char *source = w2u(files.items[k].source);
            char size_text[64];
            ncm_plan_format_bytes(insp.source_size, size_text, sizeof(size_text));
            printf("%s\n", source);
            printf("  容器: %s | 音频: %s | 封面: %s | 大小: %s\n", profile_key(insp.profile),
                   insp.audio_format, insp.cover_format, size_text);
            if (title[0] || artists[0] || album[0]) {
                printf("  标题: %s | 歌手: %s | 专辑: %s\n", title[0] ? title : "-",
                       artists[0] ? artists : "-", album[0] ? album : "-");
            }
            if (convertible) {
                printf("  可转换: 是\n");
            } else {
                printf("  可转换: 否（%s）\n", insp.detail[0] ? insp.detail : "不可转换");
            }
            free(source);
        }
        ncm_inspection_free(&insp);
    }
    if (g_cli.json) {
        if (files.count > 0) fputs("  ", stdout);
        printf("]\n}\n");
    } else if (g_cli.quiet) {
        printf("共 %zu 个文件\n", files.count);
    }
    ncm_file_list_free(&files);
    free(paths);
    log_close();
    return EXIT_OK;
}

/* ================= export-cover 命令 ================= */

typedef struct export_args {
    const wchar_t **paths;
    size_t path_count;
    size_t path_cap;
    const wchar_t *output;
    int layout;
    const char *tmpl_utf8;
    int name_format;
    int conflict;
} export_args;

static void parse_export_args(int argc, wchar_t **argv, export_args *args)
{
    memset(args, 0, sizeof(*args));
    args->layout = -1;
    args->name_format = -1;
    args->conflict = -1;
    int i = 0;
    int end_of_options = 0;
    while (i < argc) {
        const wchar_t *arg = argv[i];
        if (!end_of_options && wcscmp(arg, L"--") == 0) {
            end_of_options = 1;
            i++;
            continue;
        }
        if (!end_of_options) {
            if (consume_global(argc, argv, &i)) continue;
            if (wcscmp(arg, L"-h") == 0 || wcscmp(arg, L"--help") == 0) {
                print_export_help(stdout);
                exit(EXIT_OK);
            }
            const wchar_t *value = NULL;
            if (opt_take(argc, argv, &i, L"-o", &value) ||
                opt_take(argc, argv, &i, L"--output", &value)) {
                args->output = value;
                continue;
            }
            if (opt_take(argc, argv, &i, L"--layout", &value)) {
                char *text = w2u(value);
                if (!parse_layout_arg(text, &args->layout)) {
                    print_error("未知目录结构：%s（可选 current|source|artist-album|playlist|custom）",
                                text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (opt_take(argc, argv, &i, L"--template", &value)) {
                args->tmpl_utf8 = ncm_wide_to_utf8(value);
                if (!args->tmpl_utf8) {
                    print_error("内存不足");
                    exit(EXIT_CONFIG);
                }
                continue;
            }
            if (opt_take(argc, argv, &i, L"--name-format", &value)) {
                char *text = w2u(value);
                if (!parse_name_format_arg(text, &args->name_format)) {
                    print_error("未知命名格式：%s（可选 title|title-artist|artist-title）", text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (opt_take(argc, argv, &i, L"--conflict", &value)) {
                char *text = w2u(value);
                if (!parse_conflict_arg(text, &args->conflict)) {
                    print_error("未知冲突策略：%s（可选 rename|skip|overwrite）", text);
                    free(text);
                    exit(EXIT_USAGE);
                }
                free(text);
                continue;
            }
            if (arg[0] == L'-' && arg[1] != 0) {
                char *text = w2u(arg);
                print_error("未知选项：%s（使用 --help 查看用法）", text);
                free(text);
                exit(EXIT_USAGE);
            }
        }
        paths_push(&args->paths, &args->path_count, &args->path_cap, arg);
        i++;
    }
}

static int cmd_export_cover(int argc, wchar_t **argv)
{
    export_args args;
    parse_export_args(argc, argv, &args);
    log_open();
    unsigned long long started = GetTickCount64();
    if (!args.output || !args.output[0]) {
        print_error("导出封面必须指定输出目录（-o/--output DIR）");
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_USAGE;
    }
    if (args.path_count == 0) {
        print_error("缺少要导出封面的 .ncm 文件或目录（PATH...）");
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_USAGE;
    }
    ncm_options opt;
    ncm_options_default(&opt);
    if (args.layout >= 0) opt.layout = args.layout;
    if (args.tmpl_utf8) opt.template = args.tmpl_utf8;
    if (args.name_format >= 0) opt.name_format = args.name_format;
    if (args.conflict >= 0) opt.conflict = args.conflict;
    char validate_err[512] = {0};
    if (validate_options(&opt, validate_err, sizeof(validate_err)) != 0) {
        print_error("配置校验失败：%s", validate_err);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }
    if (!validate_inputs(args.paths, args.path_count)) {
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_USAGE;
    }
    ncm_file_list files;
    memset(&files, 0, sizeof(files));
    if (ncm_collect_files(args.paths, args.path_count, &files) != 0 || files.count == 0) {
        print_error("未找到 .ncm 文件");
        ncm_file_list_free(&files);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_NOTHING;
    }
    if (ensure_dir_wide(args.output) != 0) {
        char *dir_utf8 = w2u(args.output);
        print_error("无法创建封面输出目录：%s", dir_utf8);
        free(dir_utf8);
        ncm_file_list_free(&files);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }
    log_info("CLI 开始导出封面：%zu 个输入来源下的 %zu 个 NCM 文件", args.path_count,
             files.count);

    item_result *items = (item_result *)calloc(files.count, sizeof(item_result));
    if (!items) {
        print_error("内存不足");
        ncm_file_list_free(&files);
        free((void *)args.tmpl_utf8);
        free(args.paths);
        log_close();
        return EXIT_CONFIG;
    }
    size_t index_counter = 0;
    size_t failed_count = 0;
    int interrupted = 0;
    for (size_t i = 0; i < files.count; ++i) {
        items[i].source = files.items[i].source;
        ncm_inspection insp;
        ncm_inspect(files.items[i].source, &insp);
        int convertible = inspection_convertible(&insp);
        if (!convertible) {
            items[i].state = "unsupported";
            items[i].message = ncm_strdup(insp.detail[0] ? insp.detail : "不可转换的 NCM 文件");
            ncm_inspection_free(&insp);
            continue;
        }
        ncm_inspection_free(&insp);
        if (interrupted || InterlockedCompareExchange(&g_interrupt, 0, 0) != 0) {
            interrupted = 1;
            items[i].state = "cancelled";
            items[i].message = ncm_strdup("已取消");
            continue;
        }
        index_counter++;
        ncm_track_meta meta;
        char *fmt_holder = NULL;
        unsigned long long size_holder = 0;
        char meta_err[256] = {0};
        if (ncm_task_fill_meta(files.items[i].source, &fmt_holder, &size_holder, &meta, meta_err,
                               sizeof(meta_err)) != 0) {
            items[i].state = "failed";
            items[i].message = ncm_strdup(meta_err[0] ? meta_err : "无法读取元数据");
            free(fmt_holder);
            continue;
        }
        free(fmt_holder);
        wchar_t *out_path = NULL;
        char export_err[512] = {0};
        if (ncm_export_cover_only(files.items[i].source, &meta, &opt, args.output,
                                  (unsigned)index_counter, files.items[i].input_root, &out_path,
                                  export_err, sizeof(export_err)) == 0) {
            items[i].state = "done";
            items[i].message = ncm_strdup("封面已导出");
            items[i].output = out_path;
            char *out_utf8 = w2u(out_path);
            char *src_utf8 = w2u(files.items[i].source);
            log_info("封面已导出：%s -> %s", src_utf8, out_utf8);
            free(src_utf8);
            free(out_utf8);
        } else {
            items[i].state = "failed";
            items[i].message = ncm_strdup(export_err[0] ? export_err : "封面导出失败");
            failed_count++;
            log_error("导出封面失败：%s", items[i].message);
        }
        ncm_track_meta_free(&meta);
        if (!g_cli.quiet) {
            char *source = w2u(files.items[i].source);
            fprintf(stderr, "[%zu/%zu] %s %s\n", i + 1, files.count,
                    strcmp(items[i].state, "done") == 0 ? "已完成" : "失败", source);
            free(source);
        }
    }
    char warning_text[128] = {0};
    const char *warning = NULL;
    if (failed_count > 0) {
        snprintf(warning_text, sizeof(warning_text), "有 %zu 个封面导出失败", failed_count);
        warning = warning_text;
    }
    finish_summary summary;
    memset(&summary, 0, sizeof(summary));
    summary.command = "export-cover";
    summary.output_dir = args.output;
    summary.cancelled = interrupted != 0;
    summary.interrupted = interrupted;
    summary.warning = warning;
    summary.elapsed_ms = GetTickCount64() - started;
    int exit_code = finish_command(items, files.count, &summary);

    for (size_t i = 0; i < files.count; ++i) item_result_free(&items[i]);
    free(items);
    ncm_file_list_free(&files);
    free((void *)args.tmpl_utf8);
    free(args.paths);
    log_close();
    return exit_code;
}

/* ================= detect 命令 ================= */

static int cmd_detect(int argc, wchar_t **argv)
{
    int i = 0;
    while (i < argc) {
        const wchar_t *arg = argv[i];
        if (consume_global(argc, argv, &i)) continue;
        if (wcscmp(arg, L"-h") == 0 || wcscmp(arg, L"--help") == 0) {
            print_detect_help(stdout);
            exit(EXIT_OK);
        }
        char *text = w2u(arg);
        print_error("未知参数：%s", text);
        free(text);
        exit(EXIT_USAGE);
    }
    log_open();
    ncm_path_list list;
    ncm_path_list_init(&list);
    ncm_probe_detect(&list);
    if (g_cli.json) {
        printf("{\n  \"tool\": \"%s\",\n  \"version\": \"%s\",\n  \"command\": \"detect\",\n  \"directories\": [",
               TOOL_NAME, NCM_OUI_VERSION);
        if (list.count > 0) fputc('\n', stdout);
        for (size_t k = 0; k < list.count; ++k) {
            fputs("    ", stdout);
            json_out_wide(stdout, list.items[k]);
            printf("%s\n", k + 1 < list.count ? "," : "");
        }
        if (list.count > 0) fputs("  ", stdout);
        fputs("]\n}\n", stdout);
    } else if (list.count == 0) {
        print_warn("未检测到网易云音乐默认下载目录");
    } else {
        for (size_t k = 0; k < list.count; ++k) {
            char *path = w2u(list.items[k]);
            printf("%s\n", path);
            free(path);
        }
    }
    ncm_path_list_free(&list);
    log_close();
    return EXIT_OK;
}

/* ================= config 命令 ================= */

static void print_options_json(const ncm_options *opt, const wchar_t *output_dir)
{
    printf("  \"output_dir\": ");
    json_out_wide(stdout, output_dir);
    printf(",\n  \"options\": {\n");
    printf("    \"tags\": %s,\n", opt->tags ? "true" : "false");
    printf("    \"cover\": %s,\n", opt->cover ? "true" : "false");
    printf("    \"enrich\": %s,\n", opt->enrich ? "true" : "false");
    printf("    \"replace_existing\": %s,\n", opt->replace_existing ? "true" : "false");
    printf("    \"save_lyrics\": %s,\n", opt->save_lyrics ? "true" : "false");
    printf("    \"embed_lyrics\": %s,\n", opt->embed_lyrics ? "true" : "false");
    printf("    \"translation\": %s,\n", opt->translation ? "true" : "false");
    printf("    \"romanization\": %s,\n", opt->romanization ? "true" : "false");
    printf("    \"export_cover\": %s,\n", opt->export_cover ? "true" : "false");
    printf("    \"playlist\": %s,\n", opt->playlist ? "true" : "false");
    printf("    \"layout\": \"%s\",\n", layout_key(opt->layout));
    printf("    \"name_format\": \"%s\",\n", name_format_key(opt->name_format));
    printf("    \"conflict\": \"%s\",\n", conflict_key(opt->conflict));
    printf("    \"source_cleanup\": \"%s\",\n", cleanup_key(opt->source_cleanup));
    fputs("    \"template\": ", stdout);
    json_out_string(stdout, opt->template ? opt->template : "");
    fputs(",\n    \"cover_output_dir\": null\n  }", stdout);
}

static int cmd_config(int argc, wchar_t **argv)
{
    const wchar_t *sub = NULL;
    int i = 0;
    while (i < argc) {
        const wchar_t *arg = argv[i];
        if (consume_global(argc, argv, &i)) continue;
        if (wcscmp(arg, L"-h") == 0 || wcscmp(arg, L"--help") == 0) {
            print_config_help(stdout);
            exit(EXIT_OK);
        }
        if (!sub && arg[0] != L'-') {
            sub = arg;
            i++;
            continue;
        }
        char *text = w2u(arg);
        print_error("未知参数：%s（用法：config show | config path）", text);
        free(text);
        exit(EXIT_USAGE);
    }
    if (!sub) {
        print_error("缺少 config 子命令（show | path）");
        exit(EXIT_USAGE);
    }
    log_open();
    if (wcscmp(sub, L"show") == 0) {
        ncm_options opt;
        ncm_options_default(&opt);
        wchar_t *output_dir = default_output_dir();
        if (g_cli.json) {
            printf("{\n  \"tool\": \"%s\",\n  \"version\": \"%s\",\n  \"command\": \"config show\",\n  \"config_file\": null,\n",
                   TOOL_NAME, NCM_OUI_VERSION);
            print_options_json(&opt, output_dir);
            printf("\n}\n");
        } else {
            char *out_utf8 = w2u(output_dir);
            printf("配置文件: (无；CLI 不读取本地配置文件，使用内置默认 + 显式参数)\n");
            printf("输出目录: %s\n", out_utf8);
            printf("目录结构: %s | 命名格式: %s | 命名模板: %s\n", layout_label(opt.layout),
                   name_format_label(opt.name_format), opt.template ? opt.template : "");
            printf("同名文件: %s | 原文件处理: %s\n", conflict_label(opt.conflict),
                   cleanup_label(opt.source_cleanup));
            printf("标签: %s | 封面（写入音乐封面/内嵌）: %s | 覆盖已有标签: %s | 导出封面: %s | M3U8: %s\n",
                   opt.tags ? "开" : "关", opt.cover ? "开" : "关",
                   opt.replace_existing ? "开" : "关", opt.export_cover ? "开" : "关",
                   opt.playlist ? "开" : "关");
            printf("保存歌词: %s | 内嵌歌词: %s | 翻译: %s | 音译: %s | 封面保存目录: (未设置)\n",
                   opt.save_lyrics ? "开" : "关", opt.embed_lyrics ? "开" : "关",
                   opt.translation ? "开" : "关", opt.romanization ? "开" : "关");
            free(out_utf8);
        }
        free(output_dir);
        log_close();
        return EXIT_OK;
    }
    if (wcscmp(sub, L"path") == 0) {
        if (g_cli.json) {
            printf("{\n  \"tool\": \"%s\",\n  \"version\": \"%s\",\n  \"command\": \"config path\",\n  \"config_file\": null\n}\n",
                   TOOL_NAME, NCM_OUI_VERSION);
        } else {
            printf("CLI 不读取本地配置文件（无配置文件路径）\n");
        }
        log_close();
        return EXIT_OK;
    }
    char *text = w2u(sub);
    print_error("未知 config 子命令：%s（可选 show|path）", text);
    free(text);
    log_close();
    return EXIT_USAGE;
}

/* ================= 帮助文本 ================= */

static const char *k_exit_codes =
    "退出码：0 全部成功；1 存在失败或不支持项；2 参数/路径错误；3 无输入或无可用项；\n"
    "        4 输出目录/配置校验失败；130 用户中断（Ctrl+C）。\n";

static void print_usage(FILE *out)
{
    fputs("NCM-OUI-CLI " NCM_OUI_VERSION " - NCM OUI 命令行转换工具：解密并转换网易云音乐 .ncm 文件\n"
          "\n"
          "用法：\n"
          "  NCM-OUI-CLI <子命令> [参数...]\n"
          "\n"
          "子命令：\n"
          "  convert PATH...       转换 .ncm 文件或目录（目录递归）\n"
          "  info PATH...          仅读取并显示 .ncm 文件信息，不写任何文件\n"
          "  export-cover PATH...  仅导出封面（必须指定 -o/--output DIR）\n"
          "  detect                探测网易云音乐本地下载目录\n"
          "  config show|path      查看内置默认配置 / 说明 CLI 不读取本地配置\n"
          "\n"
          "全局参数：\n"
          "  --json                以 JSON 输出结果到 stdout（进度与日志仍走 stderr）\n"
          "  -q, --quiet           安静模式：不打印每项结果，仅输出汇总\n"
          "  -v, --verbose         详细模式：在 stderr 输出诊断信息\n"
          "  --log-file FILE       写入详尽日志文件\n"
          "  -h, --help            显示帮助；--version 显示版本\n"
          "\n"
          "说明：CLI 不读取本地配置文件；以内置默认配置为起点，仅显式参数覆盖对应项。\n"
          "      封面优先使用 NCM 内嵌封面；没有时自动联网获取网易云专辑封面（免登录）。\n",
          out);
    fputs(k_exit_codes, out);
}

static void print_convert_help(FILE *out)
{
    fputs("NCM-OUI-CLI convert - 转换 .ncm 文件或目录（目录递归）\n"
          "\n"
          "用法：NCM-OUI-CLI convert [参数...] PATH...\n"
          "\n"
          "参数：\n"
          "  -o, --output DIR             输出目录（缺省：系统音乐目录\\NCM Output）\n"
          "  --threads N                  并发线程数（默认最多 4 且不超过 CPU 核数）\n"
          "  --layout LAYOUT              current | source | artist-album | playlist | custom\n"
          "  --template TPL               命名模板（配合 --layout custom）\n"
          "  --name-format FORMAT         title | title-artist | artist-title\n"
          "  --conflict POLICY            rename | skip | overwrite\n"
          "  --source-cleanup MODE        keep | trash | delete\n"
          "  --tags / --no-tags           写入音乐标签（默认开）\n"
          "  --cover / --no-cover         写入音乐封面：内嵌到音频标签（默认开）\n"
          "  --replace-existing / --no-replace-existing  覆盖已有标签/封面/歌词（默认关）\n"
          "  --save-lyrics / --no-save-lyrics            保存 .lrc 歌词（默认关）\n"
          "  --embed-lyrics / --no-embed-lyrics          内嵌歌词（默认关）\n"
          "  --translation / --no-translation            歌词包含翻译（默认关）\n"
          "  --romanization / --no-romanization          歌词包含音译（默认关）\n"
          "  --export-cover / --no-export-cover          导出独立封面：额外另存图片，与音频同目录同主名（默认关）\n"
          "  --playlist / --no-playlist                  生成 M3U8 播放列表（默认关）\n"
          "  --dry-run                    仅规划输出路径，不实际转换\n"
          "  --json / -q / -v / --log-file FILE          同全局参数\n"
          "\n"
          "说明：封面优先使用 NCM 内嵌封面；没有时联网获取网易云专辑封面（免登录），\n"
          "      失败不中断转换，仅追加 WARN 警告。\n",
          out);
    fputs(k_exit_codes, out);
}

static void print_info_help(FILE *out)
{
    fputs("NCM-OUI-CLI info - 仅读取并显示 .ncm 文件信息，不写任何文件\n"
          "\n"
          "用法：NCM-OUI-CLI info [--json] [-q] PATH...\n",
          out);
    fputs(k_exit_codes, out);
}

static void print_export_help(FILE *out)
{
    fputs("NCM-OUI-CLI export-cover - 仅导出封面（不转换音频）\n"
          "\n"
          "用法：NCM-OUI-CLI export-cover -o <DIR> [参数...] PATH...\n"
          "\n"
          "参数：\n"
          "  -o, --output DIR             封面输出目录（必填；未指定则报错退出码 2）\n"
          "  --layout LAYOUT              current | source | artist-album | playlist | custom\n"
          "  --template TPL               命名模板（配合 --layout custom）\n"
          "  --name-format FORMAT         title | title-artist | artist-title\n"
          "  --conflict POLICY            rename | skip | overwrite\n"
          "  --json / -q / -v / --log-file FILE          同全局参数\n"
          "\n"
          "说明：优先导出 NCM 内嵌封面；没有时自动联网获取网易云专辑封面（免登录）。\n",
          out);
    fputs(k_exit_codes, out);
}

static void print_detect_help(FILE *out)
{
    fputs("NCM-OUI-CLI detect - 探测网易云音乐本地下载目录\n"
          "\n"
          "用法：NCM-OUI-CLI detect [--json]\n",
          out);
}

static void print_config_help(FILE *out)
{
    fputs("NCM-OUI-CLI config - 查看内置默认配置（CLI 不读写本地配置文件）\n"
          "\n"
          "用法：NCM-OUI-CLI config show [--json]\n"
          "      NCM-OUI-CLI config path [--json]\n",
          out);
}

/* ================= 入口 ================= */

static BOOL WINAPI ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        InterlockedExchange(&g_interrupt, 1);
        return TRUE;
    }
    return FALSE;
}

int wmain(int argc, wchar_t **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(ctrl_handler, TRUE);
    if (argc < 2) {
        print_usage(stderr);
        return EXIT_USAGE;
    }
    int i = 1;
    while (i < argc) {
        const wchar_t *arg = argv[i];
        if (consume_global(argc, argv, &i)) continue;
        if (wcscmp(arg, L"--help") == 0 || wcscmp(arg, L"-h") == 0) {
            print_usage(stdout);
            return EXIT_OK;
        }
        if (wcscmp(arg, L"--version") == 0 || wcscmp(arg, L"-V") == 0) {
            printf("%s %s\n", TOOL_NAME, NCM_OUI_VERSION);
            return EXIT_OK;
        }
        break;
    }
    if (i >= argc) {
        print_usage(stderr);
        return EXIT_USAGE;
    }
    const wchar_t *command = argv[i];
    wchar_t **rest = argv + i + 1;
    int rest_count = argc - i - 1;
    if (wcscmp(command, L"convert") == 0) return cmd_convert(rest_count, rest);
    if (wcscmp(command, L"info") == 0) return cmd_info(rest_count, rest);
    if (wcscmp(command, L"export-cover") == 0) return cmd_export_cover(rest_count, rest);
    if (wcscmp(command, L"detect") == 0) return cmd_detect(rest_count, rest);
    if (wcscmp(command, L"config") == 0) return cmd_config(rest_count, rest);
    if (wcscmp(command, L"help") == 0) {
        print_usage(stdout);
        return EXIT_OK;
    }
    {
        char *text = w2u(command);
        print_error("未知子命令：%s（使用 --help 查看用法）", text);
        free(text);
    }
    return EXIT_USAGE;
}
