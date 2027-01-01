#include "../../include/ncm_oui_core.h"

#include <process.h>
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
#include <shellapi.h>
#include <shlobj.h>

#include "../plan/ncm_plan.h"
#include "../util/ncm_util.h"

/* ================= 会话结构 ================= */

struct ncm_session {
    ncm_task *tasks;
    size_t count;
    wchar_t *output_dir;
    ncm_options options;
    char *template_copy;
    wchar_t *cover_dir_copy;
    volatile LONG cancel;
    volatile LONG next_index;
    CRITICAL_SECTION lock;
    HANDLE event_available;
    ncm_event *events;
    size_t q_head;
    size_t q_tail;
    size_t q_cap;
    wchar_t **outputs;
    size_t workers;
    HANDLE *threads;
    volatile LONG workers_done;
    int finished;
};

static wchar_t *wdup_core(const wchar_t *text)
{
    if (!text) return NULL;
    size_t len = wcslen(text);
    wchar_t *out = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (out) memcpy(out, text, (len + 1) * sizeof(wchar_t));
    return out;
}

static char *cdup_core(const char *text)
{
    return ncm_strdup(text ? text : "");
}

void ncm_event_free(ncm_event *event)
{
    if (!event) return;
    free(event->message);
    free(event->output);
    free(event->playlist);
    free(event->warning);
    memset(event, 0, sizeof(*event));
}

static void session_push(ncm_session *s, const ncm_event *event, int finish)
{
    EnterCriticalSection(&s->lock);
    size_t count = s->q_tail - s->q_head;
    if (count == s->q_cap) {
        size_t new_cap = s->q_cap ? s->q_cap * 2 : 64;
        ncm_event *next = (ncm_event *)malloc(new_cap * sizeof(ncm_event));
        if (next) {
            for (size_t i = 0; i < count; ++i) {
                next[i] = s->events[(s->q_head + i) % s->q_cap];
            }
            free(s->events);
            s->events = next;
            s->q_cap = new_cap;
            s->q_head = 0;
            s->q_tail = count;
        }
    }
    count = s->q_tail - s->q_head;
    if (count < s->q_cap) {
        s->events[s->q_tail % s->q_cap] = *event;
        s->q_tail++;
    }
    if (finish) s->finished = 1;
    SetEvent(s->event_available);
    LeaveCriticalSection(&s->lock);
}

/* ================= 源文件清理 ================= */

static void cleanup_source(const wchar_t *source, int policy, int *out_removed, char **out_note)
{
    *out_removed = 0;
    *out_note = NULL;
    if (policy == 0) return; /* keep */
    if (policy == 1) {       /* trash */
        size_t len = wcslen(source);
        wchar_t *from = (wchar_t *)malloc((len + 2) * sizeof(wchar_t));
        if (!from) {
            *out_note = ncm_strdup("系统不支持移入回收站，已保留原文件");
            return;
        }
        memcpy(from, source, len * sizeof(wchar_t));
        from[len] = 0;
        from[len + 1] = 0;
        SHFILEOPSTRUCTW op;
        memset(&op, 0, sizeof(op));
        op.wFunc = FO_DELETE;
        op.pFrom = from;
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
        int rc = SHFileOperationW(&op);
        free(from);
        if (rc == 0 && !op.fAnyOperationsAborted) {
            *out_removed = 1;
            *out_note = ncm_strdup("原文件已移入回收站");
            char *utf8 = ncm_wide_to_utf8(source);
            ncm_log_message(0, "原文件已移入回收站：%s", utf8 ? utf8 : "");
            free(utf8);
        } else {
            *out_note = ncm_strdup("系统不支持移入回收站，已保留原文件");
            char *utf8 = ncm_wide_to_utf8(source);
            ncm_log_message(1, "移入回收站失败，已保留原文件：%s", utf8 ? utf8 : "");
            free(utf8);
        }
    } else if (policy == 2) { /* delete */
        if (DeleteFileW(source)) {
            *out_removed = 1;
            *out_note = ncm_strdup("原文件已删除");
            char *utf8 = ncm_wide_to_utf8(source);
            ncm_log_message(0, "原文件已删除：%s", utf8 ? utf8 : "");
            free(utf8);
        } else {
            DWORD error = GetLastError();
            ncm_buf note;
            ncm_buf_init(&note);
            ncm_buf_printf(&note, "原文件未清理：错误码 %lu", (unsigned long)error);
            char *text = ncm_buf_cstr(&note);
            *out_note = text ? ncm_strdup(text) : ncm_strdup("原文件未清理");
            ncm_buf_free(&note);
            char *utf8 = ncm_wide_to_utf8(source);
            ncm_log_message(2, "清理原 NCM 文件失败：无法删除源文件：%s（错误码 %lu）",
                            utf8 ? utf8 : "", (unsigned long)error);
            free(utf8);
        }
    }
}

