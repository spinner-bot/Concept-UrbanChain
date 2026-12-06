// ============================================================================
// [L1] 文件：plan/search.cpp
// 模块：plan · 线网搜索
// 职责：实现自动规划的三阶段搜索：
//       1) 候选生成：走廊候选 + 高权重锚点 + 远点采样 + 方向多样性 + OD 对；
//       2) 贪心生长：每次加入一条使“代理分数”提升最多的候选线，保持连通；
//       3) 局部搜索：加入/端点延长/端点缩短/中段重构/整线替换/删线；
//       4) 线路级清理：删重复线、删被包含短线、同向贯通、删冗余线。
// 关系：被 facade.cpp 调用；依赖 evaluator（完整评价）、audit（合并）、
//       corridor（走廊候选）、ds（BinaryMinHeap / quickSort / HashMap）、navRouter。
// 关键概念：
//   - “静态指标 vs 完整 OD 评价”：evaluateOd=false 时只算 R1/R2/R6 与连通性，
//     很便宜；evaluateOd=true 才跑 OD 路由补 R3/R4/R5。生长用前者预筛，
//     局部搜索/清理在候选上做后者的完整评价；
//   - 搜救分（代理分数）= 六目标线性组合 + 结构惩罚，定义在 scorePlan；
//   - 时间预算 timeBudgetMs 控制总耗时，超时提前收敛；
//   - 本文件的搜索本身是确定性的：随机性来自上游权重/需求的种子，而非这里。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的搜索接口声明在 search.h。
#include "plan/search.h"

// [L4] <algorithm>：std::min / std::max。
#include <algorithm>
// [L4] <chrono>：steady_clock 计时，实现时间预算。
#include <chrono>
// [L4] <cmath>：std::sqrt / std::atan2 / std::lround / std::isinf。
#include <cmath>
// [L4] <cstdint>：std::uint32_t / std::uint64_t（颜色与边键）。
#include <cstdint>
// [L4] <string>：pathKey 的字符串键、std::to_string。
#include <string>

// [L4] BinaryMinHeap：Dijkstra 的最短路边用堆。
#include "ds/binary_heap.h"
// [L4] HashMap / IntHash / Fnv1aHash：候选去重（字符串键）与边索引（整数键）。
#include "ds/hash_map.h"
// [L4] quickSort：对锚点、OD 对等按自定义比较器排序。
#include "ds/sort.h"
// [L4] audit：清理阶段调用 mergeLinePair 做同向贯通。
#include "plan/audit.h"
// [L4] corridor：从背景道路走廊生成贯通线路候选。
#include "plan/corridor.h"
// [L4] evaluator：静态/完整两套评价入口。
#include "plan/evaluator.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace plan：规划子模块。
namespace plan {
// [L4] 匿名 namespace：以下辅助函数仅本翻译单元可见。
namespace {

// [L3] shortestPath：在站点图上用 Dijkstra 求 start 到 goal 的最短路径。
// 参数：map 地图；start/goal 站点下标（同一站或越界返回空）。
// 返回：站序数组；不可达返回空。
// 算法：以 edge.unitCost * edge.length 为边权，BinaryMinHeap 做 Dijkstra。
// 复杂度：O(E log V)。
// 用途：把“任意两站最短路”变成一条候选线路。
DynamicArray<Index> shortestPath(const Map& map, Index start, Index goal) {
    DynamicArray<Index> path;
    if (start == goal || start < 0 || goal < 0 || start >= map.stationCount() ||
        goal >= map.stationCount()) {
        return path;
    }

    const int count = map.stationCount();
    // [L4] dist：起点到各站的最短距离；previous：最短路上的前驱站（-1 表示无）。
    DynamicArray<double> dist;
    DynamicArray<int> previous;
    dist.resize(static_cast<std::size_t>(count));
    previous.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        dist[static_cast<std::size_t>(i)] = kInfinity;
        previous[static_cast<std::size_t>(i)] = -1;
    }

    BinaryMinHeap heap;
    dist[static_cast<std::size_t>(start)] = 0.0;
    heap.push(0.0, start);
    while (!heap.empty()) {
        // [L4] item 按值取出：堆里存的 (距离, 站点) 二元组。
        const HeapItem item = heap.pop();
        const Index station = item.value;
        // [L4] 懒删除：若堆里的距离已不是最新（被更短路径更新过）就跳过。
        //      1e-9 是浮点比较容差，避免累加误差导致的误判。
        if (item.key > dist[static_cast<std::size_t>(station)] + 1e-9) {
            continue;
        }
        if (station == goal) {
            break;  // 已确定 goal 的最短路，提前结束。
        }
        const DynamicArray<AdjEdge>& neighbors = map.neighbors(station);
        for (std::size_t i = 0; i < neighbors.size(); ++i) {
            const AdjEdge& edge = neighbors[i];
            // [L4] 边权 = 单位成本 × 长度；与 R2 的建设成本口径一致。
            const double next = item.key + edge.unitCost * edge.length;
            if (next + 1e-9 < dist[static_cast<std::size_t>(edge.to)]) {
                dist[static_cast<std::size_t>(edge.to)] = next;
                previous[static_cast<std::size_t>(edge.to)] = station;
                heap.push(next, edge.to);
            }
        }
    }

    // [L4] isinf 判断不可达：dist 仍是初值 kInfinity。
    if (std::isinf(dist[static_cast<std::size_t>(goal)])) {
        return path;
    }
    // [L4] 从 goal 沿前驱回溯到 start，因此 path 目前是反序。
    int current = goal;
    while (current >= 0) {
        path.push_back(current);
        if (current == start) {
            break;
        }
        current = previous[static_cast<std::size_t>(current)];
    }
    // [L4] 回溯必须最终到达 start，否则说明前驱链断裂（理论不该发生）。
    if (path.empty() || path.back() != start) {
        path.clear();
        return path;
    }
    // [L4] 原地反转成 start -> goal 的正序（双指针交换）。
    for (std::size_t i = 0, j = path.size(); i + 1 < j; ++i, --j) {
        const Index tmp = path[i];
        path[i] = path[j - 1];
        path[j - 1] = tmp;
    }
    // [L5] 本函数小结：标准 Dijkstra + 前驱回溯 + 反转；不可达返回空数组。
    return path;
}

// [L3] shortestPathAvoiding：带“禁行站点”的 Dijkstra，用于中段重构。
// 参数：map 地图；start/goal 起终点；forbidden 标记数组（1=禁行）。
// 返回：避开禁行站（端点除外）的最短路径；不可达返回空。
// 算法：同 shortestPath，只是扩展邻居时跳过 forbidden 站点。
// [L4] forbidden 用 const 引用传入，只读；下标越界由调用方保证。
DynamicArray<Index> shortestPathAvoiding(const Map& map, Index start, Index goal,
                                         const DynamicArray<unsigned char>& forbidden) {
    DynamicArray<Index> path;
    if (start == goal || start < 0 || goal < 0 || start >= map.stationCount() ||
        goal >= map.stationCount()) {
        return path;
    }
    const int count = map.stationCount();
    DynamicArray<double> dist;
    DynamicArray<int> previous;
    dist.resize(static_cast<std::size_t>(count));
    previous.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        dist[static_cast<std::size_t>(i)] = kInfinity;
        previous[static_cast<std::size_t>(i)] = -1;
    }
    BinaryMinHeap heap;
    dist[static_cast<std::size_t>(start)] = 0.0;
    heap.push(0.0, start);
    while (!heap.empty()) {
        const HeapItem item = heap.pop();
        const Index station = item.value;
        if (item.key > dist[static_cast<std::size_t>(station)] + 1e-9) {
            continue;
        }
        if (station == goal) {
            break;
        }
        const DynamicArray<AdjEdge>& neighbors = map.neighbors(station);
        for (std::size_t i = 0; i < neighbors.size(); ++i) {
            const AdjEdge& edge = neighbors[i];
            // [L4] 关键差异：禁行站不可作为中间点经过；但 goal 即便被标记也允许到达。
            if (forbidden[static_cast<std::size_t>(edge.to)] && edge.to != goal) {
                continue;
            }
            const double next = item.key + edge.unitCost * edge.length;
            if (next + 1e-9 < dist[static_cast<std::size_t>(edge.to)]) {
                dist[static_cast<std::size_t>(edge.to)] = next;
                previous[static_cast<std::size_t>(edge.to)] = station;
                heap.push(next, edge.to);
            }
        }
    }
    if (std::isinf(dist[static_cast<std::size_t>(goal)])) {
        return path;
    }
    int current = goal;
    while (current >= 0) {
        path.push_back(current);
        if (current == start) {
            break;
        }
        current = previous[static_cast<std::size_t>(current)];
    }
    if (path.empty() || path.back() != start) {
        path.clear();
        return path;
    }
    for (std::size_t i = 0, j = path.size(); i + 1 < j; ++i, --j) {
        const Index tmp = path[i];
        path[i] = path[j - 1];
        path[j - 1] = tmp;
    }
    // [L5] 本函数小结：与 shortestPath 同构，仅多“禁行中间点”一条规则，
    // 用于局部搜索第 4 种移动（把线路中段替换成绕开原站点的新路径）。
    return path;
}

