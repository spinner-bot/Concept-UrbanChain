// ============================================================================
// [L1] 文件：plan/search.h
// 模块：plan · 线网搜索
// 职责：声明规划搜索的输入/输出结构与主入口 buildGreedyPlan：
//       - ScoreParams：把 Metrics 的六目标组合成“搜索代理分数”的权重与阈值；
//       - SearchParams：候选生成、贪心步数、局部搜索、清理、时间预算等开关；
//       - PlanResult：搜索产出的线路、指标与统计计数；
//       - 三个“结构惩罚”测度函数，供实验/测试直接观察。
// 关系：被 facade.cpp 调用；实现依赖 evaluator（完整评价）、audit（合并）、
//       corridor（走廊候选）、nav/router（由 evaluator 间接使用）。
// 关键概念：
//   - 搜索分三阶段：贪心生长（greedy）→ 局部搜索（local search）→ 线路级清理（cleanup）；
//   - 生长/局部搜索用“静态指标预筛 + 少量完整 OD 评价”，清理直接做完整评价；
//   - 时间预算 SearchParams::timeBudgetMs 限制总耗时，<=0 表示不限时；
//   - 结果对随机种子敏感的部分来自权重/需求模块，搜索本身是确定性的。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] Map：站点与无向图；搜索在它上面生成候选线路。
#include "core/map.h"
// [L4] Network：完整评价时临时组网使用（本头主要通过 evaluator 间接使用）。
#include "core/network.h"
// [L4] plan_types.h：Metrics、WeightResult、DemandResult、EvalParams 等。
#include "plan/plan_types.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {

// [L2] ScoreParams：搜索用“代理分数”的权重与归一化参考值。
// 说明：这不是最终的总体 R，而是把六目标 R1–R6 以及若干结构惩罚线性组合，
//       用于在搜索中比较候选方案。成员分组：
//   - wCoverage..wShort：六目标的权重（R1 越大越好，其余越小越好，故取负号）；
//   - refCost/refTime/...：各目标的参考尺度，用来把量纲不同的指标归一化；
//   - minCoverage/coveragePenalty：软覆盖率下限，缺口按平方惩罚；
//   - wLineOverlap/wLineProximity：线路共线/过近惩罚，避免线路堆在市中心；
//   - wLineAdequacy/lineAdequacy*：线路长度充足度，密集城区要求更多站；
//   - wLineWiggle/lineStraightnessTarget：线路“扭动”惩罚（净位移/实际长度）；
//   - wInteriorConnector：线路中段使用非道路连接边的惩罚。
// 使用方：search.cpp 的 scorePlan 与 facade.cpp 的调参。
struct ScoreParams {
    // 仅用于搜索接受/排序，不是最终总体 R。
    double wCoverage = 0.30;
    double wCost = 0.20;
    double wTime = 0.25;
    double wTransfer = 0.10;
    double wDetour = 0.05;
    double wShort = 0.10;
    double refCost = 1.0;
    double refTime = 1.0;
    double refTransfer = 3.0;
    double refDetour = 3.0;
    double refShort = 1.0;
    // 软覆盖率下限：低于阈值时按平方缺口惩罚，仍保留效率项。
    double minCoverage = 0.8;
    double coveragePenalty = 1.0;
    // 线路相似度惩罚：共享区间（共线）与站点过近都会推高惩罚，
    // 用于避免多条线路堆在市中心同一条走廊。
    double wLineOverlap = 0.10;
    double wLineProximity = 0.03;
    double lineProximityDistance = 7.0;
    // 线路长度充足度：密集城区要求更多站，稀疏郊区/快线允许较短。
    double wLineAdequacy = 0.20;
    int lineAdequacyBaseStops = 7;
    int lineAdequacyMinStops = 3;
    int lineAdequacyMaxStops = 12;
    // 线路形态：净位移 / 实际长度不足时惩罚“来回扭动”，不惩罚单次 90° 弯。
    double wLineWiggle = 0.15;
    double lineStraightnessTarget = 0.65;
    // 线路中段使用非道路连接边的惩罚；连接边只允许出现在线路两端。
    double wInteriorConnector = 0.0;
};

// [L2] SearchParams：搜索过程的行为参数。
// 成员分组：
//   - 规模：maxLines 线路上限、topStations 高权重锚点、extraAnchors 远点采样数；
//   - 候选：candidateLimit 候选池上限、走廊候选开关与参数；
//   - 预算：timeBudgetMs 总时间预算（<=0 不限时）、minLineStations 最短站数；
//   - 局部搜索：enableLocalSearch、localSearchBudget 评价次数上限；
//   - 预筛：prefilter、prefilterMargin（静态分数差在边距内才做完整 OD 评价）；
//   - 清理：enableCleanup、cleanupBudget、maxMergeTurnDeg；
//   - score：内嵌的代理分数参数。
// 使用方：facade.cpp 按用户 speed 档位填充；search.cpp 读取。
struct SearchParams {
    int maxLines = 8;
    int topStations = 10;
    int extraAnchors = 12;
    int candidateLimit = 80;
    // 走廊候选：从背景道路走廊生成贯通线路，替代部分任意站点对最短路。
    bool useCorridorCandidates = true;
    bool corridorOnly = false;
    double corridorTurnDeg = 100.0;
    int corridorCandidateLimit = 240;
    double corridorEdgeRatio = 0.10;
    // 规划总时间预算；<=0 表示不限时。
    int timeBudgetMs = 1800;
    // 候选线路与搜索过程中的最短站数；过短的“线路”通常只是接驳段。
    int minLineStations = 2;
    double minCoverageGain = 1e-9;
    bool enableLocalSearch = true;
    int localSearchBudget = 120;
    // 局部移动先做静态指标预筛，再对候选做完整 OD 评价。
    bool prefilter = true;
    double prefilterMargin = 0.0;
    // 搜索结束后做线路级清理：重复线、可贯通线、冗余短线。
    bool enableCleanup = true;
    double maxMergeTurnDeg = 45.0;
    int cleanupBudget = 120;
    ScoreParams score;
};

