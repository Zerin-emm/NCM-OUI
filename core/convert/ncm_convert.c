#include "../../include/ncm_oui_core.h"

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

#include "../cover/ncm_cover.h"
#include "../json/ncm_json.h"
#include "../lyrics/ncm_lyrics.h"
#include "../ncm/ncm.h"
#include "../plan/ncm_plan.h"
#include "../tag/ncm_tag.h"
#include "../util/ncm_util.h"
#include "ncm_task_meta.h"

/* ================= 公共辅助 ================= */

void ncm_free(void *ptr)
{
    free(ptr);
}

void ncm_warnings_list_free(ncm_warnings_list *warnings)
{
    if (!warnings) return;
    for (size_t i = 0; i < warnings->count; ++i) free(warnings->items[i]);
    free(warnings->items);
    warnings->items = NULL;
    warnings->count = 0;
    warnings->cap = 0;
}

void ncm_result_free(ncm_result *result)
{
    if (!result) return;
    free(result->path);
    free(result->format);
    ncm_warnings_list_free(&result->warnings);
    memset(result, 0, sizeof(*result));
}

void ncm_track_meta_free(ncm_track_meta *meta)
{
    if (!meta) return;
    free(meta->title);
    free(meta->artist);
    free(meta->album);
    free(meta->album_artist);
    free(meta->year);
    free(meta->cover_url);
    memset(meta, 0, sizeof(*meta));
}

void ncm_options_default(ncm_options *options)
{
    if (!options) return;
    memset(options, 0, sizeof(*options));
    options->tags = 1;
    options->cover = 1;
    options->layout = 0;      /* current */
    options->name_format = 1; /* title-artist */
    options->conflict = 0;    /* rename */
    options->source_cleanup = 0; /* keep */
    options->template = "{artist}/{album}/{track} - {title}";
}

/* ================= 内部辅助 ================= */

