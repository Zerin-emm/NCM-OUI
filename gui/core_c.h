// C 核心头文件在 C++ 中的兼容包装：C 结构体字段名 template 与 C++ 关键字冲突，映射为 template_。
#pragma once

#define template template_
extern "C" {
#include "../include/ncm_oui_core.h"
#include "../core/json/ncm_json.h"
#include "../core/ncm/ncm.h"
#include "../core/plan/ncm_plan.h"
#include "../core/convert/ncm_task_meta.h"
#include "../core/probe/ncm_probe.h"
#include "../core/update/ncm_update.h"
#include "../core/util/ncm_util.h"
}
#undef template
