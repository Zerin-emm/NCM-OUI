#ifndef NCM_TASK_META_H
#define NCM_TASK_META_H

/* 兼容头：ncm_task_fill_meta 已提升为对外公开 API，声明位于 include/ncm_oui_core.h。 */
#include "../../include/ncm_oui_core.h"
#include "../ncm/ncm.h"

/* 由已完成的 ncm_inspect 结果直接构建转换元数据，避免再次读取/解析源文件。
 * 当 inspection 无元数据时返回全空字符串字段的可释放元数据。 */
void ncm_track_meta_from_inspection(const ncm_inspection *inspection, ncm_track_meta *out);

#endif /* NCM_TASK_META_H */
