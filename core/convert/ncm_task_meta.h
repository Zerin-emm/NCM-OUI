#ifndef NCM_TASK_META_H
#define NCM_TASK_META_H

#include "../../include/ncm_oui_core.h"

/* 读取 .ncm 并填充任务元数据（CLI / GUI / 测试工具共用）。
 * 成功返回 0；失败返回 -1 并在 err 中说明原因（此时 out_meta 仍为可安全释放的空元数据）。
 */
int ncm_task_fill_meta(const wchar_t *source, char **out_format,
                       unsigned long long *out_audio_size, ncm_track_meta *out_meta, char *err,
                       size_t err_cap);

#endif /* NCM_TASK_META_H */