static int wide_is_file(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static int ensure_dir_wide(const wchar_t *path)
{
    if (!path || !*path) return 0;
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

static wchar_t *parent_dir_of(const wchar_t *path)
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

static char *file_name_utf8(const wchar_t *path)
{
    const wchar_t *name = path;
    for (const wchar_t *p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') name = p + 1;
    }
    char *utf8 = ncm_wide_to_utf8(name);
    return utf8 ? utf8 : ncm_strdup("");
}

static const char *cover_extension_for(const char *format)
{
    if (!format) return "";
    if (strcmp(format, "png") == 0) return ".png";
    if (strcmp(format, "jpeg") == 0) return ".jpg";
    if (strcmp(format, "gif") == 0) return ".gif";
    if (strcmp(format, "bmp") == 0) return ".bmp";
    if (strcmp(format, "webp") == 0) return ".webp";
    return "";
}

static const char *cover_mime_for(const char *format)
{
    if (!format) return NULL;
    if (strcmp(format, "png") == 0) return "image/png";
    if (strcmp(format, "jpeg") == 0) return "image/jpeg";
    if (strcmp(format, "gif") == 0) return "image/gif";
    if (strcmp(format, "bmp") == 0) return "image/bmp";
    return NULL;
}

static int blank_utf8(const char *text)
{
    if (!text) return 1;
    for (const char *p = text; *p; ++p) {
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return 0;
    }
    return 1;
}

/* ================= NCM 元数据 -> 转换元数据 ================= */

static unsigned first_positive_u64(const ncm_json *root, const char *key1, const char *key2)
{
    unsigned long long value = ncm_json_u64(ncm_json_get(root, key1));
    if (value == 0) value = ncm_json_u64(ncm_json_get(root, key2));
    if (value == 0 || value > 0xFFFFFFFFull) return 0;
    return (unsigned)value;
}

static char *join_artist_field(const ncm_json *value, const char *separator)
{
    ncm_buf joined;
    ncm_buf_init(&joined);
    if (value && value->type == NCM_JSON_ARRAY) {
        int first = 1;
        for (size_t i = 0; i < value->count; ++i) {
            const ncm_json *item = value->items[i];
            const char *name = NULL;
            char *owned = NULL;
            if (item->type == NCM_JSON_ARRAY && item->count > 0) {
                if (item->items[0]->type == NCM_JSON_STRING) {
                    name = item->items[0]->string;
                } else {
                    owned = ncm_json_text(item->items[0]);
                    name = owned;
                }
            } else if (item->type == NCM_JSON_STRING) {
                name = item->string;
            } else if (item->type == NCM_JSON_OBJECT) {
                const ncm_json *n = ncm_json_get(item, "name");
                if (n && n->type == NCM_JSON_STRING) name = n->string;
            }
            if (name && !blank_utf8(name)) {
                if (!first) ncm_buf_append_str(&joined, separator);
                ncm_buf_append_str(&joined, name);
                first = 0;
            }
            free(owned);
        }
    } else if (value && value->type == NCM_JSON_STRING) {
        if (!blank_utf8(value->string)) ncm_buf_append_str(&joined, value->string);
    }
    char *text = ncm_buf_cstr(&joined);
    char *copy = text ? ncm_strdup(text) : NULL;
    ncm_buf_free(&joined);
    return copy ? copy : ncm_strdup("");
}

static void track_meta_build(const ncm_metadata *ncm, ncm_track_meta *out)
{
    memset(out, 0, sizeof(*out));
    ncm_json *root = ncm_json_parse(ncm->raw_json ? ncm->raw_json : "",
                                    strlen(ncm->raw_json ? ncm->raw_json : ""));
    if (!root || root->type != NCM_JSON_OBJECT) {
        ncm_json_free(root);
        root = NULL;
    }
    out->title = ncm_strdup(ncm->title ? ncm->title : "");
    out->album = ncm_strdup(ncm->album ? ncm->album : "");
    char *artist = root ? join_artist_field(ncm_json_get(root, "artist"), " / ") : NULL;
    if (!artist || blank_utf8(artist)) {
        free(artist);
        artist = ncm_strdup(ncm->artists ? ncm->artists : "");
    }
    out->artist = artist;
    char *album_artist = root ? join_artist_field(ncm_json_get(root, "albumArtist"), " / ") : NULL;
    out->album_artist = album_artist ? album_artist : ncm_strdup("");
    char *year = root ? ncm_json_text(ncm_json_get(root, "year")) : NULL;
    out->year = year ? year : ncm_strdup("");
    char *cover_url = root ? ncm_json_text(ncm_json_get(root, "albumPic")) : NULL;
    out->cover_url = cover_url ? cover_url : ncm_strdup("");
    if (root) {
        out->song_id = ncm_json_u64(ncm_json_get(root, "musicId"));
        out->album_id = ncm_json_u64(ncm_json_get(root, "albumId"));
        out->track = first_positive_u64(root, "trackNumber", "no");
        out->disc = first_positive_u64(root, "discNumber", "cd");
        out->duration_ms = ncm_json_u64(ncm_json_get(root, "duration"));
    }
    ncm_json_free(root);
}

static void track_meta_empty(ncm_track_meta *meta)
{
    memset(meta, 0, sizeof(*meta));
    meta->title = ncm_strdup("");
    meta->artist = ncm_strdup("");
    meta->album = ncm_strdup("");
    meta->album_artist = ncm_strdup("");
    meta->year = ncm_strdup("");
    meta->cover_url = ncm_strdup("");
}

void ncm_track_meta_from_inspection(const ncm_inspection *inspection, ncm_track_meta *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (inspection && inspection->has_metadata) {
        track_meta_build(&inspection->metadata, out);
    } else {
        track_meta_empty(out);
    }
}

int ncm_task_fill_meta(const wchar_t *source, char **out_format,
                       unsigned long long *out_audio_size, ncm_track_meta *out_meta, char *err,
                       size_t err_cap)
{
    if (out_meta) track_meta_empty(out_meta);
    if (out_format) *out_format = NULL;
    if (out_audio_size) *out_audio_size = 0;
    if (!source) {
        ncm_set_error(err, err_cap, "源文件路径为空");
        return -1;
    }
    ncm_inspection insp;
    ncm_inspect(source, &insp);
    if (insp.profile != NCM_PROFILE_CLASSIC) {
        ncm_set_error(err, err_cap, "%s", insp.detail[0] ? insp.detail : "不支持的 NCM 文件");
        ncm_inspection_free(&insp);
        return -1;
    }
    if (out_format) {
        *out_format = ncm_strdup(insp.audio_format[0] ? insp.audio_format : "mp3");
    }
    if (out_audio_size) *out_audio_size = insp.audio_size;
    if (out_meta && insp.has_metadata) {
        ncm_track_meta built;
        track_meta_build(&insp.metadata, &built);
        ncm_track_meta_free(out_meta);
        *out_meta = built;
    }
    ncm_inspection_free(&insp);
    return 0;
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

static void plan_options_from(const ncm_options *options, ncm_plan_options *out)
{
    memset(out, 0, sizeof(*out));
    out->layout = (ncm_layout)options->layout;
    out->name_format = (ncm_name_format)options->name_format;
    out->conflict = (ncm_conflict_policy)options->conflict;
    out->source_cleanup = (ncm_source_cleanup)options->source_cleanup;
    out->template = options->template ? options->template : "{artist}/{album}/{track} - {title}";
}

/* ================= 单文件转换 ================= */

typedef struct progress_state {
    ncm_progress_cb callback;
    void *user;
    int last_percent;
} progress_state;

static void decode_progress(uint64_t done, uint64_t total, void *user)
{
    progress_state *state = (progress_state *)user;
    int percent;
    if (total == 0) {
        percent = 100;
    } else {
        unsigned long long value = (unsigned long long)(done * 100 / total);
        percent = value > 100 ? 100 : (int)value;
    }
    if (percent != state->last_percent) {
        state->last_percent = percent;
        if (state->callback) state->callback(percent, state->user);
    }
}

int ncm_convert_one(const ncm_task *task, const ncm_options *options,
                    const wchar_t *output_directory, ncm_cancel_check cancelled, void *cancel_user,
                    ncm_progress_cb progress, void *progress_user, ncm_result *out, char *err,
                    size_t err_cap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!task || !options || !output_directory || !out) {
        ncm_set_error(err, err_cap, "转换参数无效");
        return -1;
    }
    if (cancelled && cancelled(cancel_user)) {
        ncm_set_error(err, err_cap, "转换已取消");
        return -1;
    }
    ncm_warnings_list warnings;
    ncm_warnings_init(&warnings);

    ncm_plan_options plan_opts;
    plan_options_from(options, &plan_opts);
    ncm_plan_meta pmeta;
    plan_meta_from(&task->metadata, &pmeta);
    ncm_plan_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.directory = output_directory;
    ctx.collection = "本地转换";
    ctx.index = task->index;
    ctx.source = task->source;
    ctx.input_root = task->input_root;

    const char *format_hint = (task->audio_format && task->audio_format[0]) ? task->audio_format
                                                                             : "mp3";
    wchar_t *desired = NULL;
    char plan_err[512] = {0};
    if (ncm_plan_path(&ctx, &pmeta, "", format_hint, &plan_opts, &desired, plan_err,
                      sizeof(plan_err)) != 0) {
        ncm_set_error(err, err_cap, "%s", plan_err[0] ? plan_err : "无法规划输出路径");
        ncm_warnings_free(&warnings);
        return -1;
    }

    if (options->conflict == 1 /* skip */ && wide_is_file(desired)) {
        out->path = desired;
        out->audio_bytes = 0;
        out->skipped = 1;
        out->format = ncm_strdup(task->audio_format ? task->audio_format : "");
        out->warnings = warnings;
        return 0;
    }

    if (ensure_dir_wide(output_directory) != 0) {
        ncm_set_error(err, err_cap, "无法创建输出目录");
        goto fail;
    }
    int needs_tags = options->tags || options->cover || options->embed_lyrics;
    int needs_cover = options->cover || options->export_cover;
    char space_err[512] = {0};
    if (ncm_plan_check_space(output_directory, task->audio_size,
                             needs_tags || options->export_cover, space_err,
                             sizeof(space_err)) != 0) {
        ncm_set_error(err, err_cap, "%s", space_err[0] ? space_err : "输出目录空间检查失败");
        goto fail;
    }

    wchar_t *temporary = ncm_plan_temp_path(output_directory, ".ncm-breaker-", ".part");
    wchar_t *staged = NULL;
    wchar_t *staged_extra = NULL;
    ncm_decoded decoded;
    memset(&decoded, 0, sizeof(decoded));
    char *lyrics_text = NULL;
    wchar_t *saved_path = NULL;
    int result = -1;

    if (!temporary) {
        ncm_set_error(err, err_cap, "内存不足");
        goto fail;
    }
    staged = _wcsdup(temporary);
    if (!staged) {
        ncm_set_error(err, err_cap, "内存不足");
        goto cleanup;
    }

    /* 1. 解密音频 */
    {
        progress_state pstate;
        pstate.callback = progress;
        pstate.user = progress_user;
        pstate.last_percent = -1;
        char derr[512] = {0};
        if (ncm_decode_audio(task->source, temporary, needs_cover, decode_progress, &pstate,
                             &decoded, derr, sizeof(derr)) != 0) {
            ncm_set_error(err, err_cap, "%s", derr[0] ? derr : "解密失败");
            goto cleanup;
        }
    }
    if (cancelled && cancelled(cancel_user)) {
        ncm_set_error(err, err_cap, "转换已取消");
        goto cleanup;
    }

    /* 1.5 无内嵌封面时自动联网获取网易云封面（albumPic → 公开详情接口）；
     * 失败不中断转换，仅追加 WARN 警告。 */
    if (needs_cover && decoded.cover_len == 0) {
        uint8_t *online = NULL;
        size_t online_len = 0;
        char online_format[16] = {0};
        char cover_err[256] = {0};
        if (ncm_cover_fetch_online(task->metadata.cover_url, task->metadata.song_id, &online,
                                   &online_len, online_format, sizeof(online_format), cover_err,
                                   sizeof(cover_err)) == 0) {
            free(decoded.cover);
            decoded.cover = online;
            decoded.cover_len = online_len;
            snprintf(decoded.cover_format, sizeof(decoded.cover_format), "%s", online_format);
        } else {
            ncm_warnings_push(&warnings, "在线封面获取失败：%s",
                              cover_err[0] ? cover_err : "未知错误");
        }
    }

    /* 2. 歌词 */
    if (options->save_lyrics || options->embed_lyrics) {
        ncm_lyrics_options lopt;
        memset(&lopt, 0, sizeof(lopt));
        lopt.save_lyrics = options->save_lyrics;
        lopt.embed_lyrics = options->embed_lyrics;
        lopt.translation = options->translation;
        lopt.romanization = options->romanization;
        lyrics_text = ncm_lyrics_resolve(task->source, task->metadata.song_id, &lopt, &warnings);
    }
    if (!lyrics_text) lyrics_text = ncm_strdup("");

    /* 3. 标签 */
    if (needs_tags) {
        wchar_t *next_staged = NULL;
        {
            char ext_utf8[16];
            snprintf(ext_utf8, sizeof(ext_utf8), ".%s", decoded.format);
            wchar_t *ext_w = ncm_utf8_to_wide(ext_utf8);
            if (ext_w) {
                wchar_t *renamed = ncm_plan_temp_path(output_directory, ".ncm-breaker-tags-", ext_utf8);
                free(ext_w);
                if (renamed) {
                    if (MoveFileExW(temporary, renamed, 0)) {
                        next_staged = renamed;
                    } else {
                        free(renamed);
                    }
                }
            }
        }
        if (next_staged) {
            free(staged);
            staged = next_staged;
            staged_extra = _wcsdup(next_staged);
        }
        ncm_tag_fields fields;
        memset(&fields, 0, sizeof(fields));
        fields.title = task->metadata.title;
        fields.artist = task->metadata.artist;
        fields.album = task->metadata.album;
        fields.album_artist = task->metadata.album_artist;
        fields.year = task->metadata.year;
        fields.lyrics = lyrics_text;
        fields.track = task->metadata.track;
        fields.disc = task->metadata.disc;
        ncm_tag_options tagopt;
        memset(&tagopt, 0, sizeof(tagopt));
        tagopt.write_text = options->tags;
        tagopt.write_cover = options->cover;
        tagopt.write_lyrics = options->embed_lyrics;
        tagopt.replace_existing = options->replace_existing;
        tagopt.cover = decoded.cover;
        tagopt.cover_len = decoded.cover_len;
        tagopt.cover_mime = cover_mime_for(decoded.cover_format);
        char terr[512] = {0};
        int trc = ncm_tag_write(staged, decoded.format, &fields, &tagopt, terr, sizeof(terr));
        if (trc == NCM_TAG_UNSUPPORTED_FORMAT) {
            ncm_warnings_push(&warnings, "不支持的标签格式，已跳过写入：%s", decoded.format);
        } else if (trc != NCM_TAG_OK) {
            ncm_warnings_push(&warnings, "标签写入失败，已保留完整音频：%s",
                              terr[0] ? terr : "未知错误");
        }
    }

    /* 4. 伴随文件冲突列表 */
    const char *companions[2];
    size_t companion_count = 0;
    if (options->export_cover) {
        const char *cext = cover_extension_for(decoded.cover_format);
        if (cext[0]) companions[companion_count++] = cext;
    }
    if (options->save_lyrics && !blank_utf8(lyrics_text)) {
        companions[companion_count++] = ".lrc";
    }
    if (cancelled && cancelled(cancel_user)) {
        ncm_set_error(err, err_cap, "转换已取消");
        goto cleanup;
    }

    /* 5. 原子提交 */
    char commit_err[512] = {0};
    int skipped = 0;
    if (ncm_plan_commit(staged, desired, (ncm_conflict_policy)options->conflict, companions,
                        companion_count, &saved_path, &skipped, cancelled, cancel_user, commit_err,
                        sizeof(commit_err)) != 0) {
        ncm_set_error(err, err_cap, "保存失败：%s", commit_err[0] ? commit_err : "未知错误");
        goto cleanup;
    }
    if (skipped) {
        out->path = saved_path;
        saved_path = NULL;
        out->audio_bytes = 0;
        out->skipped = 1;
        out->warnings = warnings;
        ncm_warnings_init(&warnings);
        out->format = ncm_strdup(decoded.format);
        result = 0;
        goto cleanup;
    }

    /* 6. 附加 .lrc */
    if (options->save_lyrics && !blank_utf8(lyrics_text)) {
        wchar_t *lyric_path = ncm_plan_companion(saved_path, ".lrc");
        if (lyric_path) {
            wchar_t *written = NULL;
            char aerr[512] = {0};
            if (ncm_plan_write_additional(lyric_path, (const uint8_t *)lyrics_text,
                                          strlen(lyrics_text),
                                          (ncm_conflict_policy)options->conflict, &written, aerr,
                                          sizeof(aerr)) != 0) {
                char *name = file_name_utf8(lyric_path);
                ncm_warnings_push(&warnings, "%s 未保存：%s", name, aerr[0] ? aerr : "未知错误");
                free(name);
            }
            free(written);
            free(lyric_path);
        }
    }

    /* 7. 导出独立封面（附加项：与音频输出同目录、同主文件名，扩展名按图片格式） */
    if (options->export_cover) {
        const char *cext = cover_extension_for(decoded.cover_format);
        if (cext[0] && decoded.cover_len > 0) {
            wchar_t *cover_path = ncm_plan_companion(saved_path, cext);
            if (cover_path) {
                wchar_t *written = NULL;
                char aerr[512] = {0};
                if (ncm_plan_write_additional(cover_path, decoded.cover, decoded.cover_len,
                                              (ncm_conflict_policy)options->conflict, &written,
                                              aerr, sizeof(aerr)) != 0) {
                    char *name = file_name_utf8(cover_path);
                    ncm_warnings_push(&warnings, "%s 未保存：%s", name,
                                      aerr[0] ? aerr : "未知错误");
                    free(name);
                }
                free(written);
                free(cover_path);
            }
        }
    }

    out->path = saved_path;
    saved_path = NULL;
    out->audio_bytes = decoded.audio_bytes;
    out->skipped = 0;
    out->format = ncm_strdup(decoded.format);
    out->warnings = warnings;
    ncm_warnings_init(&warnings);
    result = 0;

cleanup:
    if (temporary) DeleteFileW(temporary);
    if (staged_extra) DeleteFileW(staged_extra);
    free(desired);
    free(temporary);
    free(staged);
    free(staged_extra);
    free(saved_path);
    free(lyrics_text);
    ncm_decoded_free(&decoded);
    ncm_warnings_free(&warnings);
    return result;

fail:
    free(desired);
    ncm_warnings_free(&warnings);
    return -1;
}

int ncm_convert_file(const wchar_t *source, const wchar_t *output_directory,
                     const ncm_options *options, ncm_result *out, char *err, size_t err_cap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!source || !output_directory || !options || !out) {
        ncm_set_error(err, err_cap, "转换参数无效");
        return -1;
    }
    ncm_task task;
    memset(&task, 0, sizeof(task));
    task.id = 1;
    task.index = 1;
    task.source = source;
    char *fmt = NULL;
    unsigned long long audio_size = 0;
    if (ncm_task_fill_meta(source, &fmt, &audio_size, &task.metadata, err, err_cap) != 0) {
        ncm_track_meta_free(&task.metadata);
        free(fmt);
        return -1;
    }
    task.audio_format = fmt;
    task.audio_size = audio_size;
    wchar_t *root = parent_dir_of(source);
    task.input_root = root ? root : source;
    int rc = ncm_convert_one(&task, options, output_directory, NULL, NULL, NULL, NULL, out, err,
                             err_cap);
    free((void *)task.audio_format);
    ncm_track_meta_free(&task.metadata);
    free(root);
    return rc;
}

/* ================= 仅导出封面 ================= */

int ncm_export_cover_only(const wchar_t *source, const ncm_track_meta *metadata,
                          const ncm_options *options, const wchar_t *output_directory,
                          unsigned index, const wchar_t *input_root, wchar_t **out_path,
                          char *err, size_t err_cap)
{
    if (out_path) *out_path = NULL;
    if (!source || !options || !out_path) {
        ncm_set_error(err, err_cap, "导出封面参数无效");
        return -1;
    }
    if (!output_directory || !output_directory[0]) {
        ncm_set_error(err, err_cap, "必须指定封面输出目录");
        return -1;
    }
    ncm_inspection insp;
    ncm_inspect(source, &insp);
    if (!insp.has_metadata) {
        ncm_inspection_free(&insp);
        ncm_set_error(err, err_cap, "此文件没有可导出的封面");
        return -1;
    }
    ncm_track_meta found;
    track_meta_build(&insp.metadata, &found);
    ncm_inspection_free(&insp);

    ncm_track_meta merged;
    memset(&merged, 0, sizeof(merged));
    const ncm_track_meta *base = metadata ? metadata : &found;
    merged.song_id = base->song_id ? base->song_id : found.song_id;
    merged.album_id = base->album_id ? base->album_id : found.album_id;
    merged.title = ncm_strdup(base->title ? base->title : "");
    merged.artist = ncm_strdup((base->artist && base->artist[0]) ? base->artist : found.artist);
    merged.album = ncm_strdup(base->album ? base->album : "");
    merged.album_artist = ncm_strdup((base->album_artist && base->album_artist[0])
                                         ? base->album_artist
                                         : found.album_artist);
    merged.year = ncm_strdup((base->year && base->year[0]) ? base->year : found.year);
    merged.cover_url = ncm_strdup((base->cover_url && base->cover_url[0])
                                      ? base->cover_url
                                      : (found.cover_url ? found.cover_url : ""));
    merged.track = base->track ? base->track : found.track;
    merged.disc = base->disc ? base->disc : found.disc;
    merged.duration_ms = base->duration_ms ? base->duration_ms : found.duration_ms;
    ncm_track_meta_free(&found);

    ncm_buf cover;
    ncm_buf_init(&cover);
    char inline_err[256] = {0};
    if (ncm_cover_data(source, &cover, inline_err, sizeof(inline_err)) != 0 || cover.len == 0) {
        /* 无内嵌封面：自动联网获取（albumPic → 网易云公开详情接口） */
        ncm_buf_free(&cover);
        ncm_buf_init(&cover);
        uint8_t *online = NULL;
        size_t online_len = 0;
        char online_format[16] = {0};
        char cover_err[256] = {0};
        if (ncm_cover_fetch_online(merged.cover_url, merged.song_id, &online, &online_len,
                                   online_format, sizeof(online_format), cover_err,
                                   sizeof(cover_err)) != 0) {
            ncm_set_error(err, err_cap, "此文件没有可导出的封面，在线封面获取失败：%s",
                          cover_err[0] ? cover_err : "未知错误");
            ncm_track_meta_free(&merged);
            ncm_buf_free(&cover);
            return -1;
        }
        if (ncm_buf_append(&cover, online, online_len) != 0) {
            free(online);
            ncm_set_error(err, err_cap, "内存不足");
            ncm_track_meta_free(&merged);
            ncm_buf_free(&cover);
            return -1;
        }
        free(online);
    }

    const char *format = ncm_detect_cover_format(cover.data, cover.len);
    const char *extension = cover_extension_for(format);
    if (!extension[0]) {
        ncm_track_meta_free(&merged);
        ncm_buf_free(&cover);
        ncm_set_error(err, err_cap, "此文件没有可导出的有效封面");
        return -1;
    }

    ncm_plan_options plan_opts;
    plan_options_from(options, &plan_opts);
    ncm_plan_meta pmeta;
    plan_meta_from(&merged, &pmeta);
    ncm_plan_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.directory = output_directory;
    ctx.collection = "本地转换";
    ctx.index = index;
    ctx.source = source;
    ctx.input_root = input_root;
    wchar_t *desired = NULL;
    char plan_err[512] = {0};
    if (ncm_plan_path(&ctx, &pmeta, "", extension + 1, &plan_opts, &desired, plan_err,
                      sizeof(plan_err)) != 0) {
        ncm_set_error(err, err_cap, "%s", plan_err[0] ? plan_err : "无法规划封面路径");
        ncm_track_meta_free(&merged);
        ncm_buf_free(&cover);
        return -1;
    }
    ncm_track_meta_free(&merged);
    char aerr[512] = {0};
    int rc = ncm_plan_write_additional(desired, cover.data, cover.len,
                                       (ncm_conflict_policy)options->conflict, out_path, aerr,
                                       sizeof(aerr));
    free(desired);
    ncm_buf_free(&cover);
    if (rc != 0) {
        ncm_set_error(err, err_cap, "%s", aerr[0] ? aerr : "封面写入失败");
        return -1;
    }
    return 0;
}