/* ================= 批量会话 ================= */

typedef struct worker_progress {
    ncm_session *session;
    unsigned long long id;
} worker_progress;

static void worker_progress_cb(int percent, void *user)
{
    worker_progress *ctx = (worker_progress *)user;
    ncm_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = NCM_EVENT_PROGRESS;
    ev.id = ctx->id;
    ev.percent = percent;
    session_push(ctx->session, &ev, 0);
}

static int worker_cancel_cb(void *user)
{
    ncm_session *s = (ncm_session *)user;
    return InterlockedCompareExchange(&s->cancel, 0, 0) != 0;
}

static void session_finalize(ncm_session *s)
{
    wchar_t *playlist = NULL;
    char *warning = NULL;
    int cancelled = InterlockedCompareExchange(&s->cancel, 0, 0) != 0;
    if (!cancelled && s->options.playlist) {
        ncm_playlist_entry *entries =
            (ncm_playlist_entry *)calloc(s->count ? s->count : 1, sizeof(ncm_playlist_entry));
        size_t n = 0;
        if (entries) {
            for (size_t i = 0; i < s->count; ++i) {
                if (!s->outputs[i]) continue;
                entries[n].path = s->outputs[i];
                entries[n].artist = s->tasks[i].metadata.artist;
                entries[n].title = s->tasks[i].metadata.title;
                entries[n].duration_ms = s->tasks[i].metadata.duration_ms;
                n++;
            }
            if (n > 0) {
                wchar_t *pl = NULL;
                char perr[512] = {0};
                if (ncm_plan_write_playlist(s->output_dir, "本地转换", entries, n,
                                            (ncm_conflict_policy)s->options.conflict, &pl, perr,
                                            sizeof(perr)) == 0) {
                    playlist = pl;
                    if (playlist) {
                        char *utf8 = ncm_wide_to_utf8(playlist);
                        ncm_log_message(0, "M3U8 已保存：%s", utf8 ? utf8 : "");
                        free(utf8);
                    }
                } else {
                    ncm_buf text;
                    ncm_buf_init(&text);
                    ncm_buf_printf(&text, "M3U8 未保存：%s", perr[0] ? perr : "未知错误");
                    char *msg = ncm_buf_cstr(&text);
                    warning = msg ? ncm_strdup(msg) : ncm_strdup("M3U8 未保存");
                    ncm_buf_free(&text);
                    ncm_log_message(2, "M3U8 播放列表保存失败：%s",
                                    perr[0] ? perr : "未知错误");
                }
            }
            free(entries);
        }
    }
    ncm_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = NCM_EVENT_BATCH_DONE;
    ev.playlist = playlist;
    ev.warning = warning;
    session_push(s, &ev, 1);
}

