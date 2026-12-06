// ============================================================================
// [L1] 文件：plan/audit.cpp
// 模块：plan · 规划结果审计
// 职责：实现 audit.h 声明的结构审计与线路合并：
//       - 地图几何/单位成本审计；
//       - 最近边强制连通审计；
//       - 线路结构审计（方向、短线、重复线、相似度、合并机会）；
//       - mergeLinePair：公共端点处把两条线贯通为一条。
// 关系：被 search.cpp 清理阶段调用（合并），也被工具用于诊断；
//       依赖 core/line.h、core/map.h、ds/dynamic_array.h，均为只读访问。
// 关键概念：
//   - 方向分类基于“净位移向量”（首站 -> 末站）或单条边的向量；
//   - turnDeg 用向量夹角衡量“两段线在接点处是否顺”；0 最顺，180 是折返；
//   - 合并必须保持“简单路径”（无重复站、相邻站都有边），否则拒绝；
//   - 审计函数只读输入、只写自己的报告结构，不修改地图或线路。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的审计接口声明在 audit.h。
#include "plan/audit.h"

// [L4] <algorithm>：std::min / std::max / std::sort。
#include <algorithm>
// [L4] <cmath>：std::sqrt / std::atan2 / std::acos / std::log / std::fabs。
#include <cmath>
// [L4] <cstdint>：std::uint32_t / std::uint64_t（边键打包）。
#include <cstdint>
// [L4] <iostream>：std::cout，供 print* 诊断输出。
#include <iostream>
// [L4] <utility>：std::pair、std::make_pair。
#include <utility>
// [L4] <vector>：最近边审计用 std::vector 存 (距离, 下标) 并排序。
#include <vector>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {
// [L4] 匿名 namespace：以下辅助函数仅本翻译单元可见。
namespace {

// [L4] constexpr：编译期常量，不占运行时存储；kPi 用于角度换算。
constexpr double kPi = 3.14159265358979323846;

// [L3] classifyVector：按二维向量方向把它归入东西/南北/对角三类。
// 参数：vector 方向向量（可能是净位移或单条边的位移）。
// 返回：LineAxis。
// 算法：求与 x 轴夹角（0°~180°），超过 90° 时折成镜像（180°-θ）使角度对称；
//       <=22.5° 记东西向，<67.5° 记对角，否则南北向。
// [L4] atan2 返回弧度 [-π, π]，乘 180/π 转角度；fabs 取绝对值。
//      向量长度约 0 时无法定方向，退回 Diagonal。
LineAxis classifyVector(const Vec2& vector) {
    const double length = std::sqrt(vector.x * vector.x + vector.y * vector.y);
    // [L4] 浮点比较用 1e-9 阈值判断“近似零向量”，避免除零。
    if (length < 1e-9) {
        return LineAxis::Diagonal;
    }
    double degrees = std::fabs(std::atan2(vector.y, vector.x) * 180.0 / kPi);
    // [L4] 把 90°~180° 的向量折到 0°~90°，这样东西/南北判断无方向歧义。
    if (degrees > 90.0) {
        degrees = 180.0 - degrees;
    }
    if (degrees <= 22.5) {
        return LineAxis::EastWest;
    }
    if (degrees < 67.5) {
        return LineAxis::Diagonal;
    }
    return LineAxis::NorthSouth;
}

// [L3] reverseInPlace：原地反转一个站序数组。
// 参数：values 可修改的站序引用。
// 作用：尝试合并时需要考虑线路被反向的情况。
// [L4] 双指针 i（前）/ j（后，初值为 size），当 i+1 < j 时交换并相向靠拢；
//      DynamicArray::operator[] 返回元素引用，可直接赋值交换。
void reverseInPlace(DynamicArray<Index>& values) {
    for (std::size_t i = 0, j = values.size(); i + 1 < j; ++i, --j) {
        const Index tmp = values[i];
        values[i] = values[j - 1];
        values[j - 1] = tmp;
    }
}

// [L3] sameStationSet：判断两条线路的“站点集合”是否相同（不要求顺序）。
// 参数：a、b 两条只读线路。
// 返回：站数相同且 a 的每个站都在 b 中出现则 true。
// 复杂度：O(站数²)；站数很小，足够。
// 用途：识别“重复线”（同一批站点换了个顺序）。
bool sameStationSet(const Line& a, const Line& b) {
    if (a.stationCount() != b.stationCount()) {
        return false;
    }
    for (int i = 0; i < a.stationCount(); ++i) {
        bool found = false;
        for (int j = 0; j < b.stationCount(); ++j) {
            // [L4] 用 static_cast<std::size_t> 把 int 下标转无符号，安全取元素。
            if (a.stations()[static_cast<std::size_t>(i)] ==
                b.stations()[static_cast<std::size_t>(j)]) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

// [L3] turnDegrees：计算线路 a 在接点处转入线路 b 的转角（度）。
// 参数：map 提供坐标；first 前半段站序；second 后半段站序（first 末站 == second 首站）。
// 返回：夹角 0~180 度；0 表示完全同向贯通，180 表示原路折返；数据不足时返回 180。
// 算法：取 first 末段的方向向量与 second 首段的方向向量，用点积公式求夹角。
// [L4] 向量 {x, y} 是聚合初始化；点积 / (模长乘积) 得 cosine，
//      用 max(-1, min(1, cosine)) 夹紧，避免浮点误差让 acos 收到越界值。
double turnDegrees(const Map& map, const DynamicArray<Index>& first,
                   const DynamicArray<Index>& second) {
    if (first.size() < 2 || second.size() < 2) {
        return 180.0;
    }
    const Vec2 before = map.station(first[first.size() - 2]).position;
    const Vec2 junction = map.station(first[first.size() - 1]).position;
    const Vec2 after = map.station(second[1]).position;
    const Vec2 incoming{junction.x - before.x, junction.y - before.y};
    const Vec2 outgoing{after.x - junction.x, after.y - junction.y};
    const double incomingLength = std::sqrt(incoming.x * incoming.x +
                                            incoming.y * incoming.y);
    const double outgoingLength = std::sqrt(outgoing.x * outgoing.x +
                                            outgoing.y * outgoing.y);
    // [L4] 任一方向向量近似零长度时夹角无定义，按最大转角（180°）处理。
    if (incomingLength < 1e-9 || outgoingLength < 1e-9) {
        return 180.0;
    }
    double cosine = (incoming.x * outgoing.x + incoming.y * outgoing.y) /
                    (incomingLength * outgoingLength);
    // [L4] 夹紧到 [-1, 1]：浮点误差可能让 |cosine| 略大于 1，acos 会返回 NaN。
    cosine = std::max(-1.0, std::min(1.0, cosine));
    return std::acos(cosine) * 180.0 / kPi;
}

// [L3] buildMergedPath：按给定方向拼接两条线路，校验能否形成合法简单路径。
// 参数：
//   map          地图（查站点范围、邻接边）；
//   first/second 两条线路；
//   firstReverse/secondReverse 是否先把对应线路反向；
//   merged       输出参数：成功时写入拼好的站序；
//   turn         输出参数：接点处转角。
// 返回：拼成合法简单路径返回 true，否则 false。
// 校验：首尾端点相接；所有站点在范围内；除接点外无重复站；相邻站之间都有边。
// 复杂度：O(站数²)（重复检测用标记数组，实际 O(站数)）。
bool buildMergedPath(const Map& map, const Line& first, bool firstReverse,
                     const Line& second, bool secondReverse,
                     DynamicArray<Index>& merged, double& turn) {
    // [L4] 先拷贝站序再就地反转，避免修改传入的只读线路。
    DynamicArray<Index> a = first.stations();
    DynamicArray<Index> b = second.stations();
    if (firstReverse) {
        reverseInPlace(a);
    }
    if (secondReverse) {
        reverseInPlace(b);
    }
    // [L4] back()/front() 取首尾；必须 a 的末站等于 b 的首站才能接上。
    if (a.empty() || b.empty() || a.back() != b.front()) {
        return false;
    }

    turn = turnDegrees(map, a, b);
    // [L4] used 是“站点是否已用”的标记数组；resize 后逐项清零。
    DynamicArray<unsigned char> used;
    used.resize(static_cast<std::size_t>(map.stationCount()));
    for (int i = 0; i < map.stationCount(); ++i) {
        used[static_cast<std::size_t>(i)] = 0;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] < 0 || a[i] >= map.stationCount()) {
            return false;
        }
        used[static_cast<std::size_t>(a[i])] = 1;
    }
    // [L4] b 的接点（下标 0）已由 a 计入，从下标 1 开始检查，避免误判重复。
    for (std::size_t i = 1; i < b.size(); ++i) {
        if (b[i] < 0 || b[i] >= map.stationCount()) {
            return false;
        }
        if (used[static_cast<std::size_t>(b[i])]) {
            return false;
        }
        used[static_cast<std::size_t>(b[i])] = 1;
    }

    merged.clear();
    for (std::size_t i = 0; i < a.size(); ++i) {
        merged.push_back(a[i]);
    }
    // [L4] 跳过 b 的接点，避免把同一个站写两次。
    for (std::size_t i = 1; i < b.size(); ++i) {
        merged.push_back(b[i]);
    }
    if (merged.size() < 2) {
        return false;
    }
    // [L4] 最后逐段验证地图上确实存在相邻边，保证合并结果仍是合法线路。
    for (std::size_t i = 0; i + 1 < merged.size(); ++i) {
        if (!map.hasEdge(merged[i], merged[i + 1])) {
            return false;
        }
    }
    return true;
}

}  // namespace

// [L3] mergeLinePair：在两条线的公共端点处贯通（详见 audit.h 接口说明）。
// 参数：map、first、second 只读；merged 输出合并线路；turnDeg 可空输出转角。
// 返回：成功 true；失败 false（不修改 merged 的语义由调用方保证——成功时才用）。
// 算法：枚举 first 的首/尾 × second 的首/尾共 4 种端点组合，
//       对首尾相接的组合尝试拼接，取转角最小的合法简单路径。
// [L4] 这里第一层循环用 firstSide 决定 first 是否反向、用哪个端点；
//      second 的 secondSide 同时决定选哪个端点以及是否反向（见下方调用）。
bool mergeLinePair(const Map& map, const Line& first, const Line& second,
                   Line& merged, double* turnDeg) {
    if (first.stationCount() < 2 || second.stationCount() < 2) {
        return false;
    }
    bool found = false;
    double bestTurn = 180.0;
    DynamicArray<Index> bestStops;
    for (int firstSide = 0; firstSide < 2; ++firstSide) {
        for (int secondSide = 0; secondSide < 2; ++secondSide) {
            // [L4] 三元表达式：firstSide==0 取首站，否则取末站。
            const Index firstEndpoint = firstSide == 0
                                            ? first.stations().front()
                                            : first.stations().back();
            const Index secondEndpoint = secondSide == 0
                                             ? second.stations().front()
                                             : second.stations().back();
            // [L4] 端点不同则无法在公共站相接，跳过这一组合。
            if (firstEndpoint != secondEndpoint) {
                continue;
            }
            DynamicArray<Index> candidate;
            double turn = 180.0;
            // [L4] firstSide==0 时把 first 反向，使其首站挪到末尾当接点；
            //      firstSide==1 时 first 保持原序、以末站当接点。
            //      secondSide==0 时 second 保持原序、用首站当接点；
            //      secondSide==1 时把 second 反向、用末站当接点。
            //      传参约定（firstReverse=firstSide==0，secondReverse=secondSide==1）
            //      保证拼接时 a.back() 与 b.front() 都落在选中的端点上，
            //      从而“接点两侧顺接”；端点不相等的组合前面已被 continue 过滤。
            if (!buildMergedPath(map, first, firstSide == 0, second,
                                 secondSide == 1, candidate, turn)) {
                continue;
            }
            if (!found || turn < bestTurn) {
                found = true;
                bestTurn = turn;
                // [L4] 用 static_cast<DynamicArray<Index>&&> 把 candidate 移入 bestStops，
                //      避免复制整段站序；candidate 之后会重新声明。
                bestStops = static_cast<DynamicArray<Index>&&>(candidate);
            }
        }
    }
    if (!found) {
        return false;
    }

    // [L4] 合并后保留 first 的编号/颜色，名称用 "first+second" 拼接便于识别。
    merged = Line(first.id(), first.name() + "+" + second.name(), first.color());
    // [L4] 再次移动站序进 merged，避免一次深拷贝。
    merged.setStations(static_cast<DynamicArray<Index>&&>(bestStops));
    merged.ops().dwellSec = first.ops().dwellSec;
    merged.ops().headway = first.ops().headway;
    if (merged.ops().headway.empty()) {
        // [L4] 兜底：若 first 没有时段，补一个整天 300 秒的默认发车间隔。
        merged.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
    }
    merged.ops().segmentRunSec.clear();
    for (int i = 0; i + 1 < merged.stationCount(); ++i) {
        double run = 120.0;
        // [L4] 能沿用 first 的区间时间就沿用，超出 first 段数的部分用默认 120 秒。
        if (static_cast<std::size_t>(i) < first.ops().segmentRunSec.size()) {
            run = first.ops().segmentRunSec[static_cast<std::size_t>(i)];
        }
        merged.ops().segmentRunSec.push_back(run);
    }
    if (turnDeg != nullptr) {
        // [L4] 可空输出指针：调用方关心转角时才解引用写入。
        *turnDeg = bestTurn;
    }
    // [L5] 本函数小结：只负责“造出合并候选线路”，不判断合并后是否真的更好；
    // 是否采用由调用方（清理阶段）在完整评价后决定。
    return true;
}

// [L4] 第二个匿名 namespace：熵与边键辅助，仅本翻译单元可见。
namespace {

// [L3] axisEntropy：计算三类方向计数的归一化熵，衡量方向多样性。
// 参数：counts 长度 3 的计数数组（对应 LineAxis 三类）。
// 返回：0 表示只有一类方向（或没有），1 表示三类完全均衡。
// 算法：香农熵 H = -Σ p log p，再除以 log(实际使用的类别数) 归一化。
double axisEntropy(const int counts[3]) {
    const int total = counts[0] + counts[1] + counts[2];
    int usedCategories = 0;
    for (int i = 0; i < 3; ++i) {
        if (counts[i] > 0) {
            ++usedCategories;
        }
    }
    // [L4] 没有数据或只有一类方向时熵没有意义，直接返回 0。
    if (total <= 0 || usedCategories <= 1) {
        return 0.0;
    }
    double entropy = 0.0;
    for (int i = 0; i < 3; ++i) {
        if (counts[i] <= 0) {
            continue;
        }
        const double p = static_cast<double>(counts[i]) / static_cast<double>(total);
        // [L4] 概率为 0 的类别跳过，避免 log(0) 得到 -inf。
        entropy -= p * std::log(p);
    }
    // [L4] 用“实际类别数的 log”归一化，使 3 类均衡时结果落在 1 附近。
    return entropy / std::log(static_cast<double>(usedCategories));
}

// [L3] edgeKey：把无序站点对打包成 64 位键（与 evaluator.cpp 同款）。
// 用途：线路审计里对“唯一边”去重。
// [L4] 小下标放高 32 位、大下标放低 32 位，按位或拼成唯一键。
std::uint64_t edgeKey(Index a, Index b) {
    const std::uint32_t low = static_cast<std::uint32_t>(std::min(a, b));
    const std::uint32_t high = static_cast<std::uint32_t>(std::max(a, b));
    return (static_cast<std::uint64_t>(low) << 32) | high;
}

}  // namespace

// [L3] auditMapGeometry：地图几何与单位成本审计（详见 audit.h）。
// 算法：逐边统计单位成本（>0 才计入），并比较存储长度与几何长度；
//       差异 > tolerance*max(1, 几何) + 0.2 的边记为问题。
// 复杂度：O(边数)。
MapGeometryReport auditMapGeometry(const Map& map, double tolerance) {
    MapGeometryReport report;
    report.edgeCount = static_cast<int>(map.edges().size());
    double unitCostSum = 0.0;
    int unitCostCount = 0;
    for (std::size_t i = 0; i < map.edges().size(); ++i) {
        const EdgeRecord& edge = map.edges()[i];
        // [L4] 单位成本 <= 0 视为无效/缺失，不参与最小/最大/均值统计。
        if (edge.unitCost > 0.0) {
            if (unitCostCount == 0 || edge.unitCost < report.unitCostMin) {
                report.unitCostMin = edge.unitCost;
            }
            report.unitCostMax = std::max(report.unitCostMax, edge.unitCost);
            unitCostSum += edge.unitCost;
            ++unitCostCount;
            // [L4] 超出 [0.8, 1.25] 只作提示，因为成本可有意偏离 1。
            if (edge.unitCost < 0.8 || edge.unitCost > 1.25) {
                ++report.unitCostOutliers;
            }
        }
        const double geometric = euclideanDistance(
            map.station(edge.from).position, map.station(edge.to).position);
        // [L4] 几何长度或存储长度近似 0 时比值无意义，跳过。
        if (geometric < 1e-9 || edge.length <= 0.0) {
            continue;
        }
        const double ratio = edge.length / geometric;
        report.worstRatio = std::max(report.worstRatio, ratio);
        // [L4] 容差随几何长度放大：长边允许更大绝对误差，再加 0.2 的固定余量。
        const double allowance = tolerance * std::max(1.0, geometric) + 0.2;
        if (std::fabs(edge.length - geometric) <= allowance) {
            continue;
        }
        ++report.mismatchedEdges;
        MapGeometryIssue issue;
        issue.from = edge.from;
        issue.to = edge.to;
        issue.geometricLength = geometric;
        issue.storedLength = edge.length;
        issue.ratio = ratio;
        report.issues.push_back(issue);
    }
    // [L4] 有有效样本才求均值，避免除零。
    report.unitCostMean = unitCostCount > 0 ? unitCostSum / unitCostCount : 0.0;
    // [L5] 本函数小结：几何审计只描述“数据是否自洽”，成本越界只提示不报错，
    // 因为单位成本偏离 1 可能是有意表达建设难度。
    return report;
}

// [L3] printMapGeometry：打印几何审计汇总与逐条问题边。
// [L4] map 用于把站点下标翻译成可读 id；输出为诊断信息。
void printMapGeometry(const Map& map, const MapGeometryReport& report) {
    std::cout << "map geometry: edges=" << report.edgeCount
              << " mismatched=" << report.mismatchedEdges
              << " worstLengthRatio=" << report.worstRatio << '\n';
    std::cout << "unit construction cost: min=" << report.unitCostMin
              << " mean=" << report.unitCostMean << " max=" << report.unitCostMax
              << " outside[0.8,1.25]=" << report.unitCostOutliers << '\n';
    for (std::size_t i = 0; i < report.issues.size(); ++i) {
        const MapGeometryIssue& issue = report.issues[i];
        std::cout << "  " << map.station(issue.from).id << " - "
                  << map.station(issue.to).id
                  << " stored=" << issue.storedLength
                  << " geometric=" << issue.geometricLength
                  << " ratio=" << issue.ratio << '\n';
    }
}

// [L3] auditNearestEdges：最近边强制连通审计（详见 audit.h）。
// 算法：对每个站点，把其余站点按 (距离, 下标) 排序，取前 X 个检查是否有边。
// 复杂度：O(站点数² log 站点数)。
NearestEdgeReport auditNearestEdges(const Map& map) {
    NearestEdgeReport report;
    const int count = map.stationCount();
    // [L4] X = 1 + stationCount/10；空图时为 0。
    report.required = count <= 0 ? 0 : 1 + count / 10;
    report.checkedStations = count;
    for (int i = 0; i < count; ++i) {
        // [L4] std::vector<std::pair<double,int>> 存 (距离, 站点下标)；
        //      std::sort 默认按 first 再按 second 升序，天然满足“距离相同按下标”。
        std::vector<std::pair<double, int>> distances;
        // [L4] reserve 预留容量，减少 push_back 过程中的反复扩容。
        distances.reserve(static_cast<std::size_t>(std::max(0, count - 1)));
        for (int j = 0; j < count; ++j) {
            if (i == j) {
                continue;
            }
            distances.push_back(std::make_pair(
                euclideanDistance(map.station(i).position, map.station(j).position), j));
        }
        std::sort(distances.begin(), distances.end());
        int missing = 0;
        // [L4] 取 min(X, 可比较站点数)，防止站点很少时越界。
        const int k = std::min(report.required, static_cast<int>(distances.size()));
        for (int n = 0; n < k; ++n) {
            if (!map.hasEdge(i, distances[static_cast<std::size_t>(n)].second)) {
                ++missing;
            }
        }
        if (missing > 0) {
            ++report.violatedStations;
            report.missingEdges += missing;
        }
    }
    return report;
}

// [L3] printNearestEdges：打印最近边审计结果。
void printNearestEdges(const NearestEdgeReport& report) {
    std::cout << "nearest-edge rule: X=1+stations/10=" << report.required
              << " checked=" << report.checkedStations
              << " violatedStations=" << report.violatedStations
              << " missingEdges=" << report.missingEdges << '\n';
}

// [L3] auditLines：线路结构审计（详见 audit.h）。
// 算法分三段：
//   1) 单遍统计每条线的方向、短线、站点服务次数、唯一边方向；
//   2) 统计站点服务分布直方图与重复线路；
//   3) 两两比较：端点合并机会、共享区间比例、站点近邻比例。
// 复杂度：约 O(线路数² * 站数²)，仅用于诊断。
LineStructure auditLines(const Map& map, const DynamicArray<Line>& lines,
                         int shortStationThreshold) {
    LineStructure structure;
    structure.stationCount = map.stationCount();
    structure.lineCount = static_cast<int>(lines.size());
    structure.shortStationThreshold = shortStationThreshold;

    // [L4] 每个站点被多少条线路经过；resize 后清零。
    DynamicArray<int> lineCountPerStation;
    lineCountPerStation.resize(static_cast<std::size_t>(map.stationCount()));
    for (int i = 0; i < map.stationCount(); ++i) {
        lineCountPerStation[static_cast<std::size_t>(i)] = 0;
    }

    // [L4] 唯一边去重：键数组 + 对应方向数组平行存放。
    DynamicArray<std::uint64_t> uniqueEdgeKeys;
    DynamicArray<int> uniqueEdgeAxes;

    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = lines[i];
        if (line.stationCount() < 2) {
            continue;
        }
        // [L4] 站数 <= 阈值的线路计为“短线路”。
        if (line.stationCount() <= shortStationThreshold) {
            ++structure.shortLines;
        }
        // [L4] 线路整体方向用“首站 -> 末站”的净位移向量分类。
        const Vec2 first = map.station(line.stations()[0]).position;
        const Vec2 last = map.station(line.stations()[line.stations().size() - 1]).position;
        const LineAxis axis = classifyVector(Vec2{last.x - first.x, last.y - first.y});
        // [L4] static_cast<int>(axis) 把枚举转成数组下标（0/1/2）。
        ++structure.axisLines[static_cast<int>(axis)];

        for (int j = 0; j < line.stationCount(); ++j) {
            const Index station = line.stations()[static_cast<std::size_t>(j)];
            if (station >= 0 && station < map.stationCount()) {
                ++lineCountPerStation[static_cast<std::size_t>(station)];
            }
        }
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            const Index a = line.stations()[static_cast<std::size_t>(j)];
            const Index b = line.stations()[static_cast<std::size_t>(j + 1)];
            if (!map.hasEdge(a, b)) {
                continue;
            }
            const std::uint64_t key = edgeKey(a, b);
            // [L4] 线性查重：边数不大时省去哈希表，代码更直白。
            bool seen = false;
            for (std::size_t k = 0; k < uniqueEdgeKeys.size(); ++k) {
                if (uniqueEdgeKeys[k] == key) {
                    seen = true;
                    break;
                }
            }
            if (seen) {
                continue;
            }
            const Vec2 pa = map.station(a).position;
            const Vec2 pb = map.station(b).position;
            const LineAxis edgeAxis =
                classifyVector(Vec2{pb.x - pa.x, pb.y - pa.y});
            uniqueEdgeKeys.push_back(key);
            uniqueEdgeAxes.push_back(static_cast<int>(edgeAxis));
            ++structure.axisEdges[static_cast<int>(edgeAxis)];
        }
    }
    structure.uniqueEdges = static_cast<int>(uniqueEdgeKeys.size());
    structure.axisLineEntropy = axisEntropy(structure.axisLines);
    structure.axisEdgeEntropy = axisEntropy(structure.axisEdges);

    // [L4] 站点服务分布：0 条线 = 未覆盖；按被服务线路数分桶统计直方图。
    for (int i = 0; i < map.stationCount(); ++i) {
        const int count = lineCountPerStation[static_cast<std::size_t>(i)];
        structure.maxLinesAtStation = std::max(structure.maxLinesAtStation, count);
        if (count == 0) {
            ++structure.stationsUncovered;
            ++structure.lineCountHistogram[0];
        } else {
            if (count == 1) {
                ++structure.stationsWithOneLine;
            } else {
                ++structure.stationsWithMultipleLines;
            }
            // [L4] 4 条及以上都归入最后一个桶（下标 4）。
            ++structure.lineCountHistogram[std::min(4, count)];
        }
    }

    // [L4] 重复线统计：先看当前线是否与前面的某条“站点集合相同”，
    //      相同则跳过（只在该组第一条时统计整组大小），避免重复计数。
    for (std::size_t i = 0; i < lines.size(); ++i) {
        bool duplicateAlreadyCounted = false;
        for (std::size_t k = 0; k < i; ++k) {
            if (sameStationSet(lines[i], lines[k])) {
                duplicateAlreadyCounted = true;
                break;
            }
        }
        if (duplicateAlreadyCounted) {
            continue;
        }
        int groupSize = 1;
        for (std::size_t j = i + 1; j < lines.size(); ++j) {
            if (sameStationSet(lines[i], lines[j])) {
                ++groupSize;
            }
        }
        structure.duplicateExtraLines += groupSize - 1;
    }

    // [L4] 两两线路比较：找端点合并机会。
    for (std::size_t i = 0; i < lines.size(); ++i) {
        for (std::size_t j = i + 1; j < lines.size(); ++j) {
            const Line& a = lines[i];
            const Line& b = lines[j];
            if (a.stationCount() < 2 || b.stationCount() < 2) {
                continue;
            }
            bool shared = false;
            bool simple = false;
            LineMergeOpportunity best;
            best.firstLine = static_cast<int>(i);
            best.secondLine = static_cast<int>(j);
            best.turnDeg = 180.0;

            // [L4] 枚举 4 种端点组合；接点相同才可能合并。
            for (int aSide = 0; aSide < 2; ++aSide) {
                for (int bSide = 0; bSide < 2; ++bSide) {
                    const Index aEndpoint =
                        aSide == 0 ? a.stations().front() : a.stations().back();
                    const Index bEndpoint =
                        bSide == 0 ? b.stations().front() : b.stations().back();
                    if (aEndpoint != bEndpoint) {
                        continue;
                    }
                    shared = true;
                    DynamicArray<Index> merged;
                    double turn = 180.0;
                    if (!buildMergedPath(map, a, aSide == 0, b, bSide == 1, merged,
                                         turn)) {
                        continue;
                    }
                    simple = true;
                    // [L4] 记录转角最小的可行合并方案作为该线对的最佳机会。
                    if (turn < best.turnDeg) {
                        best.turnDeg = turn;
                        best.junction = aEndpoint;
                        best.simple = true;
                    }
                }
            }
            if (!shared) {
                continue;
            }
            ++structure.sharedEndpointPairs;
            if (!simple) {
                continue;
            }
            ++structure.simpleMergePairs;
            // [L4] 转角 <=45° 视为“同向贯通”；>=135° 视为“原路折返”。
            if (best.turnDeg <= 45.0) {
                ++structure.straightMergePairs;
            }
            if (best.turnDeg >= 135.0) {
                ++structure.reversalPairs;
            }
            structure.mergeOpportunities.push_back(best);
        }
    }

    // 线路相似度：共享区间比例 + 站点近邻比例。
    double overlapSum = 0.0;
    double proximitySum = 0.0;
    int similarityPairs = 0;
    // [L4] constexpr：站距在该半径内视为“近邻”，用于 proximity 统计。
    constexpr double kProximityDistance = 7.0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& a = lines[i];
        if (a.stationCount() < 2) {
            continue;
        }
        for (std::size_t j = i + 1; j < lines.size(); ++j) {
            const Line& b = lines[j];
            if (b.stationCount() < 2) {
                continue;
            }
            ++similarityPairs;
            int sharedEdges = 0;
            // [L4] 共享区间：逐段比较两条线是否存在“同一条无向边”，
            //      正反两个方向都算相同；每条 a 的边最多计一次（break）。
            for (int ea = 0; ea + 1 < a.stationCount(); ++ea) {
                for (int eb = 0; eb + 1 < b.stationCount(); ++eb) {
                    const Index a0 = a.stations()[static_cast<std::size_t>(ea)];
                    const Index a1 = a.stations()[static_cast<std::size_t>(ea + 1)];
                    const Index b0 = b.stations()[static_cast<std::size_t>(eb)];
                    const Index b1 = b.stations()[static_cast<std::size_t>(eb + 1)];
                    if ((a0 == b0 && a1 == b1) || (a0 == b1 && a1 == b0)) {
                        ++sharedEdges;
                        break;
                    }
                }
            }
            const int shorterEdges = std::min(a.stationCount() - 1, b.stationCount() - 1);
            const double overlap =
                shorterEdges > 0 ? static_cast<double>(sharedEdges) / shorterEdges : 0.0;
            // [L4] lambda 表达式：捕获 map/score 等外部变量（[&] 按引用），
            //      计算“source 中落在 target 近邻半径内的站点比例”。
            // [L4] auto 推导这个 lambda 的闭包类型；闭包类型的名字由编译器生成。
            auto nearFraction = [&](const Line& source, const Line& target) {
                if (source.stationCount() <= 0) {
                    return 0.0;
                }
                int near = 0;
                for (int s = 0; s < source.stationCount(); ++s) {
                    const Vec2& point =
                        map.station(source.stations()[static_cast<std::size_t>(s)]).position;
                    // [L4] 先取无穷大作为“最近距离”初值，再逐点取更小值。
                    double best = kInfinity;
                    for (int t = 0; t < target.stationCount(); ++t) {
                        best = std::min(
                            best,
                            euclideanDistance(
                                point,
                                map.station(target.stations()[static_cast<std::size_t>(t)])
                                    .position));
                    }
                    if (best <= kProximityDistance) {
                        ++near;
                    }
                }
                return static_cast<double>(near) / source.stationCount();
            };
            // [L4] 双向平均，避免短线路单方面被长线路支配。
            const double proximity = 0.5 * (nearFraction(a, b) + nearFraction(b, a));
            overlapSum += overlap;
            proximitySum += proximity;
            structure.maxEdgeOverlap = std::max(structure.maxEdgeOverlap, overlap);
            structure.maxStationProximity =
                std::max(structure.maxStationProximity, proximity);
            // [L4] 共享区间或近邻比例 >=0.5 视为“堆在一起”的线路对。
            if (overlap >= 0.5 || proximity >= 0.5) {
                ++structure.clusteredPairs;
            }
        }
    }
    if (similarityPairs > 0) {
        structure.averageEdgeOverlap = overlapSum / similarityPairs;
        structure.averageStationProximity = proximitySum / similarityPairs;
    }

    // [L5] 本函数小结：一次性汇总方向、长短、服务分布、相似度与合并机会，
    // 全部基于只读输入；输出结构供诊断展示与清理阶段参考，不直接改变指标。
    return structure;
}

