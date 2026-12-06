// ============================================================================
// [L1] 文件：plan/demand.h
// 模块：plan · 自动规划
// 职责：声明站点间出行需求（OD 矩阵）计算入口 computeDemand（重力模型）。
// 依赖：core/map.h（站点坐标）、plan/plan_types.h（WeightResult/DemandParams/
//       DemandResult）。
// 关系：上游是 computeWeights 的 WeightResult；下游是 corridor（按 OD 流量选走廊）
//       与 evaluator（R3..R5 的 OD 加权）。本头只声明，实现在 demand.cpp。
// 关键概念：
//   - OD（Origin-Destination）：起点到终点的出行量；
//   - 重力模型：OD_ij ∝ w_i*w_j / d_ij^beta，类似万有引力，权重越大、距离越近需求越大；
//   - 结果矩阵对称且行优先存储，长度 n*n。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护。
#pragma once

// [L4] core/map.h 提供 Map（只读站点坐标与数量）。
#include "core/map.h"
// [L4] plan/plan_types.h 提供权重输入与需求参数/结果类型。
#include "plan/plan_types.h"

// [L4] namespace uc / plan：项目命名空间与规划子模块。
namespace uc {
namespace plan {

// 重力模型 OD：OD_ij ∝ w_i w_j / d_ij^beta；K>1 时按约定强制 beta=1。
// ---------------------------------------------------------------------------
// [L3] computeDemand：按重力模型计算对称 OD 矩阵。
// 参数：
//   map      只读地图，提供站点数量与坐标；
//   weights  computeWeights 的结果，提供每站权重与聚类数；
//   params   DemandParams（beta、多簇强制 beta=1、是否归一化）。
// 返回：DemandResult（od 数组、stationCount、total、effectiveBeta）。
// 算法：对每个无序站点对 (i,j) 算 w_i*w_j/d^beta，同时写入正向与反向，
//       因此矩阵天然对称，total 统计时乘 2。
// 复杂度：O(n^2)，n 为站点数。
// 调用方：facade.cpp 的 runPlanning。
// ---------------------------------------------------------------------------
DemandResult computeDemand(const Map& map, const WeightResult& weights,
                           const DemandParams& params);

// [L5] 本头小结：只暴露一个纯计算函数；调用方按 weights -> demand 的顺序串联，
// 不要跳过权重直接调用，否则 OD 会失去站点重要性差异。
// [L4] 嵌套命名空间结束。
}  // namespace plan
}  // namespace uc
