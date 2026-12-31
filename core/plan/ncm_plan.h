#ifndef NCM_PLAN_H
#define NCM_PLAN_H

#include <stddef.h>
#include <stdint.h>

#include "../util/ncm_util.h"

/* 输出路径规划、文件名清洗、冲突处理、附加文件与 M3U8。
 * 路径参数统一使用 UTF-16 宽字符串（Windows 原生路径），文本字段使用 UTF-8。
 */

typedef enum ncm_layout {
    NCM_LAYOUT_CURRENT = 0,      /* 保持现状（输出到根目录，使用命名格式） */
    NCM_LAYOUT_SOURCE = 1,       /* 保留输入目录结构 */
    NCM_LAYOUT_ARTIST_ALBUM = 2, /* 按歌手 / 专辑整理 */
    NCM_LAYOUT_PLAYLIST = 3,     /* 按歌单整理（旧配置兼容） */
    NCM_LAYOUT_CUSTOM = 4        /* 自定义模板 */
} ncm_layout;

typedef enum ncm_name_format {
    NCM_NAME_TITLE = 0,
    NCM_NAME_TITLE_ARTIST = 1,
    NCM_NAME_ARTIST_TITLE = 2
} ncm_name_format;

typedef enum ncm_conflict_policy {
    NCM_CONFLICT_RENAME = 0,
    NCM_CONFLICT_SKIP = 1,
    NCM_CONFLICT_OVERWRITE = 2
} ncm_conflict_policy;

typedef enum ncm_source_cleanup {
    NCM_SOURCE_KEEP = 0,
    NCM_SOURCE_TRASH = 1,
    NCM_SOURCE_DELETE = 2
} ncm_source_cleanup;

typedef struct ncm_plan_meta {
    unsigned long long song_id;
    const char *title;        /* 原始标题（空时由 song_id / "audio" 回退） */
    const char *artist;       /* 多歌手显示串，例如 "A / B" */
    const char *album;
    const char *album_artist; /* 可空 */
    unsigned track;           /* 0 表示无 */
    unsigned disc;
    unsigned long long duration_ms;
} ncm_plan_meta;

typedef struct ncm_plan_context {
    const wchar_t *directory;   /* 输出根目录（绝对或相对均可，内部规范化为绝对路径） */
    const char *collection;     /* 歌单名（UTF-8，可空） */
    unsigned index;             /* 1 起始序号 */
    const wchar_t *source;      /* 源文件路径（Source 布局使用，可空） */
    const wchar_t *input_root;  /* 输入根目录（Source 布局使用，可空） */
} ncm_plan_context;

typedef struct ncm_plan_options {
    ncm_layout layout;
    ncm_name_format name_format;
    ncm_conflict_policy conflict;
    ncm_source_cleanup source_cleanup;
    const char *template;       /* UTF-8 命名模板 */
} ncm_plan_options;

/* 默认配置（与 Rust 版 Options::default 对齐） */
void ncm_plan_options_default(ncm_plan_options *options);

int ncm_plan_validate(const ncm_plan_options *options, char *err, size_t err_cap);

/* 规划输出路径：成功返回 0，*out_path 为 malloc 的宽字符串，调用方 ncm_plan_free 释放 */
int ncm_plan_path(const ncm_plan_context *ctx, const ncm_plan_meta *meta, const char *quality,
                  const char *format, const ncm_plan_options *options, wchar_t **out_path,
                  char *err, size_t err_cap);
void ncm_plan_free(void *ptr);

/* 文件名清洗（UTF-8 输入输出，返回 malloc 字符串） */
char *ncm_plan_safe_name(const char *value);
/* 宽字符版本（内部与路径规划使用） */
wchar_t *ncm_plan_safe_name_wide(const wchar_t *value);

/* 冲突重命名：desired 已存在时生成 "名称 (n).扩展名"；suffix=0 时返回副本 */
wchar_t *ncm_plan_numbered(const wchar_t *desired, unsigned suffix);
/* 伴随文件路径：把音频扩展名替换为 extension（如 ".lrc"） */
wchar_t *ncm_plan_companion(const wchar_t *audio, const char *extension);

typedef int (*ncm_cancel_fn)(void *user);

/* 原子提交：temporary 移动到 desired；按冲突策略处理已有文件与 companions（如 ".lrc"） */
int ncm_plan_commit(const wchar_t *temporary, const wchar_t *desired, ncm_conflict_policy policy,
                    const char *const *companions, size_t companion_count, wchar_t **out_path,
                    int *out_skipped, ncm_cancel_fn cancelled, void *cancel_user, char *err,
                    size_t err_cap);

/* 写入附加文件（.lrc / 封面导出图）：内容相同则视为成功；冲突策略非覆盖时拒绝覆盖不同内容 */
int ncm_plan_write_additional(const wchar_t *target, const uint8_t *bytes, size_t len,
                              ncm_conflict_policy policy, wchar_t **out_path, char *err,
                              size_t err_cap);

typedef struct ncm_playlist_entry {
    const wchar_t *path;
    const char *artist;
    const char *title;
    unsigned long long duration_ms;
} ncm_playlist_entry;

/* 生成 M3U8 歌单；没有可用条目时返回 0 且 *out_path = NULL */
int ncm_plan_write_playlist(const wchar_t *directory, const char *name,
                            const ncm_playlist_entry *entries, size_t count,
                            ncm_conflict_policy policy, wchar_t **out_path, char *err,
                            size_t err_cap);

/* 检查目标目录剩余空间（audio_bytes=0 跳过）；rewrite 时要求 2 倍 + 16MB 余量 */
int ncm_plan_check_space(const wchar_t *directory, uint64_t audio_bytes, int rewrite, char *err,
                         size_t err_cap);

/* 临时文件路径：目录\前缀<pid>-<纳秒>扩展名 */
wchar_t *ncm_plan_temp_path(const wchar_t *directory, const char *prefix, const char *extension);

/* 字节数格式化："1.5 MB" / "12.3 KB" / "512 B" */
void ncm_plan_format_bytes(uint64_t bytes, char *out, size_t cap);

/* 规范化路径（内部使用） */
wchar_t *ncm_plan_normalize(const wchar_t *path);

#endif /* NCM_PLAN_H */