// [L3] axisName：把 LineAxis 枚举转成短标签字符串。
// [L4] switch 覆盖全部枚举值；末尾 return "?" 是防御性兜底（理论上不会到达）。
const char* axisName(LineAxis axis) {
    switch (axis) {
        case LineAxis::EastWest:
            return "EW";
        case LineAxis::NorthSouth:
            return "NS";
        case LineAxis::Diagonal:
            return "DIAG";
    }
    return "?";
}

// [L3] printLineStructure：打印线路结构审计的各分组数据。
void printLineStructure(const LineStructure& structure) {
    std::cout << "structure: stations=" << structure.stationCount
              << " lines=" << structure.lineCount
              << " short(<= " << structure.shortStationThreshold << ")="
              << structure.shortLines
              << " duplicateExtra=" << structure.duplicateExtraLines << '\n';
    std::cout << "line direction (net displacement): EW="
              << structure.axisLines[static_cast<int>(LineAxis::EastWest)]
              << " NS=" << structure.axisLines[static_cast<int>(LineAxis::NorthSouth)]
              << " DIAG=" << structure.axisLines[static_cast<int>(LineAxis::Diagonal)]
              << " entropy=" << structure.axisLineEntropy << '\n';
    std::cout << "used edge direction: EW="
              << structure.axisEdges[static_cast<int>(LineAxis::EastWest)]
              << " NS=" << structure.axisEdges[static_cast<int>(LineAxis::NorthSouth)]
              << " DIAG=" << structure.axisEdges[static_cast<int>(LineAxis::Diagonal)]
              << " uniqueEdges=" << structure.uniqueEdges
              << " entropy=" << structure.axisEdgeEntropy << '\n';
    std::cout << "stations served by line count: 0="
              << structure.lineCountHistogram[0]
              << " 1=" << structure.lineCountHistogram[1]
              << " 2=" << structure.lineCountHistogram[2]
              << " 3=" << structure.lineCountHistogram[3]
              << " 4+=" << structure.lineCountHistogram[4]
              << " max=" << structure.maxLinesAtStation << '\n';
    std::cout << "line similarity: avgEdgeOverlap=" << structure.averageEdgeOverlap
              << " maxEdgeOverlap=" << structure.maxEdgeOverlap
              << " avgProximity=" << structure.averageStationProximity
              << " maxProximity=" << structure.maxStationProximity
              << " clusteredPairs=" << structure.clusteredPairs << '\n';
    std::cout << "merge: sharedEndpointPairs=" << structure.sharedEndpointPairs
              << " simple=" << structure.simpleMergePairs
              << " straight(<=45deg)=" << structure.straightMergePairs
              << " reversals(>=135deg)=" << structure.reversalPairs << '\n';
}

// [L5] 本文件小结：审计接口都是只读的“体检报告”，不改变线网；
// mergeLinePair 只负责安全地造出合并候选，是否采用由调用方评价后决定。
// 方向用净位移向量分类，转角用接点两侧向量夹角衡量，简单路径用标记数组校验。
}  // namespace plan
}  // namespace uc