// [L3] pathKey：把一条路径转成可比较的规范字符串键，用于候选去重。
// 参数：path 站序数组。
// 返回：正序与逆序中字典序较小者（保证“同一条线正反方向”得到同一键）。
// 复杂度：O(站数 * 数字位数)。
std::string pathKey(const DynamicArray<Index>& path) {
    std::string forward;
    std::string backward;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (i > 0) {
            forward += '-';
        }
        forward += std::to_string(path[i]);
    }
    for (std::size_t i = path.size(); i > 0; --i) {
        if (i < path.size()) {
            backward += '-';
        }
        backward += std::to_string(path[i - 1]);
    }
    // [L4] 三目选择字典序较小的字符串，消除正反向差异。
    return forward < backward ? forward : backward;
}

// [L3] sameStationSet：判断两条线路站点集合是否相同（不看顺序）。
// 与 audit.cpp 中的同名辅助函数逻辑一致，此处独立定义以保持翻译单元内聚。
bool sameStationSet(const Line& a, const Line& b) {
    if (a.stationCount() != b.stationCount()) {
        return false;
    }
    for (int i = 0; i < a.stationCount(); ++i) {
        bool found = false;
        for (int j = 0; j < b.stationCount(); ++j) {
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

// [L3] isStationSubset：判断 candidate 的站点是否全部被 container 包含，
// 且 candidate 严格更短（站数更少）。
// 返回：是“被包含的短线”返回 true。
// 用途：清理阶段识别“某条线只是另一条线的一段”，可直接删除。
bool isStationSubset(const Line& candidate, const Line& container) {
    if (candidate.stationCount() >= container.stationCount()) {
        return false;
    }
    for (int i = 0; i < candidate.stationCount(); ++i) {
        if (!container.containsStation(candidate.stations()[static_cast<std::size_t>(i)])) {
            return false;
        }
    }
    return true;
}

// [L3] containsDuplicateLine：判断候选线路是否与已有线路“站点集合相同”（重复线）。
// 参数：lines 已有线路；candidate 待检查候选；ignore 忽略某一下标（替换场景用）。
// 返回：存在重复返回 true。
bool containsDuplicateLine(const DynamicArray<Line>& lines, const Line& candidate,
                           int ignore = -1) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (static_cast<int>(i) == ignore) {
            continue;
        }
        if (sameStationSet(lines[i], candidate)) {
            return true;
        }
    }
    return false;
}

// [L3] makeCandidate：用一条站序路径构造一条“模板线路”。
// 参数：path 站序；color 主题色。
// 返回：Line；编号固定 0、名称 "candidate"，运营参数用统一默认值
//       （停站 30 秒、整天 300 秒发车间隔、每段 120 秒）。
// [L4] 这里直接写 stations() 与 ops()：
//      stations() 返回可修改引用，push_back 往站序里加站；
//      ops() 返回 LineOps 引用，用于填默认运营参数。
Line makeCandidate(const DynamicArray<Index>& path, std::uint32_t color) {
    Line line(0, "candidate", color);
    for (std::size_t i = 0; i < path.size(); ++i) {
        line.stations().push_back(path[i]);
    }
    line.ops().dwellSec = 30.0;
    line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
    for (std::size_t i = 1; i < path.size(); ++i) {
        line.ops().segmentRunSec.push_back(120.0);
    }
    return line;
}

// [L3] scoreMetrics：把六目标 Metrics 组合成一个代理分数（越大越好）。
// 参数：metrics 完整指标；score 权重与参考尺度。
// 返回：可行方案返回分数；不可行或 R3/R4/R5 为无穷时返回 -kInfinity（直接淘汰）。
// 公式：wCoverage*R1 - 各惩罚项/参考尺度之和；R1 低于 minCoverage 时再扣平方缺口。
// [L4] 用 -kInfinity 作为“不可接受”的哨兵，调用方比较时自然落选。
double scoreMetrics(const Metrics& metrics, const ScoreParams& score) {
    // [L4] isinf 判断 OD 指标是否为“不可达哨兵”，任一是即整方案不可接受。
    if (!metrics.feasible || std::isinf(metrics.r3) || std::isinf(metrics.r4) ||
        std::isinf(metrics.r5)) {
        return -kInfinity;
    }
    // [L4] std::max(ref, 1e-9) 防止参考尺度为 0 时除零。
    double value =
        score.wCoverage * metrics.r1 -
        score.wCost * metrics.r2 / std::max(score.refCost, 1e-9) -
        score.wTime * metrics.r3 / std::max(score.refTime, 1e-9) -
        score.wTransfer * metrics.r4 / std::max(score.refTransfer, 1e-9) -
        score.wDetour * metrics.r5 / std::max(score.refDetour, 1e-9) -
        score.wShort * metrics.r6 / std::max(score.refShort, 1e-9);
    // [L4] 软覆盖下限：覆盖率不足阈值时按缺口平方惩罚，但仍保留效率项。
    const double deficit = score.minCoverage - metrics.r1;
    if (deficit > 0.0) {
        value -= score.coveragePenalty * deficit * deficit;
    }
    return value;
}

// [L2] ScoreContext：计算线路结构惩罚所需的共享上下文。
// 成员：
//   map            只读地图指针（不拥有，由调用方保证生命周期）；
//   corridorGraph  走廊图指针；可为 nullptr（无走廊信息时跳过相关惩罚）；
//   stationSpacing 每个站点到最近站点的距离；
//   globalSpacing  全图中位数站距，作为“疏密”参照；
//   edgeIndex      “打包边键 -> 边在 map.edges() 的下标”，用于回查边属性。
// 生命期：在 buildGreedyPlan 内构造，整个搜索期间只读使用。
// [L4] 指针成员只“借用”外部对象，不负责释放（不是 RAII 所有权）。
struct ScoreContext {
    const Map* map = nullptr;
    const CorridorGraph* corridorGraph = nullptr;
    DynamicArray<double> stationSpacing;  // 每个站点到最近站点的距离
    double globalSpacing = 1.0;           // 全图中位数站距
    HashMap<std::uint64_t, int, IntHash> edgeIndex;
};

// [L3] makeScoreContext：构造评分上下文，预先算好站距与边索引。
// 参数：map 只读地图。
// 返回：ScoreContext（内含对 map 的指针，调用方须保证 map 比它活得久）。
// 算法：O(站数²) 求每个站最近站距并取中位数；O(边数) 建边键索引。
ScoreContext makeScoreContext(const Map& map) {
    ScoreContext context;
    // [L4] 保存地图地址：后续惩罚函数通过指针访问地图，避免复制整张地图。
    context.map = &map;
    const int count = map.stationCount();
    context.stationSpacing.resize(static_cast<std::size_t>(count));
    DynamicArray<double> sorted;
    sorted.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        double nearest = kInfinity;
        for (int j = 0; j < count; ++j) {
            if (i == j) {
                continue;
            }
            nearest = std::min(nearest,
                               euclideanDistance(map.station(i).position,
                                                 map.station(j).position));
        }
        context.stationSpacing[static_cast<std::size_t>(i)] = nearest;
        sorted[static_cast<std::size_t>(i)] = nearest;
    }
    if (count > 0) {
        // [L4] quickSort 接受比较器 lambda；这里按升序排，取中位数作全局站距。
        quickSort(sorted, [](double a, double b) { return a < b; });
        context.globalSpacing = std::max(1e-6, sorted[static_cast<std::size_t>(count / 2)]);
    }
    for (std::size_t i = 0; i < map.edges().size(); ++i) {
        const EdgeRecord& edge = map.edges()[i];
        // [L4] 边键打包与 evaluator/audit 一致；值存边在 edges() 的下标。
        const std::uint32_t low = static_cast<std::uint32_t>(std::min(edge.from, edge.to));
        const std::uint32_t high = static_cast<std::uint32_t>(std::max(edge.from, edge.to));
        context.edgeIndex.insert((static_cast<std::uint64_t>(low) << 32) | high,
                                 static_cast<int>(i));
    }
    // [L5] 本函数小结：一次性预处理出“站点疏密”和“边属性回查表”，
    // 供长度充足度与中段连接边惩罚复用，避免每次重复计算 O(站数²)。
    return context;
}

