#ifndef NCM_OUI_CORE_H
#define NCM_OUI_CORE_H

/* NCM OUI 核心库对外 C API（供 CLI / GUI / DLL 使用）。
 * 约定：
 *  - 路径使用 UTF-16 宽字符串（Windows 原生），文本字段与提示使用 UTF-8；
 *  - 字符串参数在调用期间有效即可（会话 API 内部会深拷贝任务与选项）；
 *  - 返回的字符串/缓冲区均通过对应 free 函数释放；
 *  - 封面：优先使用 NCM 内嵌封面，没有时自动联网获取网易云专辑封面（免登录）。
 */

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#if defined(_WIN32)
#if defined(NCM_OUI_BUILD_DLL)
#define NCM_OUI_API __declspec(dllexport)
#elif defined(NCM_OUI_USE_DLL)
#define NCM_OUI_API __declspec(dllimport)
#else
#define NCM_OUI_API
#endif
#else
#define NCM_OUI_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define NCM_OUI_VERSION "0.2.3"

/* ---------------- 基础类型 ---------------- */

#ifndef NCM_WARNINGS_LIST_DEFINED
#define NCM_WARNINGS_LIST_DEFINED
typedef struct ncm_warnings_list {
    char **items;
    size_t count;
    size_t cap;
} ncm_warnings_list;
#endif

NCM_OUI_API void ncm_warnings_list_free(ncm_warnings_list *warnings);

#ifndef NCM_LOG_CB_DEFINED
#define NCM_LOG_CB_DEFINED
/* 日志回调：level 0=info 1=warn 2=error；message 为 UTF-8 且仅在回调期间有效 */
typedef void (*ncm_log_cb)(int level, const char *message, void *user);
#endif
NCM_OUI_API void ncm_set_log_callback(ncm_log_cb callback, void *user);

/* ---------------- 选项（内置默认 + 显式覆盖） ---------------- */

typedef struct ncm_options {
    int tags;             /* 写入音乐标签（默认 1） */
    int cover;            /* 写入音乐封面：内嵌到音频标签（默认 1） */
    int enrich;           /* 保留字段（默认 0） */
    int replace_existing; /* 覆盖已有标签/封面/歌词（默认 0） */
    int save_lyrics;      /* 保存 .lrc（默认 0） */
    int embed_lyrics;     /* 内嵌歌词（默认 0） */
    int translation;      /* 合并译文（默认 0） */
    int romanization;     /* 合并音译（默认 0） */
    int export_cover;     /* 导出独立封面：额外另存图片，转换时跟随音频输出路径（默认 0） */
    int playlist;         /* 生成 M3U8（默认 0） */
    int layout;           /* ncm_layout：0=current 1=source 2=artist_album 3=playlist 4=custom */
    int name_format;      /* 0=title 1=title-artist 2=artist-title */
    int conflict;         /* 0=rename 1=skip 2=overwrite */
    int source_cleanup;   /* 0=keep 1=trash 2=delete */
    const char *template; /* 命名模板（UTF-8）；NULL 使用默认 "{artist}/{album}/{track} - {title}" */
    const wchar_t *cover_output_dir; /* 保留字段（独立导出封面目录）；默认 NULL */
} ncm_options;

NCM_OUI_API void ncm_options_default(ncm_options *options);

/* ---------------- 任务与元数据 ---------------- */

typedef struct ncm_track_meta {
    unsigned long long song_id;
    unsigned long long album_id;
    char *title;
    char *artist;       /* 多歌手以 " / " 连接 */
    char *album;
    char *album_artist; /* 可空字符串 */
    char *year;         /* 可空字符串 */
    char *cover_url;    /* 在线封面地址（来自元数据 albumPic，可空字符串） */
    unsigned track;     /* 0 表示无 */
    unsigned disc;
    unsigned long long duration_ms;
} ncm_track_meta;

NCM_OUI_API void ncm_track_meta_free(ncm_track_meta *meta);

typedef struct ncm_task {
    unsigned long long id;
    unsigned index; /* 1 起始序号 */
    const wchar_t *source;
    const wchar_t *input_root;
    const char *audio_format; /* 可选；空时由转换时识别 */
    unsigned long long audio_size;
    ncm_track_meta metadata;
} ncm_task;

/* 读取 .ncm 并填充任务元数据（供批量会话 / 单文件接口构造 ncm_task）。
 * 成功返回 0；失败返回 -1 并在 err 中说明原因（此时 out_meta 仍为可安全释放的空元数据）。 */
NCM_OUI_API int ncm_task_fill_meta(const wchar_t *source, char **out_format,
                                   unsigned long long *out_audio_size, ncm_track_meta *out_meta,
                                   char *err, size_t err_cap);

