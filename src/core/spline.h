// ============================================================================
// [L1] 文件：core/spline.h
// 模块：core · 业务数据模型
// 职责：提供向心 Catmull-Rom 样条采样，把折线关键点变成平滑曲线。
// 关系：只依赖 types/dynamic_array；scene 构建线路图元时调用；
//       不参与导航与规划（导航仍使用原始站点序列）。
// 关键概念：
//   - 曲线精确经过所有输入关键点；
//   - alpha = 0.5 是“向心”参数，能减少尖角处的过冲；
//   - samplesPerSegment 控制每一段的采样密度。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] Vec2：关键点与输出采样点的坐标类型。
#include "core/types.h"
// [L4] DynamicArray：输入关键点数组与输出采样点数组。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L3] catmullRomSpline：对关键点做向心 Catmull-Rom 样条采样。
// 参数：
//   points            输入关键点（至少 2 个才有意义）；
//   samplesPerSegment 每一段曲线的采样数，默认 24；
//   alpha             样条参数，默认 0.5（向心）。
// 返回：平滑后的采样点数组；点太少时原样返回。
// [L4] const DynamicArray<Vec2>&：只读引用，避免复制整条折线。
// [L4] 默认参数让调用方只传 points 也能使用常用设置。
// [L5] 本函数只关心几何平滑，不修改输入，也不处理高程/运营信息。
// ---------------------------------------------------------------------------
DynamicArray<Vec2> catmullRomSpline(const DynamicArray<Vec2>& points,
                                    int samplesPerSegment = 24,
                                    double alpha = 0.5);

}  // namespace uc