// [L3] lineSpacing：计算一条线路的平均站点间距（用各站到最近站的距离平均）。
// 参数：context 评分上下文；line 线路。
// 返回：平均站距；无有效站时退回全局中位数。
double lineSpacing(const ScoreContext& context, const Line& line) {
    double sum = 0.0;
    int used = 0;
    for (int i = 0; i < line.stationCount(); ++i) {
        const Index station = line.stations()[static_cast<std::size_t>(i)];
        if (station >= 0 && station < context.map->stationCount()) {
            sum += context.stationSpacing[static_cast<std::size_t>(station)];
            ++used;
        }
    }
    return used > 0 ? sum / used : context.globalSpacing;
}

// [L3] requiredStops：按线路所处区域的疏密，推导“应有多少站才算充足”。
// 参数：context 评分上下文；line 线路；score 参数（基准/上下限站数）。
// 返回：建议最少站数。
// 规则：站距越密 -> 要求站数越多；站距明显大于全局中位数（郊区/快线）
//       时放宽到 4 站或 3 站；最后夹在 [minStops, maxStops]。
int requiredStops(const ScoreContext& context, const Line& line,
                  const ScoreParams& score) {
    const double spacing = lineSpacing(context, line);
    // [L4] ratio = 全局中位站距 / 该线平均站距；越密集 ratio 越大。
    double ratio = context.globalSpacing / std::max(1e-6, spacing);
    // [L4] lround 四舍五入到最近整数；static_cast<int> 显式收窄。
    int required = static_cast<int>(std::lround(score.lineAdequacyBaseStops * ratio));
    // 站距明显大于全图典型值：按郊区接驳/快线处理，降低要求。
    if (spacing > 2.0 * context.globalSpacing) {
        required = std::min(required, 4);
    }
    if (spacing > 3.0 * context.globalSpacing) {
        required = std::min(required, 3);
    }
    // [L4] 同时夹上下限：下限防止要求过少，上限防止密集区要求过高。
    required = std::max(score.lineAdequacyMinStops,
                        std::min(score.lineAdequacyMaxStops, required));
    return required;
}

// [L3] lineWigglePenaltyInternal：线路“扭动”惩罚的内部实现。
// 参数：context 上下文；lines 线路集合；score 参数。
// 返回：加权惩罚值。
// 算法：直线度 = 首尾净位移 / 实际折线长度；低于目标时按缺口平方累计。
double lineWigglePenaltyInternal(const ScoreContext& context,
                                 const DynamicArray<Line>& lines,
                                 const ScoreParams& score) {
    if (score.wLineWiggle <= 0.0 || score.lineStraightnessTarget <= 0.0) {
        return 0.0;
    }
    double penalty = 0.0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = lines[i];
        if (line.stationCount() < 2) {
            continue;
        }
        double length = 0.0;
        for (int k = 0; k + 1 < line.stationCount(); ++k) {
            const Index a = line.stations()[static_cast<std::size_t>(k)];
            const Index b = line.stations()[static_cast<std::size_t>(k + 1)];
            double segment = context.map->edgeLength(a, b);
            // [L4] 边长度不可用（inf）或非正时，退回两端欧氏距离。
            if (std::isinf(segment) || segment <= 0.0) {
                segment = euclideanDistance(context.map->station(a).position,
                                            context.map->station(b).position);
            }
            length += segment;
        }
        if (length <= 1e-9) {
            continue;
        }
        const Vec2& first =
            context.map->station(line.stations().front()).position;
        const Vec2& last =
            context.map->station(line.stations().back()).position;
        const double net = euclideanDistance(first, last);
        // [L4] straightness ∈ (0,1]：1 表示完全笔直；越小越“来回扭动”。
        const double straightness = net / length;
        const double shortfall =
            std::max(0.0, score.lineStraightnessTarget - straightness);
        penalty += shortfall * shortfall;
    }
    return score.wLineWiggle * penalty;
}

// [L3] lineAdequacyPenaltyInternal：线路长度充足度惩罚的内部实现。
// 返回：加权惩罚值；线路站数少于其“应有站数”时按缺口平方累计。
double lineAdequacyPenaltyInternal(const ScoreContext& context,
                                   const DynamicArray<Line>& lines,
                                   const ScoreParams& score) {
    if (score.wLineAdequacy <= 0.0) {
        return 0.0;
    }
    double penalty = 0.0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = lines[i];
        if (line.stationCount() < 2) {
            continue;
        }
        const int required = requiredStops(context, line, score);
        if (line.stationCount() < required) {
            // [L4] 缺口按比例计算再平方，使少数站缺口轻、严重缺口重。
            const double shortfall =
                static_cast<double>(required - line.stationCount()) / required;
            penalty += shortfall * shortfall;
        }
    }
    return score.wLineAdequacy * penalty;
}

// [L3] lineSimilarityPenaltyInternal：线路共线 + 过近惩罚的内部实现。
// 参数：map 地图；lines 线路集合；score 参数。
// 返回：加权惩罚值（对线路对取平均）。
// 算法：对每对线路计算“共享区间比例”与“双向站点近邻比例”，加权相加取平均。
double lineSimilarityPenaltyInternal(const Map& map, const DynamicArray<Line>& lines,
                                     const ScoreParams& score) {
    if (lines.size() < 2) {
        return 0.0;
    }
    double overlapSum = 0.0;
    double proximitySum = 0.0;
    int pairs = 0;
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
            ++pairs;

            // 共线程度：两条线路共享的区间数 / 较短线路的区间数。
            int sharedEdges = 0;
            for (int ea = 0; ea + 1 < a.stationCount(); ++ea) {
                const Index a0 = a.stations()[static_cast<std::size_t>(ea)];
                const Index a1 = a.stations()[static_cast<std::size_t>(ea + 1)];
                for (int eb = 0; eb + 1 < b.stationCount(); ++eb) {
                    const Index b0 = b.stations()[static_cast<std::size_t>(eb)];
                    const Index b1 = b.stations()[static_cast<std::size_t>(eb + 1)];
                    // [L4] 同一条无向边正反都算共享；每条 a 边计一次即 break。
                    if ((a0 == b0 && a1 == b1) || (a0 == b1 && a1 == b0)) {
                        ++sharedEdges;
                        break;
                    }
                }
            }
            const int shorterEdges = std::min(a.stationCount() - 1, b.stationCount() - 1);
            if (shorterEdges > 0) {
                overlapSum += static_cast<double>(sharedEdges) / shorterEdges;
            }

            // 过近程度：一条线路的站点中，有多少落在另一条线路站点的
            // 近邻半径内；双向平均，避免短线路单方面被长线路支配。
            // [L4] lambda 按引用捕获 map/score；返回值类型由 return 语句推导。
            auto nearFraction = [&](const Line& source, const Line& target) {
                if (source.stationCount() <= 0) {
                    return 0.0;
                }
                int near = 0;
                for (int s = 0; s < source.stationCount(); ++s) {
                    const Vec2& point =
                        map.station(source.stations()[static_cast<std::size_t>(s)]).position;
                    // [L4] 初值 kInfinity，逐点取最近距离。
                    double best = kInfinity;
                    for (int t = 0; t < target.stationCount(); ++t) {
                        best = std::min(
                            best,
                            euclideanDistance(
                                point,
                                map.station(target.stations()[static_cast<std::size_t>(t)])
                                    .position));
                    }
                    if (best <= score.lineProximityDistance) {
                        ++near;
                    }
                }
                return static_cast<double>(near) / source.stationCount();
            };
            proximitySum += 0.5 * (nearFraction(a, b) + nearFraction(b, a));
        }
    }
    if (pairs <= 0) {
        return 0.0;
    }
    // [L4] 对线路对取平均，避免线路多时惩罚被无限放大。
    return score.wLineOverlap * overlapSum / pairs +
           score.wLineProximity * proximitySum / pairs;
}

