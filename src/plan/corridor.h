// ============================================================================
// [L1] 文件：plan/corridor.h
// 模块：plan · 自动规划
// 职责：定义走廊骨架（CorridorGraph/CorridorSegment）及从骨架生成候选线路的接口。
// 依赖：core/line.h（Line）、core/map.h（Map）、ds/dynamic_array.h（DynamicArray）、
//       plan/plan_types.h（WeightResult/DemandResult）。
// 关系：上游读 computeWeights 的权重与 computeDemand 的 OD；下游 search.cpp 用
//       走廊候选填充搜索路径池。实现在 corridor.cpp。
// 关键概念：
//   - 走廊（corridor）：把高 OD 流量、度为 2 的连续边收缩成“路口—路口”的段；
//   - 主走廊边：流量最高的一批边，用来生成候选线路；其它道路只作辅助；
//   - 候选线路：沿走廊本身，或在共享站点把两段走廊拼起来（带转角约束）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护。
#pragma once

// [L4] core/line.h 提供 Line，用于统计候选线路用到多少走廊边。
#include "core/line.h"
// [L4] core/map.h 提供 Map（站点、边、邻接表、几何长度）。
#include "core/map.h"
// [L4] ds/dynamic_array.h 提供 DynamicArray<T> 作为容器。
#include "ds/dynamic_array.h"
// [L4] plan/plan_types.h 提供 WeightResult（权重/聚类）与 DemandResult（OD）。
#include "plan/plan_types.h"

