// ============================================================================
// [L1] 文件：plan/facade.cpp
// 模块：plan · 规划对外门面
// 职责：实现 runPlanning —— 把用户可见的 PlanRequest 翻译成内部各模块参数，
//       计算权重与需求，运行搜索，规范化产出线路，并（可选）生成对照结果。
// 关系：串联 weights（权重聚类）、demand（OD 需求）、evaluator（评价）、
//       search（搜索）四个模块；是 plan 模块对 UI 的统一入口。
// 关键概念：
//   - 速度档 speed 映射到时间预算与局部搜索/清理预算（applySpeed）；
//   - 随机种子 seed 传给权重聚类，决定结果可复现性；
//   - 产出的线路统一重编号、命名、上色并填默认运营参数；
//   - 对照评价用宽松参数，使空网/不连通网也能比较。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 runPlanning 声明在 facade.h。
#include "plan/facade.h"

// [L4] <algorithm>：std::min / std::max。
#include <algorithm>

// [L4] demand：由权重计算 OD 需求矩阵。
#include "plan/demand.h"
// [L4] evaluator：对现有/规划线网做评价（对照面板）。
#include "plan/evaluator.h"
// [L4] search：贪心 + 局部搜索 + 清理。
#include "plan/search.h"
// [L4] weights：站点权重聚类（使用 seed）。
#include "plan/weights.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {
// [L4] 匿名 namespace：以下辅助函数仅本翻译单元可见。
namespace {

// [L3] applySpeed：把速度档位字符串翻译成搜索预算参数。
// 参数：search 待填充的搜索参数（可修改引用）；mode 档位名；stationCount 站点数。
// 返回：无（原地修改 search）。
// 档位：
//   auto     按站点数自动选档（<=40 deep，<=100 full，否则 balanced）；
//   deep     30 秒预算、最多评价 400 次（最慢最全）；
//   full     不限时、评价 160 次；
//   fast/turbo 较小预算与评价次数；
//   balanced 默认 1.5 秒、评价 100 次。
// [L4] 形参 search 是“可修改引用”，函数直接改写调用方的 SearchParams。
void applySpeed(SearchParams& search, const std::string& mode, int stationCount) {
    std::string resolved = mode;
    if (resolved == "auto") {
        // [L4] auto 档：小图允许更充分搜索，大图退到 balanced 控制耗时。
        if (stationCount <= 40) {
            resolved = "deep";
        } else if (stationCount <= 100) {
            resolved = "full";
        } else {
            resolved = "balanced";
        }
    }
    if (resolved == "deep") {
        search.timeBudgetMs = 30000;
        search.localSearchBudget = 400;
        search.cleanupBudget = 300;
    } else if (resolved == "full") {
        // [L4] timeBudgetMs = 0 表示不限时（见 search.cpp 的 timeUp 判断）。
        search.timeBudgetMs = 0;
        search.localSearchBudget = 160;
        search.cleanupBudget = 120;
    } else if (resolved == "fast") {
        search.timeBudgetMs = 800;
        search.localSearchBudget = 50;
        search.cleanupBudget = 20;
    } else if (resolved == "turbo") {
        search.timeBudgetMs = 400;
        search.localSearchBudget = 20;
        search.cleanupBudget = 8;
    } else {  // balanced
        search.timeBudgetMs = 1500;
        search.localSearchBudget = 100;
        search.cleanupBudget = 60;
    }
    // [L5] 本函数小结：只改预算数字，不改算法结构；未知档位按 balanced 处理。
}

// [L3] lineColor：按线路序号从固定调色板取一个主题色（0xRRGGBB）。
// 参数：index 线路序号（可为任意非负整数）。
// 返回：调色板中的颜色。
// [L4] static 局部数组：只初始化一次，多次调用共享；sizeof(palette)/sizeof(palette[0])
//      在编译期算出元素个数，避免硬编码。
std::uint32_t lineColor(int index) {
    static const std::uint32_t palette[] = {
        0x2563eb, 0xdc2626, 0x16a34a, 0xd97706, 0x7c3aed,
        0x0891b2, 0xdb2777, 0x65a30d, 0xea580c, 0x4f46e5,
        0x0d9488, 0xbe123c,
    };
    const int count = static_cast<int>(sizeof(palette) / sizeof(palette[0]));
    // [L4] 取模循环使用调色板，保证 index 再大也不越界。
    return palette[index % count];
}

}  // namespace