// [L3] lineInteriorConnectorPenaltyInternal：线路中段使用“非道路连接边”的惩罚。
// 参数：context 上下文（需含 corridorGraph）；lines 线路集合；score 参数。
// 返回：加权惩罚值；无走廊信息或权重为 0 时返回 0。
// 规则：连接边只允许出现在线路两端（首段/末段），中段出现则惩罚。
double lineInteriorConnectorPenaltyInternal(const ScoreContext& context,
                                            const DynamicArray<Line>& lines,
                                            const ScoreParams& score) {
    // [L4] corridorGraph 可能为空指针：先判空，避免解引用空指针。
    if (context.corridorGraph == nullptr || score.wInteriorConnector <= 0.0) {
        return 0.0;
    }
    double penalty = 0.0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = lines[i];
        const int edgeCount = line.stationCount() - 1;
        if (edgeCount <= 1) {
            continue;
        }
        int interiorConnectors = 0;
        for (int k = 0; k < edgeCount; ++k) {
            // [L4] 首段与末段允许连接边接入，跳过。
            if (k == 0 || k == edgeCount - 1) {
                continue;  // 两端允许连接边接入
            }
            const Index a = line.stations()[static_cast<std::size_t>(k)];
            const Index b = line.stations()[static_cast<std::size_t>(k + 1)];
            const std::uint32_t low = static_cast<std::uint32_t>(std::min(a, b));
            const std::uint32_t high = static_cast<std::uint32_t>(std::max(a, b));
            // [L4] find 返回 const int*：找不到是 nullptr；找到则 *found 是边下标。
            const int* found =
                context.edgeIndex.find((static_cast<std::uint64_t>(low) << 32) | high);
            if (found == nullptr) {
                continue;
            }
            const std::size_t edge = static_cast<std::size_t>(*found);
            if (edge < context.corridorGraph->edgeIsRoad.size() &&
                !context.corridorGraph->edgeIsRoad[edge]) {
                ++interiorConnectors;
            }
        }
        if (interiorConnectors > 0) {
            // [L4] 惩罚随“中段连接边占比”平方增长，而不是线性。
            const double fraction =
                static_cast<double>(interiorConnectors) / std::max(1, edgeCount);
            penalty += fraction * fraction;
        }
    }
    return score.wInteriorConnector * penalty;
}

// [L3] scorePlan：把一个方案的总代理分数聚合成一个数（越大越好）。
// 组成：六目标代理分数 scoreMetrics - 四项结构惩罚（相似度/充足度/扭动/中段连接）。
// 调用方：生长阶段、局部搜索、清理阶段都用它做接受/排序依据。
double scorePlan(const ScoreContext& context, const DynamicArray<Line>& lines,
                 const Metrics& metrics, const ScoreParams& score) {
    return scoreMetrics(metrics, score) -
           lineSimilarityPenaltyInternal(*context.map, lines, score) -
           lineAdequacyPenaltyInternal(context, lines, score) -
           lineWigglePenaltyInternal(context, lines, score) -
           lineInteriorConnectorPenaltyInternal(context, lines, score);
}

// [L3] recomputeCovered：根据当前线路集合重算“站点是否被覆盖”标记。
// 参数：map 地图；lines 线路集合；covered 输出参数（可修改的标记数组）。
// [L4] covered 通过非 const 引用传入，函数内部直接写入调用方的数组。
void recomputeCovered(const Map& map, const DynamicArray<Line>& lines,
                      DynamicArray<unsigned char>& covered) {
    for (int i = 0; i < map.stationCount(); ++i) {
        covered[static_cast<std::size_t>(i)] = 0;
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        for (std::size_t j = 0; j < lines[i].stations().size(); ++j) {
            covered[static_cast<std::size_t>(lines[i].stations()[j])] = 1;
        }
    }
}

}  // namespace

// [L3] lineSimilarityPenalty：对外暴露的线路相似度惩罚（供测试/实验）。
// 直接转调内部实现，避免外部依赖 ScoreContext。
double lineSimilarityPenalty(const Map& map, const DynamicArray<Line>& lines,
                             const ScoreParams& score) {
    return lineSimilarityPenaltyInternal(map, lines, score);
}

// [L3] lineAdequacyPenalty：对外暴露的长度充足度惩罚。
// 内部先构造评分上下文（含站距统计）再计算。
double lineAdequacyPenalty(const Map& map, const DynamicArray<Line>& lines,
                           const ScoreParams& score) {
    return lineAdequacyPenaltyInternal(makeScoreContext(map), lines, score);
}

// [L3] lineWigglePenalty：对外暴露的线路扭动惩罚。
double lineWigglePenalty(const Map& map, const DynamicArray<Line>& lines,
                         const ScoreParams& score) {
    return lineWigglePenaltyInternal(makeScoreContext(map), lines, score);
}

