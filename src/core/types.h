// ============================================================================
// [L1] 文件：core/types.h
// 模块：core · 业务数据模型
// 职责：定义全项目共用的基础类型：索引、无效索引、无穷大、二维坐标和距离函数。
// 关系：几乎所有模块都包含它；不依赖任何上层模块。
// 关键概念：
//   - Index 是数组下标，不是站点/线路的稳定 ID；
//   - 地图坐标 y 向上（数学坐标系），渲染时再转成画布坐标；
//   - Vec2 是值类型，按值传递成本很低。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cmath> 提供 std::sqrt；euclideanDistance 使用。
#include <cmath>
// [L4] <limits> 提供 std::numeric_limits；kInfinity 使用。
#include <limits>

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// [L4] using 是类型别名：Index 就是 int，写 Index 让“这是数组下标”更醒目。
//      用有符号 int 是为了能用 -1 表示“无效下标”。
using Index = int;

// [L4] constexpr 表示编译期常量；无效下标统一用 -1，便于判断。
constexpr Index kInvalidIndex = -1;

// [L4] 无穷大用标准库的 double 无穷表示；Dijkstra 初始化距离时使用。
constexpr double kInfinity = std::numeric_limits<double>::infinity();

// ---------------------------------------------------------------------------
// [L2] Vec2：二维坐标/向量。
// 成员：x 水平方向，y 垂直方向；地图坐标中 y 向上。
// 说明：这是纯数据 struct，成员公开；作为值类型直接拷贝。
// ---------------------------------------------------------------------------
struct Vec2 {
    double x = 0.0;
    double y = 0.0;
};

// ---------------------------------------------------------------------------
// [L3] euclideanDistance：计算两个点之间的欧氏距离。
// 参数：a、b 用 const 引用传入，避免复制；函数不修改它们。
// 返回：sqrt(dx² + dy²)。
// [L4] inline 让函数定义可以安全地放在头文件里，多个 .cpp 包含时不会重复定义。
// [L4] const Vec2& 是只读引用：不拷贝坐标，也保证函数不会修改入参。
// ---------------------------------------------------------------------------
inline double euclideanDistance(const Vec2& a, const Vec2& b) {
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

// [L5] 本文件小结：Index 表示数组下标（-1 无效），Vec2 是地图坐标值类型；
// 距离计算不修改入参。渲染层需要的画布坐标转换不在这里做。

}  // namespace uc
