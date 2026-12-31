#ifndef NCM_PROBE_H
#define NCM_PROBE_H

#include <stddef.h>
#include <stdint.h>

/* 网易云音乐本地下载目录探测：
 * 优先读取 %LOCALAPPDATA%\NetEase\CloudMusic\Library\library.dat（及 library_bak.dat）
 * 中已下载 .ncm 文件的路径并推断其所在目录；
 * 读取失败时回退到 conf/setting* 配置与默认目录。
 */

typedef struct ncm_path_list {
    wchar_t **items;
    size_t count;
    size_t cap;
} ncm_path_list;

void ncm_path_list_init(ncm_path_list *list);
void ncm_path_list_free(ncm_path_list *list);

/* 探测网易云下载目录；总是返回 0（可能为空列表，列表为 malloc 宽字符串，使用后 free） */
int ncm_probe_detect(ncm_path_list *out);

/* 在 SQLite 原始字节中查找以 .ncm 结尾的绝对路径，按父目录出现次数降序返回（测试/复用） */
void ncm_probe_extract_from_bytes(const uint8_t *bytes, size_t len, ncm_path_list *out);

/* 解析配置文本（JSON 或 INI）中的下载目录线索（需目录真实存在） */
void ncm_probe_extract_config_text(const char *text, ncm_path_list *out);

/* 去重，且若某目录是另一候选的上级目录则只保留更具体的子目录 */
void ncm_probe_prune_most_specific(ncm_path_list *list);

#endif /* NCM_PROBE_H */