// [L2] PlanResult：一次规划搜索的产出。
// 成员：
//   lines            最终线路集合；
//   metrics          最终方案的完整 Metrics（含 OD 指标）；
//   baseMetrics      局部搜索/清理开始前的指标快照（便于对比改进量）；
//   candidatesEvaluated 完整评价被调用的次数（性能指标）；
//   steps            贪心生长的步数（加入了几条线）；
//   localMoves       局部搜索被接受的移动次数；
//   mergedLines/duplicateLinesRemoved/redundantLinesRemoved 清理阶段的计数；
//   score            最终代理分数；
//   elapsedMs        总耗时（毫秒）。
// 使用方：facade.cpp 转换成 PlanOutcome。
struct PlanResult {
    DynamicArray<Line> lines;
    Metrics metrics;
    Metrics baseMetrics;
    int candidatesEvaluated = 0;
    int steps = 0;
    int localMoves = 0;
    int mergedLines = 0;
    int duplicateLinesRemoved = 0;
    int redundantLinesRemoved = 0;
    double score = 0.0;
    double elapsedMs = 0.0;
};

// [L3] lineSimilarityPenalty：计算线路共线 + 站点过近的结构惩罚。
// 线路相似度惩罚（共线 + 过近），供测试与实验观察。
// 参数：map 只读地图；lines 线路集合；score 惩罚参数。
// 返回：惩罚值（>=0）；线路少于 2 条时为 0。
// 复杂度：O(线路数² * 站数²)。
// 调用方：scorePlan 内部与测试/实验。
double lineSimilarityPenalty(const Map& map, const DynamicArray<Line>& lines,
                             const ScoreParams& score);
// [L3] lineAdequacyPenalty：密度感知的线路长度充足度惩罚——密集城区短线罚得更重。
// 密度感知的线路长度充足度惩罚：密集城区短线路罚得更重。
// 返回：惩罚值（>=0）。
// 调用方：scorePlan 内部与测试/实验。
double lineAdequacyPenalty(const Map& map, const DynamicArray<Line>& lines,
                           const ScoreParams& score);
// [L3] lineWigglePenalty：线路“扭动”惩罚——净位移/实际长度越小，惩罚越强。
// 线路直线度不足惩罚：净位移 / 实际长度越小，惩罚越强。
// 返回：惩罚值（>=0）。
// 调用方：scorePlan 内部与测试/实验。
double lineWigglePenalty(const Map& map, const DynamicArray<Line>& lines,
                         const ScoreParams& score);

// [L3] buildGreedyPlan：规划搜索主入口（候选池 + 连通性保持的贪心覆盖 →
//       局部搜索 → 线路级清理）。
// 第一版搜索原型：候选路径池 + 连通性保持的贪心覆盖。
// 评分只使用静态指标（R1 增量 / R2 增量），R3/R4 在最终方案上完整计算。
// 参数：
//   map      地图（其边即可建设区间）；
//   weights  站点权重；
//   demand   OD 需求；
//   params   评价参数（连通性、不可达策略、运营参数等）；
//   search   搜索参数（规模/预算/预筛/清理等）。
// 返回：PlanResult；站点不足或权重缺失时返回空结果。
// 说明：
//   1) 生长阶段只算静态指标（evaluateOd=false）做快速比较，R3/R4 在最终方案上再算；
//   2) 局部搜索先用静态分数预筛，通过后才做完整 OD 评价（prefilter）；
//   3) 清理阶段处理重复线、被包含短线、同向贯通与冗余线；
//   4) 整个搜索受 timeBudgetMs 约束，超时提前收敛。
// 调用方：facade.cpp 的 runPlanning。
PlanResult buildGreedyPlan(const Map& map, const WeightResult& weights,
                           const DemandResult& demand, const EvalParams& params,
                           const SearchParams& search);

// [L5] 本文件小结：search.h 把“怎么打分”和“怎么搜”拆开——
// ScoreParams 决定代理分数（六目标 + 结构惩罚），SearchParams 决定搜索预算与开关，
// PlanResult 汇报最终线路和各类统计。主入口是 buildGreedyPlan。
}  // namespace plan
}  // namespace uc
