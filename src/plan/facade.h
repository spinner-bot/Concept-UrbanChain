// ============================================================================
// [L1] 文件：plan/facade.h
// 模块：plan · 规划对外门面
// 职责：给上层应用（v5）提供“一句话触发自动规划”的门面接口 runPlanning：
//       只需传入地图与少量用户可见参数（PlanRequest），就返回线路与指标
//       （PlanOutcome）。内部负责把用户参数翻译成权重/需求/评价/搜索参数。
// 关系：runPlanning 的实现调用 weights、demand、evaluator、search 模块；
//       它是 plan 模块对 UI 的唯一高层入口，隐藏了内部搜索的复杂度。
// 关键概念：
//   - PlanRequest 只暴露“用户能理解”的旋钮（线路上限、速度档、覆盖率下限等），
//     其余调参用经实验验证的默认值；
//   - PlanOutcome 用 std::optional 表达“可选的对照结果”（是否提供 existingLines）；
//   - 失败通过 bool 返回 + error 输出参数表达，而不是抛异常。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <optional>：提供 std::optional，用“有/无值”表达可选的对照结果。
#include <optional>
// [L4] <string>：PlanRequest::speed 与错误信息。
#include <string>

// [L4] Line：规划产出的线路类型。
#include "core/line.h"
// [L4] Map：规划输入（站点与可建设边）。
#include "core/map.h"
// [L4] plan_types.h：Metrics 等结果类型。
#include "plan/plan_types.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {

// [L2] PlanRequest：面向应用层的规划请求，只暴露用户可见参数。
// 面向 v5 应用的规划请求：只暴露用户可见参数，其余使用经过验证的默认值。
// 成员：
//   maxLines        最多规划几条线路；
//   clusters        权重聚类数；0 表示自动（max(1, min(8, stations/10))）；
//   seed            随机种子，传给权重聚类，影响结果可复现性；
//   speed           速度档："turbo/fast/balanced/full/deep/auto"，
//                   决定时间预算与局部搜索/清理预算；
//   minLineStations 单条线路最少站数；
//   localSearch     是否启用局部搜索；
//   corridorCandidates 是否使用道路走廊候选；
//   minCoverage     软覆盖率下限（低于此值会加罚）。
// 使用方：v5 应用按 UI 选项填充。
struct PlanRequest {
    int maxLines = 12;
    int clusters = 1;  // 0 = 自动：max(1, min(8, stations / 10))
    int seed = 1;
    std::string speed = "balanced";  // turbo/fast/balanced/full/deep/auto
    int minLineStations = 2;
    bool localSearch = true;
    bool corridorCandidates = true;
    double minCoverage = 0.8;
};

// [L2] PlanComparison：现有线网与规划线网的对照指标。
// 成员：existing 现有线路的评价结果；proposed 规划产出的评价结果。
// 说明：对照评价用较宽松的参数（不要求连通、不可达不计入分母），
//       这样即便现有网络是空的也能参与对比。
struct PlanComparison {
    Metrics existing;
    Metrics proposed;
};

// [L2] PlanOutcome：一次规划调用的产出。
// 成员：
//   lines               规划出的线路（已重编号/命名/上色、填默认运营参数）；
//   metrics             规划方案的完整指标；
//   comparison          可选对照结果；未传 existingLines 时为空；
//   steps/localMoves    生长步数与局部搜索接受次数；
//   elapsedMs           总耗时（毫秒，long long 避免溢出）；
//   score               最终代理分数；
//   candidatesEvaluated 完整评价调用次数。
// 使用方：v5 应用读取后展示/保存。
struct PlanOutcome {
    DynamicArray<Line> lines;
    Metrics metrics;
    std::optional<PlanComparison> comparison;
    int steps = 0;
    int localMoves = 0;
    long long elapsedMs = 0;
    double score = 0.0;
    int candidatesEvaluated = 0;
};

// [L3] runPlanning：在给定站点图上运行自动规划（门面入口）。
// 在给定站点图上运行自动规划。map 的边即为可建设区间。
// 参数：
//   map            只读地图；其边即可建设区间；
//   request        用户可见的规划参数；
//   outcome        输出参数：成功时写入规划结果；不能为空；
//   error          可选输出参数：失败原因；调用方不关心可传 nullptr；
//   existingLines  可选输入：现有线路，用于生成对照结果；默认 nullptr 表示无。
// 返回：成功 true；失败 false 并在 error 非空时写入原因。
// 流程：翻译参数 → 计算权重/需求 → 配置评价与搜索 → buildGreedyPlan →
//       规范化线路（编号/名称/颜色/运营参数）→ 可选对照评价。
// [L4] PlanOutcome* outcome 是“必须非空”的输出指针；提前判空并写错误。
// [L4] const DynamicArray<Line>* existingLines 是“可空输入指针”，
//      默认 nullptr 表示调用方没有现有线路，此时不生成对照结果。
bool runPlanning(const Map& map, const PlanRequest& request, PlanOutcome* outcome,
                 std::string* error, const DynamicArray<Line>* existingLines = nullptr);

// [L5] 本文件小结：facade.h 把“规划”包装成一个简单的请求-响应接口，
// 用户只调 runPlanning；所有内部模块（权重/需求/评价/搜索）都被隐藏。
// 失败走返回值 + error，可选对照走 std::optional，输入指针可为空。
}  // namespace plan
}  // namespace uc