/* ---------------- 单文件转换 ---------------- */

typedef struct ncm_result {
    wchar_t *path;
    unsigned long long audio_bytes;
    int skipped;
    char *format;
    ncm_warnings_list warnings;
} ncm_result;

NCM_OUI_API void ncm_result_free(ncm_result *result);

typedef int (*ncm_cancel_check)(void *user);
typedef void (*ncm_progress_cb)(int percent, void *user);

/* 转换单个文件；成功返回 0 并填充 out，失败返回 -1 并写 err */
NCM_OUI_API int ncm_convert_one(const ncm_task *task, const ncm_options *options,
                                const wchar_t *output_directory, ncm_cancel_check cancelled,
                                void *cancel_user, ncm_progress_cb progress, void *progress_user,
                                ncm_result *out, char *err, size_t err_cap);

/* 单文件便捷转换：自动读取源 NCM 元数据并以源文件所在目录为输入根、序号 1 调用转换；
 * 成功返回 0 并填充 out，失败返回 -1 并写 err */
NCM_OUI_API int ncm_convert_file(const wchar_t *source, const wchar_t *output_directory,
                                 const ncm_options *options, ncm_result *out, char *err,
                                 size_t err_cap);

/* 仅导出封面（独立「导出封面」操作）：必须提供非空 output_directory；
 * 无内嵌封面时自动联网获取，失败返回 -1。成功返回 0 并返回输出路径（调用方 free） */
NCM_OUI_API int ncm_export_cover_only(const wchar_t *source, const ncm_track_meta *metadata,
                                      const ncm_options *options,
                                      const wchar_t *output_directory, unsigned index,
                                      const wchar_t *input_root, wchar_t **out_path, char *err,
                                      size_t err_cap);

/* ---------------- 扫描 ---------------- */

typedef struct ncm_file_pair {
    wchar_t *source;
    wchar_t *input_root;
} ncm_file_pair;

typedef struct ncm_file_list {
    ncm_file_pair *items;
    size_t count;
    size_t cap;
} ncm_file_list;

NCM_OUI_API void ncm_file_list_free(ncm_file_list *list);

/* 收集给定路径（文件或目录递归）下的 .ncm 文件；返回 0 */
NCM_OUI_API int ncm_collect_files(const wchar_t *const *roots, size_t root_count,
                                  ncm_file_list *out);

/* ---------------- 批量转换会话（线程池 + 事件） ---------------- */

typedef enum ncm_row_state {
    NCM_ROW_DONE = 1,
    NCM_ROW_SKIPPED = 2,
    NCM_ROW_FAILED = 3,
    NCM_ROW_CANCELLED = 4
} ncm_row_state;

typedef enum ncm_event_type {
    NCM_EVENT_STAGE = 1,
    NCM_EVENT_PROGRESS = 2,
    NCM_EVENT_FINISHED = 3,
    NCM_EVENT_BATCH_DONE = 4
} ncm_event_type;

typedef struct ncm_event {
    int type;                /* ncm_event_type */
    unsigned long long id;   /* STAGE/PROGRESS/FINISHED：任务 id */
    int percent;             /* PROGRESS */
    ncm_row_state state;     /* FINISHED */
    int source_removed;      /* FINISHED：源文件是否被清理 */
    char *message;           /* STAGE/FINISHED（UTF-8，malloc） */
    wchar_t *output;         /* FINISHED：输出路径（malloc，可空） */
    wchar_t *playlist;       /* BATCH_DONE：M3U8 路径（malloc，可空） */
    char *warning;           /* BATCH_DONE：警告（malloc，可空） */
} ncm_event;

NCM_OUI_API void ncm_event_free(ncm_event *event);

typedef struct ncm_session ncm_session;

/* threads <= 0 使用默认策略（最多 4 且不超过 CPU 核数） */
NCM_OUI_API ncm_session *ncm_session_start(const ncm_task *tasks, size_t count,
                                           const wchar_t *output_dir, const ncm_options *options,
                                           int threads, char *err, size_t err_cap);
/* 轮询事件：1=读取到事件；0=超时；-1=会话已结束且无更多事件 */
NCM_OUI_API int ncm_session_poll(ncm_session *session, ncm_event *out, int timeout_ms);
NCM_OUI_API void ncm_session_cancel(ncm_session *session);
NCM_OUI_API void ncm_session_destroy(ncm_session *session);

/* ---------------- 通用 ---------------- */

NCM_OUI_API void ncm_free(void *ptr);

#ifdef __cplusplus
}
#endif

#endif /* NCM_OUI_CORE_H */
