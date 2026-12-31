#ifndef NCM_LYRICS_H
#define NCM_LYRICS_H

#include <stddef.h>
#include <stdint.h>

#include "../util/ncm_util.h"

/* 歌词：优先读取与 .ncm 同名的本地 .lrc；本地缺失时联网查询网易云公开歌词接口（免登录）。
 * 包含 LRC 解析、时间轴合并与纯音乐/无歌词判定。
 */

typedef enum ncm_lyrics_state {
    NCM_LYRICS_AVAILABLE = 0,
    NCM_LYRICS_INSTRUMENTAL = 1,
    NCM_LYRICS_UNAVAILABLE = 2
} ncm_lyrics_state;

typedef struct ncm_lyrics {
    ncm_lyrics_state state;
    char *original;
    char *translated;
    char *romanized;
} ncm_lyrics;

typedef struct ncm_lyrics_options {
    int save_lyrics;
    int embed_lyrics;
    int translation;
    int romanization;
} ncm_lyrics_options;

void ncm_lyrics_init(ncm_lyrics *lyrics);
void ncm_lyrics_free(ncm_lyrics *lyrics);
void ncm_lyrics_from_local(ncm_lyrics *lyrics, const char *text);

/* 解析单个时间戳（不含方括号），支持 mm:ss / mm:ss.xx / mm:ss:xxx；成功返回 1 */
int ncm_lyrics_parse_timestamp(const char *text, uint64_t *out_ms);

/* 按时间轴合并原文、译文与音译，生成规范 LRC 文本（malloc，调用方 free） */
char *ncm_lyrics_content(const ncm_lyrics *lyrics, int translation, int romanization);

/* 请求网易云歌词接口；成功返回 0，失败返回 -1 并写 err */
int ncm_lyrics_fetch_remote(unsigned long long song_id, ncm_lyrics *out, char *err,
                            size_t err_cap);

/* 解析歌词并返回最终写入文本（空字符串表示没有可用歌词）；警告追加到 warnings */
char *ncm_lyrics_resolve(const wchar_t *source_ncm, unsigned long long song_id,
                         const ncm_lyrics_options *options, ncm_warnings_list *warnings);

#endif /* NCM_LYRICS_H */