static unsigned __stdcall worker_proc(void *param)
{
    ncm_session *s = (ncm_session *)param;
    for (;;) {
        if (InterlockedCompareExchange(&s->cancel, 0, 0) != 0) break;
        LONG index = InterlockedIncrement(&s->next_index) - 1;
        if (index < 0 || (size_t)index >= s->count) break;
        ncm_task *task = &s->tasks[index];

        {
            ncm_event stage;
            memset(&stage, 0, sizeof(stage));
            stage.type = NCM_EVENT_STAGE;
            stage.id = task->id;
            stage.message = ncm_strdup("正在转换");
            session_push(s, &stage, 0);
        }

        ncm_result result;
        memset(&result, 0, sizeof(result));
        char err[512] = {0};
        worker_progress pctx;
        pctx.session = s;
        pctx.id = task->id;
        int rc = ncm_convert_one(task, &s->options, s->output_dir, worker_cancel_cb, s,
                                 worker_progress_cb, &pctx, &result, err, sizeof(err));
        if (rc == 0) {
            int removed = 0;
            char *note = NULL;
            int skipped = result.skipped;
            ncm_row_state state;
            ncm_buf message;
            ncm_buf_init(&message);
            if (skipped) {
                state = NCM_ROW_SKIPPED;
                ncm_buf_append_str(&message, "目标文件已存在");
                ncm_log_message(1, "跳过转换（目标文件已存在）：%u", task->index);
            } else {
                state = NCM_ROW_DONE;
                ncm_buf_append_str(&message, "已完成");
                for (size_t w = 0; w < result.warnings.count; ++w) {
                    ncm_buf_append_str(&message, w == 0 ? "；" : "；");
                    ncm_buf_append_str(&message, result.warnings.items[w]);
                }
                cleanup_source(task->source, s->options.source_cleanup, &removed, &note);
                if (note) {
                    ncm_buf_append_str(&message, "；");
                    ncm_buf_append_str(&message, note);
                    free(note);
                }
                if (s->outputs[index] == NULL && result.path) {
                    s->outputs[index] = wdup_core(result.path);
                }
                char *src_utf8 = ncm_wide_to_utf8(task->source);
                char *out_utf8 = result.path ? ncm_wide_to_utf8(result.path) : NULL;
                if (result.warnings.count == 0) {
                    ncm_log_message(0, "转换完成：%s -> %s", src_utf8 ? src_utf8 : "",
                                    out_utf8 ? out_utf8 : "");
                } else {
                    char *joined = ncm_buf_cstr(&message);
                    ncm_log_message(1, "转换完成但存在警告：%s -> %s；%s",
                                    src_utf8 ? src_utf8 : "", out_utf8 ? out_utf8 : "",
                                    joined ? joined : "");
                }
                free(src_utf8);
                free(out_utf8);
            }
            ncm_event finished;
            memset(&finished, 0, sizeof(finished));
            finished.type = NCM_EVENT_FINISHED;
            finished.id = task->id;
            finished.state = state;
            finished.source_removed = removed;
            finished.output = result.path ? wdup_core(result.path) : NULL;
            char *text = ncm_buf_cstr(&message);
            finished.message = ncm_strdup(text ? text : "");
            ncm_buf_free(&message);
            session_push(s, &finished, 0);
            ncm_result_free(&result);
        } else {
            int cancelled = InterlockedCompareExchange(&s->cancel, 0, 0) != 0 ||
                            strstr(err, "取消") != NULL;
            ncm_event finished;
            memset(&finished, 0, sizeof(finished));
            finished.type = NCM_EVENT_FINISHED;
            finished.id = task->id;
            if (cancelled) {
                finished.state = NCM_ROW_CANCELLED;
                finished.message = ncm_strdup("已取消");
                ncm_log_message(0, "转换已取消：任务 %u", task->index);
            } else {
                finished.state = NCM_ROW_FAILED;
                finished.message = ncm_strdup(err[0] ? err : "转换失败");
                char *src_utf8 = ncm_wide_to_utf8(task->source);
                ncm_log_message(2, "转换失败：%s（任务 %u）：%s", src_utf8 ? src_utf8 : "",
                                task->index, err[0] ? err : "未知错误");
                free(src_utf8);
            }
            session_push(s, &finished, 0);
        }
    }
    LONG done = InterlockedIncrement(&s->workers_done);
    if ((size_t)done == s->workers) session_finalize(s);
    return 0;
}

static void free_tasks(ncm_task *tasks, size_t count)
{
    if (!tasks) return;
    for (size_t i = 0; i < count; ++i) {
        free((void *)tasks[i].source);
        free((void *)tasks[i].input_root);
        free((void *)tasks[i].audio_format);
        ncm_track_meta_free(&tasks[i].metadata);
    }
    free(tasks);
}

