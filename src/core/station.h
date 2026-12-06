// ============================================================================
// [L1] 文件：core/station.h
// 模块：core · 业务数据模型
// 职责：定义站点 Station：稳定外部 ID、展示名、地图坐标、类型与站名字体。
// 关系：Map 持有 Station 数组；Line 用数组下标引用站点；nav 用下标做状态；
//       scene 把站点构造成圆形图元与文字标签。
// 关键概念：
//   - id 是跨文件、跨线路的稳定外部标识；
//   - creationId 区分“删除后复用了同一外部编号的新站”，避免旧引用误认；
//   - position 使用地图坐标（y 向上）；
//   - 数组下标由 Map 分配，只在当前 Map 内有效。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string（id/name/creationId）。
#include <string>

// [L4] LabelFont：站名字体设置。
#include "core/label_font.h"
// [L4] Vec2：站点坐标。
#include "core/types.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] Station：一个车站。
// 成员说明：
//   id          稳定的外部标识，文件与线路引用使用；
//   name        展示名称（可以重名，重名时用 ID 区分）；
//   position    地图坐标 (x, y)，y 向上；
//   type        预留的站点类型（地下/地面/高架等），当前默认 0；
//   labelFont   站名字体；
//   creationId  创建标识，区分“删除后复用同一 id 的新站”。
// 所有权：Station 是值类型，由 Map 的 DynamicArray<Station> 拥有；
//         线路只保存它的数组下标，不保存 Station 指针。
// 不变量：id 在同一城市内唯一；creationId 随新站生成，不因改名变化。
// ---------------------------------------------------------------------------
struct Station {
    std::string id;    // 稳定的外部标识，文件与线路引用使用
    std::string name;  // 展示名称
    Vec2 position;
    int type = 0;      // 站点类型预留：地下 / 地面 / 高架等
    // [L4] labelFont{} 是默认成员初始化：未赋值时调用 LabelFont 的默认构造，
    //      保证字体字段有确定初值。
    LabelFont labelFont{};
    std::string creationId;  // 区分删除后复用了同一外部编号的新站。
};

// [L5] 本文件小结：Station 是值对象；线路用数组下标引用它，因此删除站点
// 必须同步调整线路站序，不能只把数组元素删掉。

}  // namespace uc