// [L4] namespace uc / plan：项目命名空间与规划子模块。
namespace uc {
namespace plan {

// 走廊骨架：把道路边收缩成“路口—路口”的走廊段，供线路级生成使用。
// ---------------------------------------------------------------------------
// [L2] CorridorSegment：一段走廊（一条被收缩的路口到路口的链）。
// 成员变量表：
//   id              段编号，等于它在 CorridorGraph::segments 中的下标；
//   stations        依次经过的站点下标（首尾为路口/端点，度!=2 的站点）；
//   length          该段所有地图边长度之和（实际距离）；
//   roadWidth       沿途背景道路宽度的最大值（本实现不填，保留字段）；
//   mapEdgeCount    该段包含的地图边条数。
// 不变量：stations.size() >= 2；stations.size() - 1 == mapEdgeCount。
// 使用方：buildStationCorridorGraph 生成；buildCorridorLineCandidates 拼接。
// ---------------------------------------------------------------------------
struct CorridorSegment {
    int id = -1;
    DynamicArray<Index> stations;  // 走廊经过的站点顺序
    double length = 0.0;           // 实际长度
    double roadWidth = 0.0;        // 沿途背景道路宽度的最大值
    int mapEdgeCount = 0;
};

// ---------------------------------------------------------------------------
// [L2] CorridorGraph：整张地图的走廊骨架与边分类。
// 成员变量表：
//   segments           所有走廊段；
//   edgeIsMainCorridor 与 map.edges() 等长，1 表示该边属于主走廊；
//   edgeIsRoad         与 map.edges() 等长，1 表示该边是道路（本项目站点驱动时全 1）；
//   mainCorridorEdgeCount / roadEdgeCount / connectorEdgeCount  各类边计数；
//   junctionCount      走廊共享站点（度!=2 且度>0）的数量；
//   maxSegmentStations 最长走廊段的站点数；
//   totalRoadLength    主走廊边总长度。
// 不变量：edgeIsMainCorridor/edgeIsRoad 的长度 == map.edges().size()。
// 使用方：search.cpp 取候选线路；corridorLineUsage 做覆盖统计。
// ---------------------------------------------------------------------------
struct CorridorGraph {
    DynamicArray<CorridorSegment> segments;
    // 与 map.edges() 对齐：
    // edgeIsMainCorridor：属于主/次干道走廊，用于生成候选线路；
    // edgeIsRoad：任意背景道路（含局部街巷），线路中段可以使用；
    // 两者都为 0 的是非道路连接边（kNN 等），只允许线路端点接入。
    DynamicArray<unsigned char> edgeIsMainCorridor;
    DynamicArray<unsigned char> edgeIsRoad;
    int mainCorridorEdgeCount = 0;
    int roadEdgeCount = 0;
    int connectorEdgeCount = 0;
    int junctionCount = 0;  // 走廊共享站点的数量
    int maxSegmentStations = 0;
    double totalRoadLength = 0.0;
};

// ---------------------------------------------------------------------------
// [L2] CorridorOptions：走廊构建参数。
//   corridorEdgeRatio  按 OD 流量排序后，取前多少比例的边作为主走廊（默认 25%）。
// 使用方：buildStationCorridorGraph；search.cpp 从 SearchOptions 传入。
// ---------------------------------------------------------------------------
struct CorridorOptions {
    // 站点图上按 OD 流量选走廊边：取流量最高的这一比例。
    double corridorEdgeRatio = 0.25;
};

// 站点/需求驱动的走廊骨架：只用站点分布与 OD 需求，不使用背景道路。
// 方法：在站点图上为每个 OD 分配流量，取高流量边，收缩成走廊段。
// ---------------------------------------------------------------------------
// [L3] buildStationCorridorGraph：构建走廊骨架。
// 参数：map 只读地图；weights 权重（校验长度）；demand OD 矩阵；
//       options 走廊比例（const 引用，默认空对象）。
// 返回：CorridorGraph；输入不满足（站点<2、无边、长度不匹配）时返回
//       只填好边分类的空骨架。
// 算法：
//   1. 对每个起点跑 Dijkstra，按 OD 权重把流量累加回最短路径上的边；
//   2. 按流量降序排序边，取前 ratio 比例（至少 2 条）为主走廊边；
//   3. 把主走廊边按“度为 2 的链”收缩成 CorridorSegment。
// 复杂度：O(n * (E log V) + E log E)，n 站点数、E 边数。
// 调用方：search.cpp 的走廊阶段。
// ---------------------------------------------------------------------------
CorridorGraph buildStationCorridorGraph(const Map& map, const WeightResult& weights,
                                        const DemandResult& demand,
                                        const CorridorOptions& options = {});


// ---------------------------------------------------------------------------
// [L3] printCorridorGraph：把走廊骨架摘要（边数、路口数、各段长度）打印到 stdout。
// 参数：graph 只读；返回 void。仅用于调试/命令行输出，不参与规划计算。
// ---------------------------------------------------------------------------
void printCorridorGraph(const CorridorGraph& graph);

// ---------------------------------------------------------------------------
// [L2] CorridorLineUsage：统计给定线网使用了多少走廊边/道路边/连接边。
//   lineEdges          线路的相邻站区间总数（能在地图边表中找到的）；
//   mainCorridorEdges  其中属于主走廊的数量；
//   roadEdges          其中属于道路（含街巷）的数量；
//   connectorEdges     其余（非道路连接边）的数量。
// 使用方：命令行统计和审计，不改变线网。
// ---------------------------------------------------------------------------
struct CorridorLineUsage {
    int lineEdges = 0;
    int mainCorridorEdges = 0;
    int roadEdges = 0;      // 任意道路（含局部街巷）
    int connectorEdges = 0; // 非道路连接边
};
// ---------------------------------------------------------------------------
// [L3] corridorLineUsage：统计线网对走廊/道路的使用情况。
// 参数：map 只读，用于把相邻站对反查成边；graph 走廊分类；lines 线网。
// 返回：各类边计数；复杂度 O(线路区间数 * 地图边数)（线性反查，未建哈希）。
// 调用方：命令行 / 审计展示。
// ---------------------------------------------------------------------------
CorridorLineUsage corridorLineUsage(const Map& map, const CorridorGraph& graph,
                                   const DynamicArray<Line>& lines);
// ---------------------------------------------------------------------------
// [L3] printCorridorLineUsage：打印线路走廊使用率（主走廊占比百分比）。
// 参数：usage 只读；返回 void；仅调试输出。
// ---------------------------------------------------------------------------
void printCorridorLineUsage(const CorridorLineUsage& usage);

// 从走廊骨架生成“沿走廊贯通”的候选线路：
// - 每条走廊本身；
// - 两条走廊在共享站贯通（转角不超过 maxTurnDeviationDeg）。
// ---------------------------------------------------------------------------
// [L3] buildCorridorLineCandidates：把走廊段拼成候选线路路径。
// 参数：map 只读；graph 走廊骨架；
//       maxTurnDeviationDeg 两段拼接处允许的最大转角（度，默认 100）；
//       limit 候选数量上限（默认 400）。
// 返回：每条候选是一个站点下标序列（简单路径，不重复站点、不重复候选）。
// 算法：单段 -> 两段在共享站拼接（4 种左右方向组合 + 转角过滤）->
//       在候选两端再链一段走廊 -> 在线路两端接入最多 2 个外围连接站。
// 复杂度：近似 O(S^2 * L^2 * 4)，S 段数、L 段长；limit 限制最终规模。
// 调用方：search.cpp 的候选池构建。
// ---------------------------------------------------------------------------
DynamicArray<DynamicArray<Index>> buildCorridorLineCandidates(
    const Map& map, const CorridorGraph& graph,
    double maxTurnDeviationDeg = 100.0, int limit = 400);

// [L5] 本头小结：定义“走廊骨架”及其到候选线路的转换接口；所有函数只读 map，
// 不修改输入，输出新对象。候选数量由调用方通过 limit 控制，避免组合爆炸。
// [L4] 嵌套命名空间结束。
}  // namespace plan
}  // namespace uc