ncm_session *ncm_session_start(const ncm_task *tasks, size_t count, const wchar_t *output_dir,
                               const ncm_options *options, int threads, char *err, size_t err_cap)
{
    if (!output_dir || !options || (count > 0 && !tasks)) {
        ncm_set_error(err, err_cap, "会话参数无效");
        return NULL;
    }
    ncm_session *s = (ncm_session *)calloc(1, sizeof(ncm_session));
    if (!s) {
        ncm_set_error(err, err_cap, "内存不足");
        return NULL;
    }
    InitializeCriticalSection(&s->lock);
    s->event_available = CreateEventW(NULL, FALSE, FALSE, NULL);
    s->output_dir = wdup_core(output_dir);
    s->options = *options;
    s->template_copy = ncm_strdup(options->template ? options->template
                                                    : "{artist}/{album}/{track} - {title}");
    s->options.template = s->template_copy;
    s->cover_dir_copy = options->cover_output_dir ? wdup_core(options->cover_output_dir) : NULL;
    s->options.cover_output_dir = s->cover_dir_copy;
    s->count = count;
    s->tasks = (ncm_task *)calloc(count ? count : 1, sizeof(ncm_task));
    s->outputs = (wchar_t **)calloc(count ? count : 1, sizeof(wchar_t *));
    if (!s->event_available || !s->output_dir || !s->template_copy || !s->tasks || !s->outputs) {
        ncm_session_destroy(s);
        ncm_set_error(err, err_cap, "内存不足");
        return NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        ncm_task *dst = &s->tasks[i];
        const ncm_task *src = &tasks[i];
        dst->id = src->id;
        dst->index = src->index;
        dst->audio_format = cdup_core(src->audio_format);
        dst->audio_size = src->audio_size;
        dst->source = wdup_core(src->source);
        dst->input_root = wdup_core(src->input_root);
        dst->metadata.song_id = src->metadata.song_id;
        dst->metadata.album_id = src->metadata.album_id;
        dst->metadata.title = cdup_core(src->metadata.title);
        dst->metadata.artist = cdup_core(src->metadata.artist);
        dst->metadata.album = cdup_core(src->metadata.album);
        dst->metadata.album_artist = cdup_core(src->metadata.album_artist);
        dst->metadata.year = cdup_core(src->metadata.year);
        dst->metadata.cover_url = cdup_core(src->metadata.cover_url);
        dst->metadata.track = src->metadata.track;
        dst->metadata.disc = src->metadata.disc;
        dst->metadata.duration_ms = src->metadata.duration_ms;
    }

    size_t workers;
    if (threads > 0) {
        workers = (size_t)threads;
    } else {
        DWORD cpu = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        if (cpu == 0) cpu = 4;
        workers = cpu < 4 ? (size_t)cpu : 4;
    }
    if (count == 0) workers = 1;
    else if (workers > count) workers = count;
    if (workers < 1) workers = 1;

    s->threads = (HANDLE *)calloc(workers, sizeof(HANDLE));
    if (!s->threads) {
        ncm_session_destroy(s);
        ncm_set_error(err, err_cap, "内存不足");
        return NULL;
    }
    size_t started = 0;
    for (size_t i = 0; i < workers; ++i) {
        uintptr_t handle = _beginthreadex(NULL, 0, worker_proc, s, 0, NULL);
        if (handle == 0) break;
        s->threads[started++] = (HANDLE)handle;
    }
    if (started == 0) {
        ncm_session_destroy(s);
        ncm_set_error(err, err_cap, "无法创建转换线程");
        return NULL;
    }
    s->workers = started;
    {
        char *dir_utf8 = ncm_wide_to_utf8(output_dir);
        ncm_log_message(0, "批量转换开始：共 %zu 个任务，并发线程 %zu 个，输出目录：%s", count,
                        s->workers, dir_utf8 ? dir_utf8 : "");
        free(dir_utf8);
    }
    return s;
}

int ncm_session_poll(ncm_session *session, ncm_event *out, int timeout_ms)
{
    if (!session || !out) return -1;
    ULONGLONG start = GetTickCount64();
    for (;;) {
        EnterCriticalSection(&session->lock);
        if (session->q_head != session->q_tail) {
            *out = session->events[session->q_head % session->q_cap];
            session->q_head++;
            LeaveCriticalSection(&session->lock);
            return 1;
        }
        if (session->finished) {
            LeaveCriticalSection(&session->lock);
            return -1;
        }
        LeaveCriticalSection(&session->lock);
        DWORD wait = INFINITE;
        if (timeout_ms >= 0) {
            ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= (ULONGLONG)timeout_ms) return 0;
            wait = (DWORD)((ULONGLONG)timeout_ms - elapsed);
        }
        DWORD rc = WaitForSingleObject(session->event_available, wait);
        if (rc == WAIT_TIMEOUT) {
            EnterCriticalSection(&session->lock);
            if (session->q_head != session->q_tail) {
                *out = session->events[session->q_head % session->q_cap];
                session->q_head++;
                LeaveCriticalSection(&session->lock);
                return 1;
            }
            int fin = session->finished;
            LeaveCriticalSection(&session->lock);
            return fin ? -1 : 0;
        }
    }
}