// [L3] buildGreedyPlan：规划搜索主入口（贪心生长 → 局部搜索 → 清理）。
// 参数与返回见 search.h 的接口说明。
// 整体流程：
//   A. 校验站点/权重；建立时间预算闭包 timeUp；
//   B. 建走廊图与候选池（走廊 + 锚点 + 极端点 + 扇区 + OD 对）；
//   C. 贪心生长：每步选“静态分数提升最大且连通”的候选；
//   D. 计算基准指标与基准分数；
//   E. 局部搜索：6 类移动，先静态预筛再完整 OD 评价；
//   F. 清理：重复线/被包含短线/同向贯通/冗余线；
//   G. 收尾统计耗时。
PlanResult buildGreedyPlan(const Map& map, const WeightResult& weights,
                           const DemandResult& demand, const EvalParams& params,
                           const SearchParams& search) {
    PlanResult result;
    const int stationCount = map.stationCount();
    // [L4] 前置校验：站点太少或权重数组与站点数不一致时直接返回空结果。
    if (stationCount < 2 || static_cast<int>(weights.weights.size()) != stationCount) {
        return result;
    }

    // [L4] planStart 是整个搜索的计时起点；timeUp 闭包据此判断是否超预算。
    // [L4] auto：由 now() 的返回类型推导 planStart 的具体类型，无需手写 time_point。
    const auto planStart = std::chrono::steady_clock::now();
    // [L4] auto 推导 lambda 的闭包类型——每个 lambda 都有一个编译器生成的唯一类型，
    //      无法（也不必）手写；[&] 表示按引用捕获 planStart/search 等外部变量。
    auto timeUp = [&]() {
        // [L4] timeBudgetMs <= 0 表示不限时，永不超时。
        if (search.timeBudgetMs <= 0) {
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(now - planStart).count() >=
               search.timeBudgetMs;
    };

    ScoreContext context = makeScoreContext(map);
    CorridorOptions corridorOptions;
    corridorOptions.corridorEdgeRatio = search.corridorEdgeRatio;
    // [L4] 走廊图是局部值；context 借它的地址，因此它必须活到搜索结束。
    const CorridorGraph corridorGraph =
        buildStationCorridorGraph(map, weights, demand, corridorOptions);
    if (corridorGraph.roadEdgeCount > 0) {
        context.corridorGraph = &corridorGraph;
    }

    // [L4] 调色板：按候选序号取色，让最终线路颜色各异、便于查看。
    const std::uint32_t palette[] = {0xef4444u, 0x2563ebu, 0x16a34au, 0xf59e0bu,
                                     0x7c3aedu, 0x0891b2u, 0xdb2777u, 0x65a30du};
    DynamicArray<Line> candidates;
    // [L4] seen 用“规范路径键”做去重；Fnv1aHash 负责字符串哈希。
    HashMap<std::string, unsigned char, Fnv1aHash> seen;

    // [L4] addCandidate 是 lambda：把 (a,b) 的最短路加入候选池，已满/过短/重复则跳过。
    auto addCandidate = [&](Index a, Index b) {
        if (static_cast<int>(candidates.size()) >= search.candidateLimit) {
            return;
        }
        const DynamicArray<Index> path = shortestPath(map, a, b);
        // [L4] std::max(2, minLineStations)：候选至少 2 站。
        if (static_cast<int>(path.size()) < std::max(2, search.minLineStations)) {
            return;
        }
        const std::string key = pathKey(path);
        if (seen.contains(key)) {
            return;
        }
        seen.insert(key, 1);
        // [L4] 用候选数对 8 取模轮换调色板颜色。
        candidates.push_back(makeCandidate(path, palette[candidates.size() % 8]));
    };

    // [L4] addPathCandidate 是“已有路径”版本：用于走廊候选直接入池。
    auto addPathCandidate = [&](const DynamicArray<Index>& path) {
        if (static_cast<int>(candidates.size()) >= search.candidateLimit) {
            return;
        }
        if (static_cast<int>(path.size()) < std::max(2, search.minLineStations)) {
            return;
        }
        const std::string key = pathKey(path);
        if (seen.contains(key)) {
            return;
        }
        seen.insert(key, 1);
        candidates.push_back(makeCandidate(path, palette[candidates.size() % 8]));
    };

    // 走廊候选先进入池子：线路优先沿主/次干道贯通，
    // 任意锚点最短路只作为补充。
    if (search.useCorridorCandidates) {
        // [L4] 返回“多条路径”的二维数组：每条路径是一组站点下标。
        const DynamicArray<DynamicArray<Index>> corridorPaths =
            buildCorridorLineCandidates(map, corridorGraph, search.corridorTurnDeg,
                                        search.corridorCandidateLimit);
        for (std::size_t i = 0; i < corridorPaths.size(); ++i) {
            addPathCandidate(corridorPaths[i]);
        }
    }

    // [L4] corridorOnly 模式只用走廊候选，跳过下面的锚点/最短路候选生成。
    if (!search.corridorOnly) {
    DynamicArray<int> anchors;
    // [L4] addAnchor 去重地把一个站点加入锚点集合。
    auto addAnchor = [&anchors, stationCount](int index) {
        if (index < 0 || index >= stationCount) {
            return;
        }
        for (std::size_t i = 0; i < anchors.size(); ++i) {
            if (anchors[i] == index) {
                return;
            }
        }
        anchors.push_back(index);
    };

    DynamicArray<int> order;
    for (int i = 0; i < stationCount; ++i) {
        order.push_back(i);
    }
    // [L4] 按权重降序排序；lambda 捕获 weights 的引用。
    quickSort(order, [&weights](int a, int b) {
        return weights.weights[static_cast<std::size_t>(a)] >
               weights.weights[static_cast<std::size_t>(b)];
    });
    // [L4] 取前 topStations 个高权重站点作锚点（至少 2 个）。
    const int topCount = std::max(2, std::min(search.topStations, stationCount));
    for (int i = 0; i < topCount; ++i) {
        addAnchor(order[static_cast<std::size_t>(i)]);
    }

    // 额外锚点：从全局中心出发做最远点采样，保证外围站点进入候选池。
    if (search.extraAnchors > 0) {
        // [L4] 先找离全局中心最远的站点作为第一个额外锚点。
        int first = 0;
        double farthest = -1.0;
        for (int i = 0; i < stationCount; ++i) {
            const double d =
                euclideanDistance(map.station(i).position, weights.globalCenter);
            if (d > farthest) {
                farthest = d;
                first = i;
            }
        }
        addAnchor(first);
        // [L4] 最远点采样：每次选“离已选锚点集合最近距离最大”的站点。
        for (int extra = 0; extra < search.extraAnchors; ++extra) {
            int chosen = -1;
            double chosenDistance = -1.0;
            for (int i = 0; i < stationCount; ++i) {
                double nearest = kInfinity;
                for (std::size_t a = 0; a < anchors.size(); ++a) {
                    nearest = std::min(
                        nearest,
                        euclideanDistance(map.station(i).position,
                                          map.station(anchors[a]).position));
                }
                if (nearest > chosenDistance) {
                    chosenDistance = nearest;
                    chosen = i;
                }
            }
            const std::size_t before = anchors.size();
            addAnchor(chosen);
            // [L4] 若 addAnchor 没能新增（已选过），说明采样收敛，提前结束。
            if (anchors.size() == before) {
                break;
            }
        }
    }

    // 方向多样性种子：先放入跨城/跨轴的候选，避免锚点对排序把候选池
    // 全部塞满同一方向。网格图中这会显式提供南北向候选。
    auto addExtremePair = [&](Index a, Index b) {
        if (a >= 0 && b >= 0 && a != b) {
            addCandidate(a, b);
        }
    };
    int minX = -1;
    int maxX = -1;
    int minY = -1;
    int maxY = -1;
    int minSum = -1;
    int maxSum = -1;
    int minDiff = -1;
    int maxDiff = -1;
    // [L4] 扫描所有站点，找 x/y、x+y、x-y 四个方向上的极值点，
    //      每个方向取一对极值点，生成“横跨全图”的候选，保证方向多样。
    for (int i = 0; i < stationCount; ++i) {
        const Vec2 p = map.station(i).position;
        if (minX < 0 || p.x < map.station(minX).position.x) minX = i;
        if (maxX < 0 || p.x > map.station(maxX).position.x) maxX = i;
        if (minY < 0 || p.y < map.station(minY).position.y) minY = i;
        if (maxY < 0 || p.y > map.station(maxY).position.y) maxY = i;
        if (minSum < 0 || p.x + p.y < map.station(minSum).position.x +
                                           map.station(minSum).position.y)
            minSum = i;
        if (maxSum < 0 || p.x + p.y > map.station(maxSum).position.x +
                                           map.station(maxSum).position.y)
            maxSum = i;
        if (minDiff < 0 || p.x - p.y < map.station(minDiff).position.x -
                                           map.station(minDiff).position.y)
            minDiff = i;
        if (maxDiff < 0 || p.x - p.y > map.station(maxDiff).position.x -
                                           map.station(maxDiff).position.y)
            maxDiff = i;
    }
    addExtremePair(minX, maxX);
    addExtremePair(minY, maxY);
    addExtremePair(minSum, maxSum);
    addExtremePair(minDiff, maxDiff);

    // [L4] 扇区采样：以全局中心为原点分 8 个扇区，每扇区取最远站点，
    //      再让相对扇区两两配对（如 0 与 4），产生穿过中心的候选。
    constexpr int kSectors = 8;
    constexpr double kTwoPi = 6.28318530717958647692;
    int sectorStation[kSectors];
    double sectorDistance[kSectors];
    for (int s = 0; s < kSectors; ++s) {
        sectorStation[s] = -1;
        sectorDistance[s] = -1.0;
    }
    for (int i = 0; i < stationCount; ++i) {
        const Vec2 delta{map.station(i).position.x - weights.globalCenter.x,
                         map.station(i).position.y - weights.globalCenter.y};
        const double distance = std::sqrt(delta.x * delta.x + delta.y * delta.y);
        if (distance < 1e-9) {
            continue;
        }
        double angle = std::atan2(delta.y, delta.x);
        // [L4] atan2 返回 [-π, π]；加 2π 把负角折到 [0, 2π)。
        if (angle < 0.0) {
            angle += kTwoPi;
        }
        int sector = static_cast<int>(angle / (kTwoPi / kSectors));
        // [L4] 夹到 [0, kSectors-1]，防止角度恰好 2π 时越界。
        sector = std::max(0, std::min(kSectors - 1, sector));
        if (distance > sectorDistance[sector]) {
            sectorDistance[sector] = distance;
            sectorStation[sector] = i;
        }
    }
    for (int s = 0; s < kSectors / 2; ++s) {
        addExtremePair(sectorStation[s], sectorStation[s + kSectors / 2]);
    }

    // [L4] 锚点两两组合，生成候选线路。
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        for (std::size_t j = i + 1; j < anchors.size(); ++j) {
            addCandidate(anchors[i], anchors[j]);
        }
    }

    // [L2] OdPair：局部结构体，表示一个站点对及其 OD 需求。
    // 用途：把需求大的站点对也变成候选线路，保证高需求方向有直达服务。
    struct OdPair {
        int a = 0;
        int b = 0;
        double od = 0.0;
    };
    DynamicArray<OdPair> pairs;
    const int demandCount = demand.stationCount;
    if (demandCount == stationCount) {
        for (int i = 0; i < stationCount; ++i) {
            for (int j = i + 1; j < stationCount; ++j) {
                const double od =
                    demand.od[static_cast<std::size_t>(i) * stationCount +
                              static_cast<std::size_t>(j)];
                if (od > 0.0) {
                    pairs.push_back(OdPair{i, j, od});
                }
            }
        }
        // [L4] 按 OD 需求降序排序，优先为需求大的站点对生成直达候选。
        quickSort(pairs, [](const OdPair& a, const OdPair& b) { return a.od > b.od; });
        const int demandCandidates = std::min(static_cast<int>(pairs.size()),
                                              search.topStations * 4);
        for (int i = 0; i < demandCandidates; ++i) {
            addCandidate(pairs[static_cast<std::size_t>(i)].a,
                         pairs[static_cast<std::size_t>(i)].b);
        }
    }

    }  // !corridorOnly

    // [L4] 依据全图总成本、总权重、平均 OD 距离推导评分参考尺度，
    //      让代理分数的各项量纲可比（否则成本/time 会压过覆盖率）。
    ScoreParams scoreParams = search.score;
    double totalEdgeCost = 0.0;
    for (std::size_t i = 0; i < map.edges().size(); ++i) {
        totalEdgeCost += map.edges()[i].unitCost * map.edges()[i].length;
    }
    double totalWeight = 0.0;
    for (int i = 0; i < stationCount; ++i) {
        totalWeight += weights.weights[static_cast<std::size_t>(i)];
    }
    scoreParams.refCost =
        std::max(1.0, totalEdgeCost + params.kStation * totalWeight);

    double sumOd = 0.0;
    double sumOdDistance = 0.0;
    if (demand.stationCount == stationCount) {
        for (int i = 0; i < stationCount; ++i) {
            for (int j = i + 1; j < stationCount; ++j) {
                const double od =
                    demand.od[static_cast<std::size_t>(i) * stationCount +
                              static_cast<std::size_t>(j)];
                if (od <= 0.0) {
                    continue;
                }
                sumOd += od;
                sumOdDistance += od * euclideanDistance(map.station(i).position,
                                                        map.station(j).position);
            }
        }
    }
    // [L4] 平均直线距离；无需求时取 0，refTime 的下限由 std::max(1.0, ...) 保证。
    const double averageDistance = sumOd > 0.0 ? sumOdDistance / sumOd : 0.0;
    scoreParams.refTime = std::max(
        1.0, averageDistance * params.ops.segmentRunSec + params.ops.headwaySec * 0.5 +
                 params.ops.dwellSec);

    // [L4] staticParams：生长阶段的“便宜评价”参数——关闭 OD 计算，
    //      只用统一运营参数与 CoveredStations 连通性。这就是静态预筛。
    EvalParams staticParams = params;
    staticParams.evaluateOd = false;
    staticParams.overrideLineOps = true;
    staticParams.connectivity = ConnectivityRequirement::CoveredStations;

    DynamicArray<Line> current;
    DynamicArray<int> currentCandidates;  // 当前线路对应的候选下标
    DynamicArray<unsigned char> covered;
    covered.resize(static_cast<std::size_t>(stationCount));
    for (int i = 0; i < stationCount; ++i) {
        covered[static_cast<std::size_t>(i)] = 0;
    }
    // [L4] used 标记候选是否已被选中，避免重复加入。
    DynamicArray<unsigned char> used;
    used.resize(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        used[i] = 0;
    }

    // ===== C. 贪心生长 =====
    double currentR1 = 0.0;
    for (int step = 0; step < search.maxLines; ++step) {
        if (timeUp()) {
            break;
        }
        int best = -1;
        double bestScore = -kInfinity;
        double bestGain = 0.0;
        double bestR1 = 0.0;
        for (std::size_t c = 0; c < candidates.size(); ++c) {
            if (timeUp()) {
                break;
            }
            if (used[c]) {
                continue;
            }
            const Line& candidate = candidates[c];
            // [L4] 跳过“站点集合重复”的候选。
            if (containsDuplicateLine(current, candidate)) {
                continue;
            }
            // [L4] 连通性保持：非第一条线时，候选必须与已覆盖站点至少共享一站，
            //      避免生成彼此孤立的线路碎片。
            if (!current.empty()) {
                bool shares = false;
                for (std::size_t i = 0; i < candidate.stations().size(); ++i) {
                    if (covered[static_cast<std::size_t>(candidate.stations()[i])]) {
                        shares = true;
                        break;
                    }
                }
                if (!shares) {
                    continue;
                }
            }

            // [L4] trial = current + candidate 的副本；只对副本做静态评价。
            DynamicArray<Line> trial = current;
            trial.push_back(candidate);
            ++result.candidatesEvaluated;
            const Metrics metrics = evaluate(map, trial, weights, demand, staticParams);
            if (!metrics.feasible) {
                continue;
            }
            const double gain = metrics.r1 - currentR1;
            // [L4] 覆盖增量太小视为无收益，跳过（minCoverageGain 默认 1e-9）。
            if (gain <= search.minCoverageGain) {
                continue;
            }
            // 生长阶段也使用同一个代理分数：覆盖、成本、绕行、短线 + 软覆盖下限。
            // R3/R4 在 staticParams 下为 0，不参与生长，交给最终局部搜索。
            const double score = scorePlan(context, trial, metrics, scoreParams);
            // [L4] 选分数最高者；分数相同（浮点差 <=1e-12）时选覆盖增量更大的。
            if (score > bestScore + 1e-12 ||
                (std::fabs(score - bestScore) <= 1e-12 && gain > bestGain)) {
                best = static_cast<int>(c);
                bestScore = score;
                bestGain = gain;
                bestR1 = metrics.r1;
            }
        }
        if (best < 0) {
            break;  // 没有可提升的候选，停止生长。
        }
        const Line& chosen = candidates[static_cast<std::size_t>(best)];
        current.push_back(chosen);
        currentCandidates.push_back(best);
        used[static_cast<std::size_t>(best)] = 1;
        for (std::size_t i = 0; i < chosen.stations().size(); ++i) {
            covered[static_cast<std::size_t>(chosen.stations()[i])] = 1;
        }
        currentR1 = bestR1;
        ++result.steps;
    }
    // [L5] 生长阶段小结：每步只算静态指标（关闭 OD），选覆盖增量与代理分数俱佳、
    // 且能保持连通的候选；R3/R4/R5 留到最终完整评价，避免每步都跑昂贵路由。

    // [L4] finalParams：完整评价参数——打开 OD 计算，得到真正的 R3/R4/R5。
    EvalParams finalParams = params;
    finalParams.evaluateOd = true;
    finalParams.overrideLineOps = true;
    finalParams.connectivity = ConnectivityRequirement::CoveredStations;
    result.baseMetrics = evaluate(map, current, weights, demand, finalParams);
    result.metrics = result.baseMetrics;
    result.score = scorePlan(context, current, result.metrics, scoreParams);

    // ===== E. 局部搜索 =====
    if (search.enableLocalSearch && !current.empty() &&
        search.localSearchBudget > 0) {
        // [L4] localStatic：局部搜索里的“静态评价”参数，用于预筛。
        EvalParams localStatic = params;
        localStatic.evaluateOd = false;
        localStatic.overrideLineOps = true;
        localStatic.connectivity = ConnectivityRequirement::CoveredStations;
        const Metrics currentStaticMetrics =
            evaluate(map, current, weights, demand, localStatic);
        double currentStaticScore =
            scorePlan(context, current, currentStaticMetrics, scoreParams);

        double currentScore = result.score;
        int evaluations = 0;
        bool improved = true;

        // 先用便宜静态指标过滤，再对候选做完整 OD 评价。
        // [L4] evaluateTrial 是个带状态的闭包：返回 false 表示该候选被跳过
        //      （超时/预筛未通过）；返回 true 时 metrics 是完整 OD 指标。
        auto evaluateTrial = [&](const DynamicArray<Line>& trial, Metrics& metrics,
                                 double& trialStatic) {
            if (timeUp()) {
                return false;
            }
            const Metrics staticMetrics =
                evaluate(map, trial, weights, demand, localStatic);
            trialStatic = scorePlan(context, trial, staticMetrics, scoreParams);
            // [L4] 预筛：静态分数 + 边距仍低于当前静态分数，就不值得做完整评价。
            if (search.prefilter &&
                trialStatic + search.prefilterMargin < currentStaticScore) {
                return false;
            }
            ++evaluations;
            ++result.candidatesEvaluated;
            // [L4] 通过预筛才做昂贵的完整 OD 评价。
            metrics = evaluate(map, trial, weights, demand, finalParams);
            return true;
        };
        while (improved && evaluations < search.localSearchBudget && !timeUp()) {
            improved = false;

            // 1) 尝试加入候选线路：必须与已覆盖站点共享至少一个站。
            for (std::size_t c = 0; c < candidates.size(); ++c) {
                if (evaluations >= search.localSearchBudget) {
                    break;
                }
                if (used[c] || static_cast<int>(current.size()) >= search.maxLines) {
                    continue;
                }
                const Line& candidate = candidates[c];
                if (containsDuplicateLine(current, candidate)) {
                    continue;
                }
                bool shares = current.empty();
                for (std::size_t i = 0; i < candidate.stations().size() && !shares; ++i) {
                    shares = covered[static_cast<std::size_t>(candidate.stations()[i])] != 0;
                }
                if (!shares) {
                    continue;
                }
                DynamicArray<Line> trial = current;
                trial.push_back(candidate);
                Metrics metrics;
                double trialStatic = 0.0;
                if (!evaluateTrial(trial, metrics, trialStatic)) {
                    continue;
                }
                const double score = scorePlan(context, trial, metrics, scoreParams);
                // [L4] 只有分数严格提升（>1e-9）才接受，避免浮点抖动导致死循环。
                if (score > currentScore + 1e-9) {
                    // [L4] 移动赋值：trial 的内容被搬进 current，避免深拷贝。
                    current = static_cast<DynamicArray<Line>&&>(trial);
                    used[c] = 1;
                    currentCandidates.push_back(static_cast<int>(c));
                    for (std::size_t i = 0; i < candidate.stations().size(); ++i) {
                        covered[static_cast<std::size_t>(candidate.stations()[i])] = 1;
                    }
                    currentScore = score;
                    currentStaticScore = trialStatic;
                    result.metrics = metrics;
                    ++result.localMoves;
                    improved = true;
                    break;
                }
            }
            if (improved) {
                continue;
            }

            // 2) 端点延长：沿地图边向线路外延伸一个站。
            for (std::size_t lineIndex = 0; lineIndex < current.size() && !improved; ++lineIndex) {
                const Line& base = current[lineIndex];
                if (base.stationCount() < 2) {
                    continue;
                }
                for (int side = 0; side < 2 && !improved; ++side) {
                    const Index endpoint = side == 0 ? base.stations()[0]
                                                     : base.stations()[base.stations().size() - 1];
                    const DynamicArray<AdjEdge>& neighbors = map.neighbors(endpoint);
                    for (std::size_t n = 0; n < neighbors.size() && !improved; ++n) {
                        if (evaluations >= search.localSearchBudget) {
                            break;
                        }
                        const Index next = neighbors[n].to;
                        // [L4] 不允许把已有站点再加一次（会破坏简单路径）。
                        if (base.containsStation(next)) {
                            continue;
                        }
                        DynamicArray<Index> stops;
                        if (side == 0) {
                            stops.push_back(next);
                        }
                        for (std::size_t i = 0; i < base.stations().size(); ++i) {
                            stops.push_back(base.stations()[i]);
                        }
                        if (side != 0) {
                            stops.push_back(next);
                        }
                        Line extended = base;
                        extended.setStations(static_cast<DynamicArray<Index>&&>(stops));
                        DynamicArray<Line> trial = current;
                        trial[lineIndex] = static_cast<Line&&>(extended);
                        Metrics metrics;
                double trialStatic = 0.0;
                if (!evaluateTrial(trial, metrics, trialStatic)) {
                    continue;
                }
                        const double score = scorePlan(context, trial, metrics, scoreParams);
                        if (score > currentScore + 1e-9) {
                            used[static_cast<std::size_t>(currentCandidates[lineIndex])] = 0;
                            current = static_cast<DynamicArray<Line>&&>(trial);
                            // [L4] 延长可能新增覆盖站，整体重算覆盖标记最稳妥。
                            recomputeCovered(map, current, covered);
                            currentScore = score;
                    currentStaticScore = trialStatic;
                            result.metrics = metrics;
                            ++result.localMoves;
                            improved = true;
                        }
                    }
                }
            }
            if (improved) {
                continue;
            }

            // 3) 端点缩短：去掉线路首/尾一个站。
            for (std::size_t lineIndex = 0; lineIndex < current.size() && !improved; ++lineIndex) {
                const Line& base = current[lineIndex];
                // [L4] 已到最短站数（至少 2 站）时不再缩短。
                if (base.stationCount() <= std::max(2, search.minLineStations)) {
                    continue;
                }
                for (int side = 0; side < 2 && !improved; ++side) {
                    if (evaluations >= search.localSearchBudget) {
                        break;
                    }
                    DynamicArray<Index> stops;
                    if (side == 0) {
                        // [L4] 去掉首站：从下标 1 开始复制。
                        for (std::size_t i = 1; i < base.stations().size(); ++i) {
                            stops.push_back(base.stations()[i]);
                        }
                    } else {
                        // [L4] 去掉末站：复制到 size-2 为止。
                        for (std::size_t i = 0; i + 1 < base.stations().size(); ++i) {
                            stops.push_back(base.stations()[i]);
                        }
                    }
                    Line shortened = base;
                    shortened.setStations(static_cast<DynamicArray<Index>&&>(stops));
                    DynamicArray<Line> trial = current;
                    trial[lineIndex] = static_cast<Line&&>(shortened);
                    Metrics metrics;
                double trialStatic = 0.0;
                if (!evaluateTrial(trial, metrics, trialStatic)) {
                    continue;
                }
                    const double score = scorePlan(context, trial, metrics, scoreParams);
                    if (score > currentScore + 1e-9) {
                        used[static_cast<std::size_t>(currentCandidates[lineIndex])] = 0;
                        current = static_cast<DynamicArray<Line>&&>(trial);
                        recomputeCovered(map, current, covered);
                        currentScore = score;
                    currentStaticScore = trialStatic;
                        result.metrics = metrics;
                        ++result.localMoves;
                        improved = true;
                    }
                }
            }
            if (improved) {
                continue;
            }

            // 4) 中段重构：取线路上两个非相邻站，禁止原线路站点（端点除外）后
            //    求替代路径，替换中间段。
            int rerouteTries = 0;
            DynamicArray<unsigned char> forbidden;
            forbidden.resize(static_cast<std::size_t>(stationCount));
            for (std::size_t lineIndex = 0;
                 lineIndex < current.size() && !improved; ++lineIndex) {
                const Line& base = current[lineIndex];
                if (base.stationCount() < 3) {
                    continue;
                }
                // [L4] i、j 是两个非相邻站（j >= i+2），尝试用新路径替换中间段。
                for (std::size_t i = 0; i + 2 < base.stations().size() && !improved; ++i) {
                    for (std::size_t j = i + 2; j < base.stations().size() && !improved;
                         ++j) {
                        // [L4] 限制尝试次数与评价次数，防止中段重构过慢。
                        if (rerouteTries >= 40 ||
                            evaluations >= search.localSearchBudget) {
                            break;
                        }
                        ++rerouteTries;
                        for (int s = 0; s < stationCount; ++s) {
                            forbidden[static_cast<std::size_t>(s)] = 0;
                        }
                        // [L4] 先把整条线站点设为禁行，再放开两个端点 a/b。
                        for (std::size_t k = 0; k < base.stations().size(); ++k) {
                            forbidden[static_cast<std::size_t>(base.stations()[k])] = 1;
                        }
                        const Index a = base.stations()[i];
                        const Index b = base.stations()[j];
                        forbidden[static_cast<std::size_t>(a)] = 0;
                        forbidden[static_cast<std::size_t>(b)] = 0;
                        const DynamicArray<Index> alternative =
                            shortestPathAvoiding(map, a, b, forbidden);
                        if (alternative.size() < 2) {
                            continue;
                        }
                        // [L4] 拼接：原线 a 之前 + 替代路径（跳过重复的 a）+ 原线 b 之后。
                        DynamicArray<Index> stops;
                        for (std::size_t k = 0; k <= i; ++k) {
                            stops.push_back(base.stations()[k]);
                        }
                        for (std::size_t k = 1; k < alternative.size(); ++k) {
                            stops.push_back(alternative[k]);
                        }
                        for (std::size_t k = j + 1; k < base.stations().size(); ++k) {
                            stops.push_back(base.stations()[k]);
                        }
                        Line rerouted = base;
                        rerouted.setStations(static_cast<DynamicArray<Index>&&>(stops));
                        DynamicArray<Line> trial = current;
                        trial[lineIndex] = static_cast<Line&&>(rerouted);
                        Metrics metrics;
                double trialStatic = 0.0;
                if (!evaluateTrial(trial, metrics, trialStatic)) {
                    continue;
                }
                        const double score = scorePlan(context, trial, metrics, scoreParams);
                        if (score > currentScore + 1e-9) {
                            used[static_cast<std::size_t>(currentCandidates[lineIndex])] = 0;
                            current = static_cast<DynamicArray<Line>&&>(trial);
                            recomputeCovered(map, current, covered);
                            currentScore = score;
                    currentStaticScore = trialStatic;
                            result.metrics = metrics;
                            ++result.localMoves;
                            improved = true;
                        }
                    }
                }
            }
            if (improved) {
                continue;
            }

            // 5) 整线替换：保持线路数不变，用候选线替换现有线路。
            for (std::size_t replaceAt = 0;
                 replaceAt < current.size() && !improved; ++replaceAt) {
                for (std::size_t c = 0; c < candidates.size() && !improved; ++c) {
                    if (evaluations >= search.localSearchBudget) {
                        break;
                    }
                    if (used[c]) {
                        continue;
                    }
                    DynamicArray<Line> trial = current;
                    trial[replaceAt] = candidates[c];
                    Metrics metrics;
                double trialStatic = 0.0;
                if (!evaluateTrial(trial, metrics, trialStatic)) {
                    continue;
                }
                    const double score = scorePlan(context, trial, metrics, scoreParams);
                    if (score > currentScore + 1e-9) {
                        // [L4] 交换 used 标记：放开旧候选、占用新候选。
                        used[static_cast<std::size_t>(
                            currentCandidates[replaceAt])] = 0;
                        used[c] = 1;
                        currentCandidates[replaceAt] = static_cast<int>(c);
                        current = static_cast<DynamicArray<Line>&&>(trial);
                        recomputeCovered(map, current, covered);
                        currentScore = score;
                    currentStaticScore = trialStatic;
                        result.metrics = metrics;
                        ++result.localMoves;
                        improved = true;
                    }
                }
            }
            if (improved) {
                continue;
            }

            // 6) 尝试删除线路；删除后仍须满足 CoveredStations 连通。
            for (std::size_t removeAt = 0; removeAt < current.size(); ++removeAt) {
                if (evaluations >= search.localSearchBudget) {
                    break;
                }
                DynamicArray<Line> trial;
                for (std::size_t i = 0; i < current.size(); ++i) {
                    if (i != removeAt) {
                        trial.push_back(current[i]);
                    }
                }
                Metrics metrics;
                double trialStatic = 0.0;
                if (!evaluateTrial(trial, metrics, trialStatic)) {
                    continue;
                }
                const double score = scorePlan(context, trial, metrics, scoreParams);
                if (score > currentScore + 1e-9) {
                    used[static_cast<std::size_t>(
                        currentCandidates[removeAt])] = 0;
                    current = static_cast<DynamicArray<Line>&&>(trial);
                    // [L4] 线路数组缩短后，候选下标数组同步删除对应项。
                    currentCandidates.erase(removeAt);
                    recomputeCovered(map, current, covered);
                    currentScore = score;
                    currentStaticScore = trialStatic;
                    result.metrics = metrics;
                    ++result.localMoves;
                    improved = true;
                    break;
                }
            }
        }
        result.score = currentScore;
        // [L5] 局部搜索小结：按 加线→延长→缩短→中段重构→整线替换→删线 的顺序
        // 反复尝试；每次候选先静态预筛、仅在通过时做完整 OD 评价；接受条件是
        // 代理分数严格提升。整个循环受 timeBudgetMs 与 localSearchBudget 双重约束。
    }

    // 线路级清理：先消除重复线，再尝试同向贯通，最后删除冗余线。
    // 这些操作直接针对“短线碎片/重复线/本应贯通却断开”的结构问题，
    // 与按站增删的局部搜索互补。
    if (search.enableCleanup && !current.empty() && search.cleanupBudget > 0) {
        // [L4] 清理阶段直接用完整评价（evaluateOd=true），只对少量结构改动评估。
        EvalParams cleanupParams = finalParams;
        cleanupParams.evaluateOd = true;
        double cleanupScore = result.score;
        int cleanupEvaluations = 0;
        bool changed = true;
        int guard = 0;

        // [L4] guard 是外层保护，防止某些边改边不收敛的极端情况无限循环。
        while (changed && cleanupEvaluations < search.cleanupBudget && guard < 64 &&
               !timeUp()) {
            changed = false;
            ++guard;

            // 1) 重复线路：站点集合相同，保留第一条，其余直接删除。
            //    重复线只会增加建设/站台成本，不提供新的覆盖或连通性。
            bool removedDuplicate = false;
            for (std::size_t i = 0; i < current.size() && !removedDuplicate; ++i) {
                for (std::size_t j = i + 1; j < current.size(); ++j) {
                    if (!sameStationSet(current[i], current[j])) {
                        continue;
                    }
                    // [L4] erase(j) 把后面元素前移；这里按结构问题直接删，不再评价
                    //      （删除重复线必然不降低覆盖/连通性、只降成本）。
                    current.erase(j);
                    ++result.duplicateLinesRemoved;
                    removedDuplicate = true;
                    break;
                }
            }
            if (removedDuplicate) {
                result.metrics = evaluate(map, current, weights, demand, cleanupParams);
                cleanupScore = scorePlan(context, current, result.metrics, scoreParams);
                changed = true;
                continue;
            }

            // 2) 被完全包含的短线：例如某条线只是另一条线的一段。
            //    它不增加新站点或新边，只增加成本与短线惩罚，直接删除。
            bool removedSubset = false;
            for (std::size_t i = 0; i < current.size() && !removedSubset; ++i) {
                for (std::size_t j = 0; j < current.size(); ++j) {
                    if (i == j) {
                        continue;
                    }
                    if (!isStationSubset(current[i], current[j])) {
                        continue;
                    }
                    current.erase(i);
                    ++result.redundantLinesRemoved;
                    removedSubset = true;
                    break;
                }
            }
            if (removedSubset) {
                result.metrics = evaluate(map, current, weights, demand, cleanupParams);
                cleanupScore = scorePlan(context, current, result.metrics, scoreParams);
                changed = true;
                continue;
            }

            // 3) 同向贯通：两条线在端点相接、合并后仍是简单路径，
            //    且转角不超过阈值时，尝试合并为一条线。
            for (std::size_t i = 0; i < current.size() && !changed; ++i) {
                for (std::size_t j = i + 1; j < current.size() && !changed; ++j) {
                    if (cleanupEvaluations >= search.cleanupBudget) {
                        break;
                    }
                    Line merged;
                    double turn = 180.0;
                    // [L4] mergeLinePair 在公共端点寻找最小转角合法合并；
                    //      &turn 把 turn 的地址传入（输出参数）。
                    if (!mergeLinePair(map, current[i], current[j], merged, &turn)) {
                        continue;
                    }
                    // [L4] 转角过大（明显折返/拐弯）的合并不算“同向贯通”，跳过。
                    if (turn > search.maxMergeTurnDeg) {
                        continue;
                    }
                    DynamicArray<Line> trial;
                    for (std::size_t k = 0; k < current.size(); ++k) {
                        if (k == i) {
                            trial.push_back(merged);
                        } else if (k != j) {
                            trial.push_back(current[k]);
                        }
                    }
                    ++cleanupEvaluations;
                    ++result.candidatesEvaluated;
                    const Metrics metrics =
                        evaluate(map, trial, weights, demand, cleanupParams);
                    if (!metrics.feasible) {
                        continue;
                    }
                    const double score = scorePlan(context, trial, metrics, scoreParams);
                    // [L4] 只有合并后代理分数提升才接受。
                    if (score > cleanupScore + 1e-9) {
                        current = static_cast<DynamicArray<Line>&&>(trial);
                        cleanupScore = score;
                        result.metrics = metrics;
                        ++result.mergedLines;
                        changed = true;
                    }
                }
            }
            if (changed) {
                continue;
            }

            // 4) 冗余线路：删除后仍可行且代理分数提高，则删除。
            for (std::size_t removeAt = 0; removeAt < current.size() && !changed;
                 ++removeAt) {
                if (cleanupEvaluations >= search.cleanupBudget) {
                    break;
                }
                DynamicArray<Line> trial;
                for (std::size_t k = 0; k < current.size(); ++k) {
                    if (k != removeAt) {
                        trial.push_back(current[k]);
                    }
                }
                ++cleanupEvaluations;
                ++result.candidatesEvaluated;
                const Metrics metrics =
                    evaluate(map, trial, weights, demand, cleanupParams);
                if (!metrics.feasible) {
                    continue;
                }
                const double score = scorePlan(context, trial, metrics, scoreParams);
                if (score > cleanupScore + 1e-9) {
                    current = static_cast<DynamicArray<Line>&&>(trial);
                    cleanupScore = score;
                    result.metrics = metrics;
                    ++result.redundantLinesRemoved;
                    changed = true;
                }
            }
        }
        result.score = cleanupScore;
        // [L5] 清理小结：重复线/被包含短线可无评价直接删；同向贯通与冗余线删除
        // 需要完整评价确认“分数提升且仍可行”。清理与局部搜索互补，专门修结构问题。
    }

    result.lines = current;
    // [L4] 收尾计时：planStart 到 planEnd 的毫秒数写入 elapsedMs。
    const auto planEnd = std::chrono::steady_clock::now();
    result.elapsedMs =
        std::chrono::duration<double, std::milli>(planEnd - planStart).count();
    // [L5] 本函数小结：整个过程受 timeBudgetMs 约束，生长/局部搜索用静态预筛 +
    // 少量完整 OD 评价以控制成本，清理阶段专门修结构问题；最终 lines/metrics/score
    // 与各类计数一并返回，供 facade 转换成对外结果。
    return result;
}

// [L5] 本文件小结：搜索采用“候选池 → 贪心 → 局部搜索 → 清理”三段式；
// 静态指标负责快速预筛，完整 OD 评价只对少量候选进行；所有阶段共享同一个
// scorePlan（六目标 + 结构惩罚）作为接受/排序依据，并受时间预算统一控制。
}  // namespace plan
}  // namespace uc
