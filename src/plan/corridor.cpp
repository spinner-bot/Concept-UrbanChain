// ============================================================================
// [L1] 文件：plan/corridor.cpp
// 模块：plan · 自动规划
// 职责：实现走廊骨架构建（OD 流量 + Dijkstra + 边收缩）、走廊使用统计，
//       以及从走廊段拼接候选线路路径。
// 依赖：plan/corridor.h（声明）；<algorithm>（sort/min/max）、<cmath>（sqrt/acos/
//       ceil/isinf）、<iostream>（cout）、<utility>（pair/make_pair/move）、
//       <vector>（端点接入候选排序）、ds/binary_heap.h（Dijkstra）、
//       ds/sort.h（quickSort）、ds/hash_map.h（保留原有包含关系）。
// 关系：上游读 WeightResult/DemandResult；下游供 search.cpp 构建候选路径池。
// 关键概念：
//   - 流量（flow）：每条边承载的 OD 需求总和，越高越像“主干道”；
//   - 收缩（contraction）：把度为 2 的连续边合成一段走廊，减少图规模；
//   - 转角（turn deviation）：两段走廊在共享站点拼接时方向的偏折角，过大则不连。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现 corridor.h 声明的接口。
#include "plan/corridor.h"

// [L4] <algorithm> 提供 std::sort / std::min / std::max：端点接入排序与参数钳制。
#include <algorithm>
// [L4] <cmath> 提供 std::sqrt / std::acos / std::ceil / std::isinf：转角、比例、可达判断。
#include <cmath>
// [L4] <iostream> 提供 std::cout：两个 print* 函数输出到标准输出。
#include <iostream>
// [L4] <utility> 提供 std::pair / std::make_pair：邻接表存 (邻居站, 边号)。
#include <utility>
// [L4] <vector> 提供 std::vector：端点接入候选用它临时排序（与项目 DynamicArray 混用）。
#include <vector>

// [L4] ds/binary_heap.h 提供 BinaryMinHeap：Dijkstra 的优先队列。
#include "ds/binary_heap.h"
// [L4] ds/sort.h 提供 quickSort（模板）：按流量给边排序。
#include "ds/sort.h"
// [L4] ds/hash_map.h 保留原有包含关系（本文件未直接使用 HashMap）。
#include "ds/hash_map.h"

