#pragma once

#include <optional>
#include <string>

#include "core/line.h"
#include "core/map.h"
#include "plan/plan_types.h"

namespace uc {
namespace plan {

// 面向 v5 应用的规划请求：只暴露用户可见参数，其余使用经过验证的默认值。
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

struct PlanComparison {
    Metrics existing;
    Metrics proposed;
};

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

// 在给定站点图上运行自动规划。map 的边即为可建设区间。
bool runPlanning(const Map& map, const PlanRequest& request, PlanOutcome* outcome,
                 std::string* error, const DynamicArray<Line>* existingLines = nullptr);

}  // namespace plan
}  // namespace uc
