#ifndef NCM_UPDATE_H
#define NCM_UPDATE_H

#include <stddef.h>

#include "../util/ncm_util.h"

/* 版本检查：调用 GitHub Releases API 获取最新发布版本并与当前版本比较。 */

#ifndef NCM_CURRENT_VERSION
#define NCM_CURRENT_VERSION "0.2.3"
#endif

#define NCM_RELEASES_API "https://api.github.com/repos/Zerin-emm/NCM-OUI/releases/latest"
#define NCM_RELEASES_TAG_PREFIX "https://github.com/Zerin-emm/NCM-OUI/releases/tag/"

typedef struct ncm_release_info {
    char *tag_name;
    char *html_url;
    int update_available;
} ncm_release_info;

void ncm_release_info_free(ncm_release_info *info);

/* 判断 latest 是否比 current 更新（点分数字比较，忽略 v 前缀与预发布后缀） */
int ncm_update_is_newer(const char *latest, const char *current);

/* 将 GitHub API 错误状态与 message 转为可直接展示的中文错误信息 */
void ncm_update_describe_http_error(int status, const char *message, char *out, size_t cap);

/* 请求 GitHub 最新 Release；成功返回 0，失败返回 -1 并在 err 中写入中文错误信息 */
int ncm_update_check_latest(ncm_release_info *out, char *err, size_t err_cap);

#endif /* NCM_UPDATE_H */
