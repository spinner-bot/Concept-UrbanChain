// ============================================================================
// [L1] 文件：plan/evaluator.h
// 模块：plan · 规划与评价
// 职责：声明“六目标（R1–R6）线网评价器”的对外接口：
//       - evaluateNetwork：对一份已经构造好的 Network 计算 Metrics；
//       - evaluate：用默认运营参数把 (Map + 线路数组) 临时组成 Network 后再评价，
//         主要供搜索阶段对候选方案做快速打分。
// 关系：被 search.cpp（生长/局部搜索/清理）与 facade.cpp（最终结果）调用；
//       依赖 core/network.h（线网）与 plan/plan_types.h（Metrics、EvalParams 等）。
// 关键概念：
//   - Metrics 里的 r1..r6 就是答辩所说的“六目标”，数值越小/越大含义不同，
//     具体口径由 EvalParams 的覆盖率模式、不可达策略等开关决定；
//   - 这是“完整评价”：默认会跑 OD 路由（R3/R4/R5），比只看静态指标昂贵得多；
//   - Network 是只读传入，评价器不修改线网。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] Network：已构造好的线网（地图 + 线路 + 换乘）；评价器的输入主体。
#include "core/network.h"
// [L4] plan_types.h：提供 Metrics、WeightResult、DemandResult、EvalParams 等
//      评价所需的参数与结果类型。
#include "plan/plan_types.h"

// [L4] namespace uc：项目统一命名空间，避免符号重名。
namespace uc {
// [L4] namespace plan：规划子模块命名空间；规划相关接口都在这里。
namespace plan {

// [L3] evaluateNetwork：对一个已经构造好的 Network 计算六目标 Metrics。
// 评价一个已经构造好的线网（保留其运营参数与换乘记录）。
// 参数：
//   network  只读线网；保留其运营参数与换乘记录，评价器不修改它；
//   weights  各站点的重要度权重（来自权重聚类模块）；
//   demand   站点对 OD 需求矩阵（行优先 n*n，对称）；
//   params   评价开关：连通性要求、不可达策略、覆盖率口径、是否跑 OD 等。
// 返回：Metrics；数据尺寸不一致时 valid/feasible 置 false 并提前返回。
// 副作用：无（除计时）。
// 复杂度：R1/R2/R6 与站数、线路数、边数近似线性；若 evaluateOd 为真，
//         还要对每个起点跑一次路由，约为 O(站数 * 路由复杂度)，显著更贵。
// 调用方：facade.cpp 计算最终指标；search.cpp 也用它做完整 OD 评价。
// [L4] const Network& / const WeightResult& 等均为“只读引用”：
//      函数拿到的是调用方对象的别名，不复制大对象，也不能修改它们。
Metrics evaluateNetwork(const Network& network, const WeightResult& weights,
                        const DemandResult& demand, const EvalParams& params);

// [L3] evaluate：便捷入口——先把 (map, lines) 组成临时 Network，再调用 evaluateNetwork。
// 用默认运营参数构造线网后评价；用于规划候选方案。
// 参数：map 地图；lines 线路数组；weights/demand/params 同 evaluateNetwork。
// 返回：Metrics。
// 说明：若 params.overrideLineOps 为真，会用统一默认运营参数覆盖每条线路，
//       主要用于规划候选方案的横向比较；否则沿用传入线路自带的运行参数。
// 调用方：search.cpp 的生长、局部搜索、清理阶段（大量反复调用）。
Metrics evaluate(const Map& map, const DynamicArray<Line>& lines,
                 const WeightResult& weights, const DemandResult& demand,
                 const EvalParams& params);

// [L5] 本文件小结：头文件只暴露两个评价入口。要“带着原有运营参数和换乘”
// 评价就传 Network 用 evaluateNetwork；只有 Map + 线路数组时用 evaluate，
// 它会临时组网。两者都返回同一套 Metrics（含 R1–R6）。
}  // namespace plan
}  // namespace uc
