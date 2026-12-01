#include "plan/facade.h"

#include <algorithm>

#include "plan/demand.h"
#include "plan/evaluator.h"
#include "plan/search.h"
#include "plan/weights.h"

namespace uc {
namespace plan {
namespace {

void applySpeed(SearchParams& search, const std::string& mode, int stationCount) {
    std::string resolved = mode;
    if (resolved == "auto") {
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
}

std::uint32_t lineColor(int index) {
    static const std::uint32_t palette[] = {
        0x2563eb, 0xdc2626, 0x16a34a, 0xd97706, 0x7c3aed,
        0x0891b2, 0xdb2777, 0x65a30d, 0xea580c, 0x4f46e5,
        0x0d9488, 0xbe123c,
    };
    const int count = static_cast<int>(sizeof(palette) / sizeof(palette[0]));
    return palette[index % count];
}

}  // namespace

bool runPlanning(const Map& map, const PlanRequest& request, PlanOutcome* outcome,
                 std::string* error, const DynamicArray<Line>* existingLines) {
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

    int clusters = request.clusters;
    if (clusters <= 0) {
        clusters = std::max(1, std::min(8, stationCount / 10));
    }
    clusters = std::min(clusters, stationCount);

    WeightParams weightParams;
    weightParams.clusters = clusters;
    weightParams.seed = request.seed;
    const WeightResult weights = computeWeights(map, weightParams);

    DemandParams demandParams;
    demandParams.beta = 1.0;
    const DemandResult demand = computeDemand(map, weights, demandParams);

    EvalParams evalParams;
    evalParams.connectivity = ConnectivityRequirement::CoveredStations;
    evalParams.unreachable = UnreachablePolicy::Penalty;
    evalParams.unreachablePenaltySec = 300.0;
    evalParams.coverageMode = CoverageMode::MultiLineSaturating;
    evalParams.multiLineLambda = 0.25;
    evalParams.ops.headwaySec = 300;
    evalParams.ops.dwellSec = 30.0;
    evalParams.ops.transferSec = 120.0;

    SearchParams search;
    search.maxLines = request.maxLines > 0 ? request.maxLines : 12;
    search.topStations = std::min(16, stationCount);
    search.candidateLimit = stationCount > 60 ? 320 : 160;
    search.minLineStations = std::max(2, request.minLineStations);
    search.enableLocalSearch = request.localSearch;
    search.useCorridorCandidates = request.corridorCandidates;
    search.cleanupBudget = 60;
    search.score.minCoverage = request.minCoverage;
    applySpeed(search, request.speed, stationCount);

    const PlanResult plan = buildGreedyPlan(map, weights, demand, evalParams, search);

    outcome->lines.clear();
    for (std::size_t i = 0; i < plan.lines.size(); ++i) {
        Line line = plan.lines[i];
        line.setId(static_cast<int>(i));
        line.setName("规划 " + std::to_string(i + 1));
        line.setColor(lineColor(static_cast<int>(i)));
        line.ops().dwellSec = 30.0;
        line.ops().headway.clear();
        line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
        line.ops().segmentRunSec.clear();
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            line.ops().segmentRunSec.push_back(120.0);
        }
        outcome->lines.push_back(static_cast<Line&&>(line));
    }
    outcome->metrics = plan.metrics;
    outcome->comparison.reset();
    if (existingLines) {
        // 对照面板分别报告不可达站对与可达行程的用时；空网也能参与对照。
        EvalParams comparisonParams = evalParams;
        comparisonParams.connectivity = ConnectivityRequirement::None;
        comparisonParams.unreachable = UnreachablePolicy::Exclude;
        outcome->comparison = PlanComparison{
            evaluate(map, *existingLines, weights, demand, comparisonParams),
            evaluate(map, outcome->lines, weights, demand, comparisonParams),
        };
    }
    outcome->steps = plan.steps;
    outcome->localMoves = plan.localMoves;
    outcome->elapsedMs = static_cast<long long>(plan.elapsedMs);
    outcome->score = plan.score;
    outcome->candidatesEvaluated = plan.candidatesEvaluated;
    return true;
}

}  // namespace plan
}  // namespace uc