// [L4] namespace uc / plan：项目命名空间与规划子模块。
namespace uc {
namespace plan {
// [L4] 匿名命名空间：内部链接，为本文件预留辅助函数位置；当前为空。
namespace {

}  // namespace

// ---------------------------------------------------------------------------
// [L3] buildStationCorridorGraph：构建走廊骨架（详细算法见 corridor.h 声明注释）。
// 参数：map 只读；weights 权重（校验长度）；demand OD 矩阵（校验站点数）；
//       options 走廊比例（const 引用）。
// 返回：CorridorGraph；输入不满足时返回只填好边分类的空骨架。
// 关键步骤：Dijkstra 分配流量 -> 按比例选主走廊边 -> 度 2 链收缩成段。
// 复杂度：O(n * E log V + E log E)。
// 调用方：search.cpp。
// ---------------------------------------------------------------------------
CorridorGraph buildStationCorridorGraph(const Map& map, const WeightResult& weights,
                                        const DemandResult& demand,
                                        const CorridorOptions& options) {
    CorridorGraph graph;
    const int stationCount = map.stationCount();
    // [L4] edges().size() 是 std::size_t，显式 static_cast<int> 与其它 int 循环变量统一。
    const int edgeCount = static_cast<int>(map.edges().size());
    // [L4] 两张标记表与地图边表等长：下标就是 EdgeRecord 在 edges() 中的位置。
    graph.edgeIsMainCorridor.resize(static_cast<std::size_t>(edgeCount));
    graph.edgeIsRoad.resize(static_cast<std::size_t>(edgeCount));
    for (int i = 0; i < edgeCount; ++i) {
        graph.edgeIsMainCorridor[static_cast<std::size_t>(i)] = 0;
        // 站点/需求驱动的规划不区分背景道路，所有地图边都是候选道路。
        graph.edgeIsRoad[static_cast<std::size_t>(i)] = 1;
    }
    graph.roadEdgeCount = edgeCount;
    graph.connectorEdgeCount = 0;
    // [L4] 前置校验：站点太少、无边、权重长度或 OD 站点数与地图不一致时，
    //      直接返回空骨架，避免后面按错位的下标访问。
    if (stationCount < 2 || edgeCount == 0 ||
        static_cast<int>(weights.weights.size()) != stationCount ||
        demand.stationCount != stationCount) {
        return graph;
    }

    // 在站点图上分配 OD 流量：每个起点跑一次 Dijkstra，回溯到各终点累加。
    // [L4] flow[e] 累计边 e 承担的 OD 需求；下标与 map.edges() 对齐。
    DynamicArray<double> flow;
    flow.resize(static_cast<std::size_t>(edgeCount));
    for (int i = 0; i < edgeCount; ++i) {
        flow[static_cast<std::size_t>(i)] = 0.0;
    }
    // [L4] 每次 Dijkstra 复用的三张表：最短距离、前驱边、前驱站；
    //      在循环里按起点重置，避免反复分配内存。
    DynamicArray<double> dist;
    DynamicArray<int> previousEdge;
    DynamicArray<int> previousStation;
    dist.resize(static_cast<std::size_t>(stationCount));
    previousEdge.resize(static_cast<std::size_t>(stationCount));
    previousStation.resize(static_cast<std::size_t>(stationCount));

    // [L4] 对每个起点跑一次 Dijkstra（单源最短路），复杂度 O(n * E log V)。
    for (int origin = 0; origin < stationCount; ++origin) {
        for (int i = 0; i < stationCount; ++i) {
            dist[static_cast<std::size_t>(i)] = kInfinity;
            previousEdge[static_cast<std::size_t>(i)] = -1;
            previousStation[static_cast<std::size_t>(i)] = -1;
        }
        BinaryMinHeap heap;
        dist[static_cast<std::size_t>(origin)] = 0.0;
        // [L4] 堆元素是 (距离, 站点)；最小堆保证每次弹出当前最近的站点。
        heap.push(0.0, origin);
        while (!heap.empty()) {
            const HeapItem item = heap.pop();
            const Index station = item.value;
            // [L4] 惰性删除：堆里可能留着旧距离，若比当前最优差就跳过（+1e-9 容差）。
            if (item.key > dist[static_cast<std::size_t>(station)] + 1e-9) {
                continue;
            }
            // [L4] const 引用读取邻接表，不复制；无向边在邻接表里有两个方向条目。
            const DynamicArray<AdjEdge>& neighbors = map.neighbors(station);
            for (std::size_t n = 0; n < neighbors.size(); ++n) {
                const AdjEdge& edge = neighbors[n];
                const double next = item.key + edge.length;
                // [L4] 松弛（relax）：找到更短路径就更新前驱并入堆。
                if (next + 1e-9 < dist[static_cast<std::size_t>(edge.to)]) {
                    dist[static_cast<std::size_t>(edge.to)] = next;
                    previousEdge[static_cast<std::size_t>(edge.to)] = edge.edgeId;
                    previousStation[static_cast<std::size_t>(edge.to)] = station;
                    heap.push(next, edge.to);
                }
            }
        }
        // [L4] 只处理 destination > origin 的无序对（OD 矩阵对称），避免重复累加。
        for (int destination = origin + 1; destination < stationCount; ++destination) {
            // [L4] 行优先取 OD：od[origin*n + destination]。
            const double od =
                demand.od[static_cast<std::size_t>(origin) * stationCount +
                          static_cast<std::size_t>(destination)];
            // [L4] 无需求或不可达（dist 仍是无穷）就跳过；isinf 判断浮点无穷。
            if (od <= 0.0 || std::isinf(dist[static_cast<std::size_t>(destination)])) {
                continue;
            }
            // [L4] 沿前驱链从终点回溯到起点，把 OD 加到路径经过的每条边上。
            int current = destination;
            // [L4] guard 是防御计数器：理论上路径长度不超过站点数，
            //      防止前驱表异常时死循环。
            int guard = 0;
            while (current != origin && guard++ <= stationCount) {
                const int edge = previousEdge[static_cast<std::size_t>(current)];
                if (edge < 0) {
                    break;
                }
                flow[static_cast<std::size_t>(edge)] += od;
                current = previousStation[static_cast<std::size_t>(current)];
            }
        }
    }

    // 取流量最高的一段边作为主走廊；其余边仍然是普通道路。
    DynamicArray<int> order;
    for (int i = 0; i < edgeCount; ++i) {
        // [L4] 只把有正流量的边纳入排序（1e-9 判浮点“是否约等于 0”）。
        if (flow[static_cast<std::size_t>(i)] > 1e-9) {
            order.push_back(i);
        }
    }
    // [L4] quickSort 是模板函数，第三个参数是“比较器”lambda：
    //      [&flow] 按引用捕获 flow，比较两边的流量并降序排列；
    //      lambda 在每次比较时被调用，必须不修改 flow，所以只读取。
    quickSort(order, [&flow](int a, int b) {
        return flow[static_cast<std::size_t>(a)] > flow[static_cast<std::size_t>(b)];
    });
    // [L4] ratio 钳到 [0,1]；budget 至少 2 条主走廊边，最多是全部有流量边；
    //      ceil 向上取整，保证小比例时也至少选中一条。
    const double ratio = std::max(0.0, std::min(1.0, options.corridorEdgeRatio));
    const int budget = std::max(
        2, std::min(static_cast<int>(order.size()),
                    static_cast<int>(std::ceil(order.size() * ratio))));
    for (int i = 0; i < budget; ++i) {
        const int edge = order[static_cast<std::size_t>(i)];
        graph.edgeIsMainCorridor[static_cast<std::size_t>(edge)] = 1;
        ++graph.mainCorridorEdgeCount;
        graph.totalRoadLength += map.edges()[static_cast<std::size_t>(edge)].length;
    }

    // 把高流量边收缩成走廊段（度 2 链）。
    // [L4] 只为主走廊边建立局部邻接表：元素是 (邻居站, 边号)；
    //      多层模板 DynamicArray<DynamicArray<pair<...>>>，每个站点一个数组。
    DynamicArray<DynamicArray<std::pair<Index, int>>> adjacency;
    adjacency.resize(static_cast<std::size_t>(stationCount));
    DynamicArray<int> degree;
    degree.resize(static_cast<std::size_t>(stationCount));
    for (int i = 0; i < stationCount; ++i) {
        degree[static_cast<std::size_t>(i)] = 0;
    }
    for (int i = 0; i < edgeCount; ++i) {
        if (!graph.edgeIsMainCorridor[static_cast<std::size_t>(i)]) {
            continue;
        }
        const EdgeRecord& edge = map.edges()[static_cast<std::size_t>(i)];
        // [L4] 无向边在两个端点各登记一次，pair 的第二项是边号（用于回溯）。
        adjacency[static_cast<std::size_t>(edge.from)].push_back(
            std::make_pair(edge.to, i));
        adjacency[static_cast<std::size_t>(edge.to)].push_back(
            std::make_pair(edge.from, i));
        ++degree[static_cast<std::size_t>(edge.from)];
        ++degree[static_cast<std::size_t>(edge.to)];
    }
    // [L4] 路口定义：在主走廊子图里度 != 2 且度 > 0 的站点（端点或分叉点）；
    //      度 2 的站点只是链条中间，不单独成段。
    for (int i = 0; i < stationCount; ++i) {
        if (degree[static_cast<std::size_t>(i)] != 2 && degree[static_cast<std::size_t>(i)] > 0) {
            ++graph.junctionCount;
        }
    }

    // [L4] visited 按“边”标记：一条主走廊边只会被收缩进一段，防止重复成段。
    DynamicArray<unsigned char> visited;
    visited.resize(static_cast<std::size_t>(edgeCount));
    for (int i = 0; i < edgeCount; ++i) {
        visited[static_cast<std::size_t>(i)] = 0;
    }
    // [L4] buildSegment 是 lambda：按引用捕获外面所有变量（[&]），
    //      就地读取邻接表/度/visited，并把结果写进 graph；
    //      auto 让编译器推导 lambda 的匿名类型。
    auto buildSegment = [&](Index start, int firstEdge) {
        CorridorSegment segment;
        segment.id = static_cast<int>(graph.segments.size());
        segment.stations.push_back(start);
        int edgeIndex = firstEdge;
        // [L4] 第一条边可能以 start 为 from 或 to，这里统一找出“另一端”作为当前站。
        Index current = map.edges()[static_cast<std::size_t>(edgeIndex)].from == start
                            ? map.edges()[static_cast<std::size_t>(edgeIndex)].to
                            : map.edges()[static_cast<std::size_t>(edgeIndex)].from;
        while (edgeIndex >= 0) {
            visited[static_cast<std::size_t>(edgeIndex)] = 1;
            ++segment.mapEdgeCount;
            segment.length += map.edges()[static_cast<std::size_t>(edgeIndex)].length;
            segment.stations.push_back(current);
            // [L4] 到达路口（度 != 2）就结束本段；否则沿度 2 链继续。
            if (degree[static_cast<std::size_t>(current)] != 2) {
                break;
            }
            int nextEdge = -1;
            Index nextStation = kInvalidIndex;
            const DynamicArray<std::pair<Index, int>>& neighbors =
                adjacency[static_cast<std::size_t>(current)];
            // [L4] 在度 2 站点上找“除了刚走过的那条边”之外的另一条边；
            //      已访问的边也跳过，避免回头或重复。
            for (std::size_t n = 0; n < neighbors.size(); ++n) {
                if (neighbors[n].second == edgeIndex ||
                    visited[static_cast<std::size_t>(neighbors[n].second)]) {
                    continue;
                }
                nextEdge = neighbors[n].second;
                nextStation = neighbors[n].first;
                break;
            }
            if (nextEdge < 0) {
                break;
            }
            current = nextStation;
            edgeIndex = nextEdge;
        }
        // [L4] 只有至少经过一条边（>=2 个站）才算有效走廊段；
        //      用 static_cast<CorridorSegment&&> 移动入表，避免复制站点数组。
        if (segment.stations.size() >= 2) {
            graph.maxSegmentStations =
                std::max(graph.maxSegmentStations, static_cast<int>(segment.stations.size()));
            graph.segments.push_back(static_cast<CorridorSegment&&>(segment));
        }
    };

    // [L4] 第一轮：从所有路口（度 != 2 且 != 0）出发，沿未访问边建段。
    for (int station = 0; station < stationCount; ++station) {
        if (degree[static_cast<std::size_t>(station)] == 2 ||
            degree[static_cast<std::size_t>(station)] == 0) {
            continue;
        }
        const DynamicArray<std::pair<Index, int>>& neighbors =
            adjacency[static_cast<std::size_t>(station)];
        for (std::size_t n = 0; n < neighbors.size(); ++n) {
            if (!visited[static_cast<std::size_t>(neighbors[n].second)]) {
                buildSegment(static_cast<Index>(station), neighbors[n].second);
            }
        }
    }
    // [L4] 第二轮：处理纯环（所有站点度都是 2，没有路口可作为起点）的剩余边。
    for (int i = 0; i < edgeCount; ++i) {
        if (graph.edgeIsMainCorridor[static_cast<std::size_t>(i)] &&
            !visited[static_cast<std::size_t>(i)]) {
            buildSegment(map.edges()[static_cast<std::size_t>(i)].from, i);
        }
    }

    // [L5] 本函数小结：把 OD 流量映射成走廊骨架；保证每条主走廊边恰好属于一段，
    // 段两端是路口/端点。返回的 graph 的边标记与地图边表一一对应。
    return graph;
}

// ---------------------------------------------------------------------------
// [L3] corridorLineUsage：统计线网各区间落在主走廊/道路/连接边的数量。
// 参数：map 只读（用于把相邻站对反查成边号）；graph 边分类；lines 线网。
// 返回：计数结果；找不到对应地图边的区间不计入 lineEdges。
// [L4] 反查是线性扫描 edges()，所以复杂度 O(线路区间数 * 地图边数)；
//      用于离线统计而非热路径。
// 调用方：命令行/审计展示。
// ---------------------------------------------------------------------------
CorridorLineUsage corridorLineUsage(const Map& map, const CorridorGraph& graph,
                                   const DynamicArray<Line>& lines) {
    CorridorLineUsage usage;
    for (std::size_t l = 0; l < lines.size(); ++l) {
        const Line& line = lines[l];
        // [L4] 遍历相邻站对；i+1 < stationCount 防止越界。
        for (int i = 0; i + 1 < line.stationCount(); ++i) {
            const Index a = line.stations()[static_cast<std::size_t>(i)];
            const Index b = line.stations()[static_cast<std::size_t>(i + 1)];
            int edgeIndex = -1;
            // [L4] 无向边可能以 (a,b) 或 (b,a) 存，两种都匹配。
            for (std::size_t e = 0; e < map.edges().size(); ++e) {
                const EdgeRecord& edge = map.edges()[e];
                if ((edge.from == a && edge.to == b) || (edge.from == b && edge.to == a)) {
                    edgeIndex = static_cast<int>(e);
                    break;
                }
            }
            if (edgeIndex < 0) {
                continue;
            }
            ++usage.lineEdges;
            // [L4] 先确认 edgeIndex 在标记数组范围内再读取，防止越界。
            if (edgeIndex < static_cast<int>(graph.edgeIsMainCorridor.size()) &&
                graph.edgeIsMainCorridor[static_cast<std::size_t>(edgeIndex)]) {
                ++usage.mainCorridorEdges;
            }
            if (edgeIndex < static_cast<int>(graph.edgeIsRoad.size()) &&
                graph.edgeIsRoad[static_cast<std::size_t>(edgeIndex)]) {
                ++usage.roadEdges;
            } else {
                ++usage.connectorEdges;
            }
        }
    }
    // [L5] 本函数小结：只读统计，不修改 map/graph/lines；结果用于判断线路是否沿走廊走。
    return usage;
}

// ---------------------------------------------------------------------------
// [L3] printCorridorLineUsage：打印线路使用走廊的比例。
// 参数：usage 只读；返回 void。纯输出，不影响任何状态。
// [L4] 三元表达式防除零：lineEdges 为 0 时比例取 0.0。
// ---------------------------------------------------------------------------
void printCorridorLineUsage(const CorridorLineUsage& usage) {
    const double mainRatio = usage.lineEdges > 0
                                 ? 100.0 * usage.mainCorridorEdges / usage.lineEdges
                                 : 0.0;
    std::cout << "line corridor usage: edges=" << usage.lineEdges
              << " mainCorridor=" << usage.mainCorridorEdges
              << " (" << mainRatio << "%)"
              << " other=" << (usage.lineEdges - usage.mainCorridorEdges) << '\n';
}

// ---------------------------------------------------------------------------
// [L3] printCorridorGraph：打印走廊骨架摘要与每段信息。
// 参数：graph 只读；返回 void。纯调试输出。
// [L5] 只用于人工查看走廊构建结果，不参与规划计算。
// ---------------------------------------------------------------------------
void printCorridorGraph(const CorridorGraph& graph) {
    std::cout << "corridor graph: mainCorridorEdges=" << graph.mainCorridorEdgeCount
              << " roadEdges=" << graph.roadEdgeCount
              << " connectorEdges=" << graph.connectorEdgeCount
              << " junctionStations=" << graph.junctionCount
              << " segments=" << graph.segments.size()
              << " maxSegmentStations=" << graph.maxSegmentStations << '\n';
    std::cout << "road length=" << graph.totalRoadLength << '\n';
    for (std::size_t i = 0; i < graph.segments.size(); ++i) {
        const CorridorSegment& segment = graph.segments[i];
        std::cout << "  C" << segment.id << ": stations=" << segment.stations.size()
                  << " length=" << segment.length << " roadWidth=" << segment.roadWidth
                  << '\n';
    }
}


// ---------------------------------------------------------------------------
// [L3] turnDeviationDegrees：计算折线 a->b->c 在 b 点的转角（度）。
// 参数：a、b、c 三个坐标，均为 const Vec2& 只读引用。
// 返回：[0,180] 的角度；180 表示退化（某段长度为 0，无法定义方向）。
// [L4] 用点积公式 cos = (u·v)/(|u||v|) 再 acos 得夹角，比 atan2 少一次分支；
//      acos 前把 cos 钳到 [-1,1]，防止浮点误差导致 NaN。
// [L4] 乘 180/pi 把弧度转成度；pi 用字面量保证常量 64 位精度。
// 调用方：buildCorridorLineCandidates 判断两段走廊拼接是否过于拐弯。
// 复杂度：O(1)。
// ---------------------------------------------------------------------------
double turnDeviationDegrees(const Vec2& a, const Vec2& b, const Vec2& c) {
    // [L4] 两个方向向量：u = b-a，v = c-b。
    const double ax = b.x - a.x;
    const double ay = b.y - a.y;
    const double bx = c.x - b.x;
    const double by = c.y - b.y;
    const double la = std::sqrt(ax * ax + ay * ay);
    const double lb = std::sqrt(bx * bx + by * by);
    // [L4] 浮点判零：任一段长度接近 0 时方向无意义，按最大偏折 180 度处理。
    if (la < 1e-12 || lb < 1e-12) {
        return 180.0;
    }
    double cosine = (ax * bx + ay * by) / (la * lb);
    // [L4] 浮点误差可能让 cos 略超出 [-1,1]，钳制后再 acos，避免得到 NaN。
    cosine = std::max(-1.0, std::min(1.0, cosine));
    // [L5] 本函数小结：返回两段方向的夹角；0 表示完全同向，180 表示原路折返。
    return std::acos(cosine) * 180.0 / 3.14159265358979323846;
}

// ---------------------------------------------------------------------------
// [L3] reversePath：返回路径的逆序副本。
// 参数：path 原路径（const 引用，不修改）；返回新数组。
// [L4] 从 size() 递减到 1，用 i-1 取元素（size_t 无符号，不能写成 i>=0 再减）。
// 复杂度：O(n)；调用方：拼接走廊时统一方向。
// ---------------------------------------------------------------------------
DynamicArray<Index> reversePath(const DynamicArray<Index>& path) {
    DynamicArray<Index> reversed;
    for (std::size_t i = path.size(); i > 0; --i) {
        reversed.push_back(path[i - 1]);
    }
    return reversed;
}

// ---------------------------------------------------------------------------
// [L3] pathContains：线性判断路径里是否出现某站点。
// 参数：path 只读；station 目标站点下标。返回 true/false；复杂度 O(n)。
// 调用方：端点接入候选时去重，避免线路重复经过同一站。
// ---------------------------------------------------------------------------
bool pathContains(const DynamicArray<Index>& path, Index station) {
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] == station) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// [L3] pathSide：取路径在 junction 位置一侧的子路径。
// 参数：path 只读；junction 是共享站的下标；left=true 取 [0, junction]，
//       left=false 取 [junction, size-1]；返回新数组（含 junction）。
// [L4] 两侧都包含 junction，便于拼接时对齐共享站。
// 复杂度：O(n)；调用方：两段走廊在共享站点拼接。
// ---------------------------------------------------------------------------
DynamicArray<Index> pathSide(const DynamicArray<Index>& path, std::size_t junction, bool left) {
    DynamicArray<Index> side;
    if (left) {
        for (std::size_t i = 0; i <= junction; ++i) {
            side.push_back(path[i]);
        }
    } else {
        for (std::size_t i = junction; i < path.size(); ++i) {
            side.push_back(path[i]);
        }
    }
    return side;
}

// ---------------------------------------------------------------------------
// [L3] buildCorridorLineCandidates：由走廊段生成候选线路路径（详见 corridor.h）。
// 参数：map 只读；graph 走廊骨架；maxTurnDeviationDeg 拼接转角上限；
//       limit 候选上限。返回：站点下标序列的数组。
// 四类候选：单段、两段拼接、链式延伸、端点接入；全部经过 addPath 去重。
// 复杂度：两段拼接 O(段数^2 * 段长^2)，其余近似线性；limit 截断保证可控。
// 调用方：search.cpp。
// ---------------------------------------------------------------------------
DynamicArray<DynamicArray<Index>> buildCorridorLineCandidates(
    const Map& map, const CorridorGraph& graph, double maxTurnDeviationDeg, int limit) {
    DynamicArray<DynamicArray<Index>> result;
    // [L4] addPath 是唯一的“入库”入口：统一做数量上限、简单路径、重复候选三重检查，
    //      [&] 按引用捕获 result/limit；参数 path 是 const 引用，不复制。
    auto addPath = [&](const DynamicArray<Index>& path) {
        // [L4] 超过 limit 或不足两站直接丢弃；static_cast 避免 size_t 与 int 比较告警。
        if (static_cast<int>(result.size()) >= limit || path.size() < 2) {
            return;
        }
        // 简单路径：不允许重复站点。
        // [L4] 双层循环检查任意两站是否相同，O(m^2)；m 是候选长度，通常很短。
        for (std::size_t i = 0; i < path.size(); ++i) {
            for (std::size_t j = i + 1; j < path.size(); ++j) {
                if (path[i] == path[j]) {
                    return;
                }
            }
        }
        // [L4] 去重：与已有候选逐元素比较，长度不同先跳过（快速剪枝）。
        for (std::size_t i = 0; i < result.size(); ++i) {
            if (result[i].size() != path.size()) {
                continue;
            }
            bool same = true;
            for (std::size_t j = 0; j < path.size(); ++j) {
                if (result[i][j] != path[j]) {
                    same = false;
                    break;
                }
            }
            if (same) {
                return;
            }
        }
        // [L4] push_back 复制一条路径进结果；此后 path 局部变量销毁也不影响。
        result.push_back(path);
    };

    // 第 1 类：每条走廊段本身就是一条候选线路。
    for (std::size_t i = 0; i < graph.segments.size(); ++i) {
        addPath(graph.segments[i].stations);
    }

    // 第 2 类：两段走廊在共享站点拼接。枚举段对 (i,j)、共享站位置 (ia,ib)、
    // 左右方向 (sideA,sideB) 的所有组合，再用转角上限过滤。
    for (std::size_t i = 0; i < graph.segments.size(); ++i) {
        const DynamicArray<Index>& a = graph.segments[i].stations;
        for (std::size_t j = i + 1; j < graph.segments.size(); ++j) {
            const DynamicArray<Index>& b = graph.segments[j].stations;
            // [L4] 找两段共同的站点（junction）；找到后才有拼接可能。
            for (std::size_t ia = 0; ia < a.size(); ++ia) {
                for (std::size_t ib = 0; ib < b.size(); ++ib) {
                    if (a[ia] != b[ib]) {
                        continue;
                    }
                    const Index junction = a[ia];
                    // [L4] sideA/sideB 取 0/1，代表 Junction 左侧或右侧的子路径；
                    //      sideA == 0 作为 bool 传给 pathSide 的 left 参数。
                    for (int sideA = 0; sideA < 2; ++sideA) {
                        for (int sideB = 0; sideB < 2; ++sideB) {
                            DynamicArray<Index> left = pathSide(a, ia, sideA == 0);
                            DynamicArray<Index> right = pathSide(b, ib, sideB == 0);
                            if (left.empty() || right.empty()) {
                                continue;
                            }
                            // [L4] 统一方向：让 left 以 junction 结尾、right 以 junction 开头，
                            //      方向不对就反转。reversePath 返回新数组，直接赋值。
                            if (left.back() != junction) {
                                left = reversePath(left);
                            }
                            if (right.front() != junction) {
                                right = reversePath(right);
                            }
                            // [L4] 反转后仍对不上，说明 junction 不在端点侧，放弃该组合。
                            if (left.back() != junction || right.front() != junction) {
                                continue;
                            }
                            // [L4] 转角约束：取 junction 前后各一个站组成 p-q-r，
                            //      偏差角过大（例如 >100 度）说明拼接太绕，丢弃。
                            if (left.size() >= 2 && right.size() >= 2) {
                                const Vec2& p = map.station(left[left.size() - 2]).position;
                                const Vec2& q = map.station(junction).position;
                                const Vec2& r = map.station(right[1]).position;
                                if (turnDeviationDegrees(p, q, r) > maxTurnDeviationDeg) {
                                    continue;
                                }
                            }
                            // [L4] 合并：先拷贝 left，再从 right 的第二个元素开始接，
                            //      避免 junction 重复出现。
                            DynamicArray<Index> merged = left;
                            for (std::size_t k = 1; k < right.size(); ++k) {
                                merged.push_back(right[k]);
                            }
                            addPath(merged);
                        }
                    }
                }
            }
        }
    }
    // 走廊链式延伸：在候选线路两端再接一段走廊，允许一条线串起 3 段以上主干。
    // [L4] chainBase 固定当前已有候选数：只对“已存在”的候选延伸，
    //      新加入的候选本轮不再继续延伸，避免无限递归增长。
    const std::size_t chainBase = result.size();
    for (std::size_t index = 0; index < chainBase; ++index) {
        const DynamicArray<Index> base = result[index];
        if (base.size() < 2) {
            continue;
        }
        // [L4] side=0 在起点前接一段，side=1 在终点后接一段；front/back 取端点。
        for (int side = 0; side < 2; ++side) {
            const Index endpoint = side == 0 ? base.front() : base.back();
            for (std::size_t seg = 0; seg < graph.segments.size(); ++seg) {
                const DynamicArray<Index>& stations = graph.segments[seg].stations;
                // [L4] 找哪条走廊段也经过该端点，才有延伸可能。
                for (std::size_t pos = 0; pos < stations.size(); ++pos) {
                    if (stations[pos] != endpoint) {
                        continue;
                    }
                    // [L4] direction 选择取共享站的哪一侧子路径，再做方向对齐。
                    for (int direction = 0; direction < 2; ++direction) {
                        DynamicArray<Index> sidePath = pathSide(stations, pos, direction == 0);
                        if (sidePath.size() < 2) {
                            continue;
                        }
                        if (sidePath.front() != endpoint) {
                            sidePath = reversePath(sidePath);
                        }
                        if (sidePath.front() != endpoint) {
                            continue;
                        }
                        if (side == 0) {
                            // [L4] 在起点前拼接：p-q-r 为 sidePath[1]-endpoint-base[1]，检查转角。
                            const Vec2& p = map.station(sidePath[1]).position;
                            const Vec2& q = map.station(endpoint).position;
                            const Vec2& r = map.station(base[1]).position;
                            if (turnDeviationDegrees(p, q, r) > maxTurnDeviationDeg) {
                                continue;
                            }
                            // [L4] 合并顺序：sidePath（去掉最后的共享站）在前，base 在后。
                            DynamicArray<Index> merged;
                            for (std::size_t k = 0; k + 1 < sidePath.size(); ++k) {
                                merged.push_back(sidePath[k]);
                            }
                            for (std::size_t k = 0; k < base.size(); ++k) {
                                merged.push_back(base[k]);
                            }
                            addPath(merged);
                        } else {
                            // [L4] 在终点后拼接：转角用 base 倒数第二站、endpoint、sidePath[1]。
                            const Vec2& p = map.station(base[base.size() - 2]).position;
                            const Vec2& q = map.station(endpoint).position;
                            const Vec2& r = map.station(sidePath[1]).position;
                            if (turnDeviationDegrees(p, q, r) > maxTurnDeviationDeg) {
                                continue;
                            }
                            // [L4] 合并顺序：base 在前，sidePath 从第二个元素开始接。
                            DynamicArray<Index> merged = base;
                            for (std::size_t k = 1; k < sidePath.size(); ++k) {
                                merged.push_back(sidePath[k]);
                            }
                            addPath(merged);
                        }
                    }
                }
            }
        }
    }

    // 端点连接：只允许在线路两端各接入最多 2 个连接边相邻站，
    // 用于服务不在走廊上的外围站点，避免中段穿越街区。
    // [L4] baseCount 固定当前候选数，只对已有候选做端点扩展，防止扩展结果再被扩展。
    const std::size_t baseCount = result.size();
    for (std::size_t index = 0; index < baseCount; ++index) {
        const DynamicArray<Index> base = result[index];
        if (base.size() < 2) {
            continue;
        }
        for (int side = 0; side < 2; ++side) {
            const Index endpoint = side == 0 ? base.front() : base.back();
            // [L4] 用 std::vector 临时存 (距离, 相邻站)，按距离升序后取最近的至多 2 个；
            //      pair 的默认排序先比 first（距离），正是需要的顺序。
            std::vector<std::pair<double, Index>> access;
            const DynamicArray<AdjEdge>& neighbors = map.neighbors(endpoint);
            for (std::size_t n = 0; n < neighbors.size(); ++n) {
                const AdjEdge& edge = neighbors[n];
                // [L4] 排除主走廊边（已有走廊覆盖）和非法边号，只考虑外围连接边。
                if (edge.edgeId < 0 ||
                    edge.edgeId >= static_cast<int>(graph.edgeIsMainCorridor.size()) ||
                    graph.edgeIsMainCorridor[static_cast<std::size_t>(edge.edgeId)]) {
                    continue;
                }
                // [L4] 已在线路上的站点不再作为端点接入，保证简单路径。
                if (pathContains(base, edge.to)) {
                    continue;
                }
                access.push_back(std::make_pair(
                    euclideanDistance(map.station(endpoint).position,
                                      map.station(edge.to).position),
                    edge.to));
            }
            // [L4] std::sort 默认升序；这里只排小规模 access 列表。
            std::sort(access.begin(), access.end());
            // [L4] 只取最近的至多 2 个外围站（n < 2 与 size 共同限制）。
            for (std::size_t n = 0; n < access.size() && n < 2; ++n) {
                DynamicArray<Index> variant;
                if (side == 0) {
                    // [L4] 接到起点前：外围站 -> base 全部站点。
                    variant.push_back(access[n].second);
                    for (std::size_t k = 0; k < base.size(); ++k) {
                        variant.push_back(base[k]);
                    }
                } else {
                    // [L4] 接到终点后：base 全部站点 -> 外围站。
                    for (std::size_t k = 0; k < base.size(); ++k) {
                        variant.push_back(base[k]);
                    }
                    variant.push_back(access[n].second);
                }
                addPath(variant);
            }
        }
    }

    // [L5] 本函数小结：把走廊骨架扩展成候选线路池；所有候选都满足“简单路径 + 不重复”，
    // 数量受 limit 限制。候选质量由 search 阶段的静态/OD 指标再筛选。
    return result;
}

// [L4] 嵌套命名空间结束：先关闭 plan，再关闭 uc。
}  // namespace plan
}  // namespace uc