void ncm_session_cancel(ncm_session *session)
{
    if (session) InterlockedExchange(&session->cancel, 1);
}

void ncm_session_destroy(ncm_session *session)
{
    if (!session) return;
    InterlockedExchange(&session->cancel, 1);
    if (session->event_available) SetEvent(session->event_available);
    if (session->threads && session->workers > 0) {
        for (size_t i = 0; i < session->workers; ++i) {
            if (session->threads[i]) {
                WaitForSingleObject(session->threads[i], INFINITE);
                CloseHandle(session->threads[i]);
            }
        }
    }
    free(session->threads);
    if (session->events) {
        if (session->q_cap > 0) {
            for (size_t i = session->q_head; i < session->q_tail; ++i) {
                ncm_event *ev = &session->events[i % session->q_cap];
                ncm_event_free(ev);
            }
        }
        free(session->events);
    }
    if (session->outputs) {
        for (size_t i = 0; i < session->count; ++i) free(session->outputs[i]);
        free(session->outputs);
    }
    free_tasks(session->tasks, session->count);
    free(session->output_dir);
    free(session->template_copy);
    free(session->cover_dir_copy);
    if (session->event_available) CloseHandle(session->event_available);
    DeleteCriticalSection(&session->lock);
    free(session);
}

/* ================= 文件收集 ================= */