// [L3] runPlanning：自动规划门面入口（详见 facade.h 的接口说明）。
// 参数：map 只读地图；request 用户参数；outcome 输出；error 可空错误输出；
//       existingLines 可空现有线路（用于对照）。
// 返回：成功 true；失败 false 并写 error。
// 流程：
//   1) 校验 outcome/站点数/边数；
//   2) 解析 clusters，计算权重（带 seed）与需求；
//   3) 配好评价参数（连通性/不可达/覆盖率口径/运营默认值）；
//   4) 配好搜索参数并按 speed 套预算；
//   5) buildGreedyPlan；
//   6) 规范化输出线路的编号/名称/颜色/运营参数；
//   7) 可选生成对照结果；
//   8) 回填统计字段。
bool runPlanning(const Map& map, const PlanRequest& request, PlanOutcome* outcome,
                 std::string* error, const DynamicArray<Line>* existingLines) {
    // [L4] outcome 是必须非空的输出指针：先判空，避免后续解引用空指针。
    if (outcome == nullptr) {
        if (error != nullptr) {
            *error = "null outcome";
        }
        return false;
    }
    const int stationCount = map.stationCount();
    if (stationCount < 2) {
        if (error != nullptr) {
            *error = "at least two stations are required";
        }
        return false;
    }
    if (map.edges().empty()) {
        if (error != nullptr) {
            *error = "station graph has no edges";
        }
        return false;
    }

    // [L4] clusters<=0 时自动取 max(1, min(8, stations/10))；再夹到不超过站点数。
    int clusters = request.clusters;
    if (clusters <= 0) {
        clusters = std::max(1, std::min(8, stationCount / 10));
    }
    clusters = std::min(clusters, stationCount);

    // [L4] 权重聚类使用 request.seed：随机种子决定可复现的聚类初始化。
    WeightParams weightParams;
    weightParams.clusters = clusters;
    weightParams.seed = request.seed;
    const WeightResult weights = computeWeights(map, weightParams);

    DemandParams demandParams;
    demandParams.beta = 1.0;
    const DemandResult demand = computeDemand(map, weights, demandParams);

    // [L4] 评价参数：只要求被覆盖站点连通；不可达按 300 秒罚时；
    //      覆盖率用“多线有界饱和”口径，运营参数给统一默认值。
    EvalParams evalParams;
    evalParams.connectivity = ConnectivityRequirement::CoveredStations;
    evalParams.unreachable = UnreachablePolicy::Penalty;
    evalParams.unreachablePenaltySec = 300.0;
    evalParams.coverageMode = CoverageMode::MultiLineSaturating;
    evalParams.multiLineLambda = 0.25;
    evalParams.ops.headwaySec = 300;
    evalParams.ops.dwellSec = 30.0;
    evalParams.ops.transferSec = 120.0;

    // [L4] 搜索参数：规模按用户请求与站点数裁剪。
    SearchParams search;
    search.maxLines = request.maxLines > 0 ? request.maxLines : 12;
    search.topStations = std::min(16, stationCount);
    // [L4] 大图给更大的候选池（320），小图 160，兼顾质量与耗时。
    search.candidateLimit = stationCount > 60 ? 320 : 160;
    search.minLineStations = std::max(2, request.minLineStations);
    search.enableLocalSearch = request.localSearch;
    search.useCorridorCandidates = request.corridorCandidates;
    search.cleanupBudget = 60;
    search.score.minCoverage = request.minCoverage;
    // [L4] applySpeed 会按档位覆盖 timeBudgetMs/localSearchBudget/cleanupBudget。
    applySpeed(search, request.speed, stationCount);

    const PlanResult plan = buildGreedyPlan(map, weights, demand, evalParams, search);

    // [L4] 规范化产出线路：重编号、命名、上色、填默认运营参数。
    outcome->lines.clear();
    for (std::size_t i = 0; i < plan.lines.size(); ++i) {
        Line line = plan.lines[i];
        line.setId(static_cast<int>(i));
        line.setName("规划 " + std::to_string(i + 1));
        line.setColor(lineColor(static_cast<int>(i)));
        line.ops().dwellSec = 30.0;
        line.ops().headway.clear();
        // [L4] 整天 300 秒发车间隔；aggregate 初始化三个字段。
        line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
        line.ops().segmentRunSec.clear();
        // [L4] 站数 - 1 个区间，每段默认 120 秒。
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            line.ops().segmentRunSec.push_back(120.0);
        }
        // [L4] 用 static_cast<Line&&> 把局部变量 line 移进结果数组，避免拷贝。
        outcome->lines.push_back(static_cast<Line&&>(line));
    }
    outcome->metrics = plan.metrics;
    // [L4] optional::reset() 清空对照结果；下面仅在提供 existingLines 时重建。
    outcome->comparison.reset();
    if (existingLines) {
        // 对照面板分别报告不可达站对与可达行程的用时；空网也能参与对照。
        // [L4] 对照参数更宽松：不要求连通、不可达不计入分母，
        //      这样现有网络为空或碎片化时也不会得到“全无穷”的不可比结果。
        EvalParams comparisonParams = evalParams;
        comparisonParams.connectivity = ConnectivityRequirement::None;
        comparisonParams.unreachable = UnreachablePolicy::Exclude;
        // [L4] 聚合初始化 PlanComparison{existing, proposed}；
        //      optional 通过赋值自动变为“有值”。
        outcome->comparison = PlanComparison{
            evaluate(map, *existingLines, weights, demand, comparisonParams),
            evaluate(map, outcome->lines, weights, demand, comparisonParams),
        };
    }
    // [L4] 回填统计字段；elapsedMs 由 double 显式转成 long long（毫秒取整）。
    outcome->steps = plan.steps;
    outcome->localMoves = plan.localMoves;
    outcome->elapsedMs = static_cast<long long>(plan.elapsedMs);
    outcome->score = plan.score;
    outcome->candidatesEvaluated = plan.candidatesEvaluated;
    // [L5] 本函数小结：它只做参数翻译与结果整理，真正搜索在 buildGreedyPlan；
    // 失败在入口处用返回值 + error 报告，成功则把规范化线路、指标与统计写进 outcome。
    return true;
}

// [L5] 本文件小结：facade 把“用户参数 -> 权重/需求 -> 搜索参数 -> 搜索 -> 规范化
// 输出”串成一条流水线；速度档只影响预算，种子只影响权重聚类；对照结果用更宽松
// 的参数保证任何现有网络都能参与比较。
}  // namespace plan
}  // namespace uc
