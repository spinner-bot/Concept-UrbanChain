// ============================================================================
// [L1] 文件：plan/weights.h
// 模块：plan · 自动规划
// 职责：声明站点权重计算入口 computeWeights（K-means 聚类 + 双距离权重）。
// 依赖：core/map.h（只读地图：站点坐标、数量）、plan/plan_types.h（参数与结果类型）。
// 关系：上游是 facade.cpp（从 PlanRequest 取参数），下游是 computeDemand 和
//       buildStationCorridorGraph；本头只声明，实现在 weights.cpp。
// 关键概念：
//   - 站点权重 w_i 表示该站点的“客流吸引力”，后续 OD 需求按 w_i*w_j 放大；
//   - 先用 K-means 把站点分成 K 个片区，再结合“站到片区中心”“片区中心到城市中心”
//     两个距离计算权重，因此叫“双距离”。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，避免同一编译单元重复展开。
#pragma once

// [L4] core/map.h 提供 Map；函数只读地图，不修改站点或边。
#include "core/map.h"
// [L4] plan/plan_types.h 提供 WeightParams（输入）与 WeightResult（输出）。
#include "plan/plan_types.h"

// [L4] namespace uc / plan：项目统一命名空间与规划子模块。
namespace uc {
namespace plan {

// K-means 聚类 + 双距离权重函数。
// 初始化：固定种子的随机不重复站点；空簇会把中心移到当前最远站点。
// ---------------------------------------------------------------------------
// [L3] computeWeights：为每个站点计算客流权重。
// 参数：
//   map     只读地图，提供站点数量与坐标（const Map& 不拷贝、不修改）；
//   params  聚类数 K、种子、归一化方式等参数（const WeightParams&）。
// 返回：WeightResult，含 weights/clusterOf/centers/globalCenter/scaleR 等。
// 算法：
//   1. 用“最远点优先”初始化跑一次 K-means，再用固定种子随机初始化重启若干次；
//   2. 每轮迭代：把站点分到最近中心 -> 用簇均值更新中心；空簇移到最远点；
//   3. 取 inertia（簇内平方距离和）最小的一轮作为结果；
//   4. 再按双距离公式算权重并归一化。
// 复杂度：O(重启次数 * 迭代次数 * 站点数 * K)；站点规模通常很小，可接受。
// 调用方：facade.cpp 的 runPlanning；同一份 Map 上结果由 seed 决定、可复现。
// ---------------------------------------------------------------------------
WeightResult computeWeights(const Map& map, const WeightParams& params);

// [L5] 本头小结：只暴露一个纯计算入口，调用方持有 Map 与参数即可得到权重；
// 函数不改输入，输出由 params.seed 决定，可复现。
// [L4] 嵌套命名空间结束。
}  // namespace plan
}  // namespace uc