void ncm_file_list_free(ncm_file_list *list)
{
    if (!list) return;
    for (size_t i = 0; i < list->count; ++i) {
        free(list->items[i].source);
        free(list->items[i].input_root);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static int wide_is_dir_core(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static int wide_is_file_core(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static int is_ncm_name(const wchar_t *name)
{
    size_t len = wcslen(name);
    if (len < 4) return 0;
    const wchar_t *ext = name + len - 4;
    return ext[0] == L'.' &&
           (ext[1] == L'n' || ext[1] == L'N') &&
           (ext[2] == L'c' || ext[2] == L'C') &&
           (ext[3] == L'm' || ext[3] == L'M');
}

static wchar_t *normalize_dup(const wchar_t *path)
{
    return ncm_plan_normalize(path);
}

static size_t component_count(const wchar_t *path)
{
    size_t count = 0;
    int in_seg = 0;
    for (const wchar_t *p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            in_seg = 0;
        } else if (!in_seg) {
            in_seg = 1;
            count++;
        }
    }
    return count;
}

static int starts_with_root(const wchar_t *path, const wchar_t *root)
{
    size_t rlen = wcslen(root);
    while (rlen > 1 && (root[rlen - 1] == L'\\' || root[rlen - 1] == L'/')) rlen--;
    if (_wcsnicmp(path, root, rlen) != 0) return 0;
    return path[rlen] == 0 || path[rlen] == L'\\' || path[rlen] == L'/';
}

static wchar_t *parent_dir_core(const wchar_t *path)
{
    size_t len = wcslen(path);
    size_t cut = len;
    while (cut > 0 && path[cut - 1] != L'\\' && path[cut - 1] != L'/') cut--;
    while (cut > 1 && (path[cut - 1] == L'\\' || path[cut - 1] == L'/') &&
           !(cut == 3 && path[1] == L':')) {
        cut--;
    }
    if (cut == 0) cut = len;
    wchar_t *out = (wchar_t *)malloc((cut + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, path, cut * sizeof(wchar_t));
    out[cut] = 0;
    return out;
}

static wchar_t *join_path_core(const wchar_t *dir, const wchar_t *name)
{
    size_t dl = wcslen(dir), nl = wcslen(name);
    int sep = (dl > 0 && dir[dl - 1] != L'\\' && dir[dl - 1] != L'/');
    wchar_t *out = (wchar_t *)malloc((dl + (size_t)sep + nl + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    memcpy(out, dir, dl * sizeof(wchar_t));
    if (sep) out[dl] = L'\\';
    memcpy(out + dl + sep, name, (nl + 1) * sizeof(wchar_t));
    return out;
}

static int file_list_contains(const ncm_file_list *list, const wchar_t *path)
{
    for (size_t i = 0; i < list->count; ++i) {
        if (_wcsicmp(list->items[i].source, path) == 0) return 1;
    }
    return 0;
}

static void file_list_add(ncm_file_list *out, const wchar_t *path,
                          const wchar_t **input_roots, size_t root_count,
                          const wchar_t *fallback_root)
{
    if (file_list_contains(out, path)) return;
    wchar_t *input_root = NULL;
    for (size_t i = 0; i < root_count; ++i) {
        if (starts_with_root(path, input_roots[i])) {
            input_root = wdup_core(input_roots[i]);
            break;
        }
    }
    if (!input_root) input_root = parent_dir_core(path);
    if (!input_root) input_root = wdup_core(fallback_root ? fallback_root : L".");
    if (out->count == out->cap) {
        size_t cap = out->cap ? out->cap * 2 : 16;
        ncm_file_pair *next = (ncm_file_pair *)realloc(out->items, cap * sizeof(ncm_file_pair));
        if (!next) {
            free(input_root);
            return;
        }
        out->items = next;
        out->cap = cap;
    }
    out->items[out->count].source = wdup_core(path);
    out->items[out->count].input_root = input_root;
    if (out->items[out->count].source) out->count++;
}

static void walk_directory(ncm_file_list *out, const wchar_t *dir,
                           const wchar_t **input_roots, size_t root_count,
                           const wchar_t *fallback_root)
{
    wchar_t *pattern = join_path_core(dir, L"*");
    if (!pattern) return;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    free(pattern);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
        wchar_t *child = join_path_core(dir, data.cFileName);
        if (!child) continue;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                walk_directory(out, child, input_roots, root_count, fallback_root);
            }
        } else if (is_ncm_name(data.cFileName)) {
            file_list_add(out, child, input_roots, root_count, fallback_root);
        }
        free(child);
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

int ncm_collect_files(const wchar_t *const *roots, size_t root_count, ncm_file_list *out)
{
    if (out) {
        out->items = NULL;
        out->count = 0;
        out->cap = 0;
    }
    if (!out || (root_count > 0 && !roots)) return 0;

    /* 输入根目录集合：目录本身或其所在目录，按层级降序 */
    wchar_t **input_roots = (wchar_t **)calloc(root_count ? root_count : 1, sizeof(wchar_t *));
    size_t input_count = 0;
    if (!input_roots) return -1;
    for (size_t i = 0; i < root_count; ++i) {
        wchar_t *abs = normalize_dup(roots[i]);
        if (!abs) continue;
        wchar_t *root_dir = wide_is_dir_core(abs) ? wdup_core(abs) : parent_dir_core(abs);
        free(abs);
        if (!root_dir) continue;
        int duplicate = 0;
        for (size_t k = 0; k < input_count; ++k) {
            if (_wcsicmp(input_roots[k], root_dir) == 0) {
                duplicate = 1;
                break;
            }
        }
        if (duplicate) {
            free(root_dir);
        } else {
            input_roots[input_count++] = root_dir;
        }
    }
    /* 插入排序：层级高者在前 */
    for (size_t i = 1; i < input_count; ++i) {
        wchar_t *key = input_roots[i];
        size_t kc = component_count(key);
        size_t j = i;
        while (j > 0 && component_count(input_roots[j - 1]) < kc) {
            input_roots[j] = input_roots[j - 1];
            j--;
        }
        input_roots[j] = key;
    }

    for (size_t i = 0; i < root_count; ++i) {
        wchar_t *abs = normalize_dup(roots[i]);
        if (!abs) continue;
        if (wide_is_dir_core(abs)) {
            walk_directory(out, abs, (const wchar_t **)input_roots, input_count, abs);
        } else if (wide_is_file_core(abs)) {
            const wchar_t *name = abs;
            for (const wchar_t *p = abs; *p; ++p) {
                if (*p == L'\\' || *p == L'/') name = p + 1;
            }
            if (is_ncm_name(name)) {
                file_list_add(out, abs, (const wchar_t **)input_roots, input_count, abs);
            }
        }
        free(abs);
    }
    for (size_t i = 0; i < input_count; ++i) free(input_roots[i]);
    free(input_roots);
    return 0;
}
