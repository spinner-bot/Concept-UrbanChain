#pragma once

#include <string>

#include "core/label_font.h"
#include "core/types.h"

namespace uc {

struct Station {
    std::string id;    // 稳定的外部标识，文件与线路引用使用
    std::string name;  // 展示名称
    Vec2 position;
    int type = 0;      // 站点类型预留：地下 / 地面 / 高架等
    LabelFont labelFont{};
    std::string creationId;  // 区分删除后复用了同一外部编号的新站。
};

}  // namespace uc
