// ============================================================================
// [L1] 文件：core/map.h
// 模块：core · 业务数据模型
// 职责：定义站点集合 + 无向带权图 + 背景要素的 Map 类，以及边记录结构。
// 关系：Network 拥有 Map；Line 的站序下标指向 Map 的站点；
//       plan / nav / scene 通过 const Map& 读取站点、边和背景。
// 关键概念：
//   - 边是无向的，但内部存两条有向邻接记录；
//   - 每条边同时存“单位距离成本 unitCost”和“几何长度 length”，
//     总建设成本 = unitCost × length；
//   - 同时维护邻接矩阵、邻接表、边表三套结构：判边快、遍历快、统计方便；
//   - 站点下标（Index）是内部引用，站点 id 是外部稳定引用。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string（站点 id、名称）。
#include <string>

// [L4] BackgroundFeature：地图背景要素。
#include "core/background.h"
// [L4] Station：站点实体。
#include "core/station.h"
// [L4] Index / Vec2：下标与坐标。
#include "core/types.h"
// [L4] DynamicArray：站点、邻接表、边表、矩阵用一维数组保存。
#include "ds/dynamic_array.h"
// [L4] HashMap / Fnv1aHash：用站点 id 快速查下标。
#include "ds/hash_map.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] EdgeRecord：边表中的一个区间。
// 成员：
//   from/to   两端站点的数组下标；无向边只存一条记录；
//   unitCost  单位距离建设成本（不是整个区间的总成本）；
//   length    区间几何长度；缺省时取两端站点的欧氏距离。
// 用途：统计边数、计算线网总成本、序列化到 cuc5m。
// ---------------------------------------------------------------------------
struct EdgeRecord {
    Index from = kInvalidIndex;
    Index to = kInvalidIndex;
    // 单位距离建设成本（每单位长度），而不是整个区间的总成本。
    double unitCost = 0.0;
    double length = 0.0;  // 区间长度；缺省时取两端站点的几何距离
};

// ---------------------------------------------------------------------------
// [L2] AdjEdge：邻接表中的一个出边条目。
// 成员：
//   to       邻居站点下标；
//   unitCost 该边单位距离成本（冗余保存，遍历时不必回查边表）；
//   length   该边长度（同样冗余）；
//   edgeId   对应 EdgeRecord 在 edges_ 中的下标。
// 说明：无向边会生成两条 AdjEdge（u->v 与 v->u），但边表只有一条记录。
// ---------------------------------------------------------------------------
struct AdjEdge {
    Index to = kInvalidIndex;
    double unitCost = 0.0;
    double length = 0.0;
    Index edgeId = kInvalidIndex;
};

// ---------------------------------------------------------------------------
// [L2] Map：站点集合 + 无向带权图 + 背景要素。
// 对象状态（成员变量）：
//   stations_       站点数组；下标即 Index；
//   stationIndex_   id -> 下标 的哈希表；
//   adjacency_      每个站点的邻接表：DynamicArray<AdjEdge>；
//   edges_          边表：每条无向边一条记录；
//   matrixUnitCost_ 邻接矩阵，存 unitCost；0 表示无边（或特殊边由 isEdge 判断）；
//   matrixLength_   邻接矩阵，存 length；
//   background_     背景要素数组。
// 不变量：
//   - stations_ 与三个图结构、stationIndex_ 的规模保持一致；
//   - 无向边 (u,v) 在矩阵中对称，在邻接表中各有两条记录；
//   - edgeId 必须指向 edges_ 的有效下标。
// 所有权：Map 拥有所有子数据；Line/Network 只通过引用/下标访问。
// ---------------------------------------------------------------------------
// 地图：站点集合 + 无向带权图 + 背景层占位。
// 同时维护邻接矩阵（快速判断边是否存在）、邻接表（遍历）和边表（统计）。
class Map {
public:
    // [L3] 默认构造：空地图。
    Map() = default;

    // [L3] addStation：追加一个站点。
    // 返回：成功 true；id 重复时可能失败（实现里检查）。
    // [L4] Index* outIndex 是可选输出参数：调用方需要新下标时传入指针，
    //      不需要时传 nullptr；函数内部必须判空后再写。
    bool addStation(const Station& station, Index* outIndex = nullptr);
    // [L3] findStation：按稳定 id 找站点下标；找不到返回 kInvalidIndex。
    Index findStation(const std::string& id) const;

    // [L3] stationCount：站点数量。
    // [L4] size() 是 std::size_t，转成 Index（int）以统一内部下标类型。
    Index stationCount() const { return static_cast<Index>(stations_.size()); }
    // [L3] station：按下标取站点，返回只读引用；越界抛异常（at 会检查）。
    const Station& station(Index index) const { return stations_.at(static_cast<std::size_t>(index)); }
    // [L3] stations：返回整个站点数组的只读引用。
    const DynamicArray<Station>& stations() const { return stations_; }

    // [L3] setStationPosition：修改站点坐标；下标非法返回 false。
    bool setStationPosition(Index index, const Vec2& position);
    // [L3] setStationName：修改站点名称；下标非法返回 false。
    bool setStationName(Index index, const std::string& name);
    // [L3] setStationLabelFont：修改站名字体；下标非法时由实现决定是否忽略。
    void setStationLabelFont(Index index, const LabelFont& font);

    // [L3] addEdge：添加无向边。
    // 参数：u/v 站点下标；unitCost 单位距离成本；length 缺省 -1 表示自动取几何距离。
    // [L4] 默认参数 length = -1.0 是“哨兵值”，函数内部据此判断是否计算几何长度。
    // unitCost 是单位距离建设成本；length 缺省时取两端站点的几何距离。
    bool addEdge(Index u, Index v, double unitCost, double length = -1.0);
    // [L3] removeEdge：删除无向边；不存在返回 false。
    bool removeEdge(Index u, Index v);
    // [L3] setEdgeWeight：修改已有边的成本与长度；边不存在返回 false。
    bool setEdgeWeight(Index u, Index v, double unitCost, double length);
    // [L3] hasEdge：快速判断两点之间是否已有边（查邻接矩阵）。
    bool hasEdge(Index u, Index v) const;
    // [L3] edgeUnitCost：返回单位距离成本；无边时返回值由实现决定。
    double edgeUnitCost(Index u, Index v) const;
    // [L3] edgeLength：返回区间几何长度；无边时返回值由实现决定。
    double edgeLength(Index u, Index v) const;
    // [L3] edgeBuildCost：区间总建设成本 = 单位距离成本 × 长度。
    // 区间总建设成本 = 单位距离成本 × 长度。
    double edgeBuildCost(Index u, Index v) const;

    // [L3] neighbors：返回某站点的邻接表（只读引用）。
    // [L4] at() 会做越界检查；返回的是数组元素的引用，地图修改后可能失效。
    const DynamicArray<AdjEdge>& neighbors(Index station) const {
        return adjacency_.at(static_cast<std::size_t>(station));
    }
    // [L3] edges：返回边表（只读引用），每条无向边只出现一次。
    const DynamicArray<EdgeRecord>& edges() const { return edges_; }

    // [L3] isConnected：判断整个站点图是否连通（不考虑线路，只看物理边）。
    bool isConnected() const;

    // [L3] addBackgroundFeature：追加一个背景要素。
    // [L4] 形参按值传入，函数内部可以移动进数组，避免复制 points/widths。
    void addBackgroundFeature(BackgroundFeature feature);
    // [L3] backgroundFeatures：背景要素的只读引用。
    const DynamicArray<BackgroundFeature>& backgroundFeatures() const {
        return background_;
    }
    // [L3] backgroundFeatures：可修改引用，供编辑层批量调整。
    DynamicArray<BackgroundFeature>& backgroundFeatures() { return background_; }
    // [L3] clearBackground：清空背景要素。
    void clearBackground() { background_.clear(); }

    // [L3] clear：清空站点、图、背景与所有辅助结构。
    void clear();

    // [L3] connectNearestStations：为每个站点连接最近的 x 个站点。
    // 规则：无向、去重、单位建设成本 1；已有边保持不变。
    // 返回：新建边数量。
    // 为每个站点连接最近的 x 个站点（无向、去重、单位建设成本 1）。
    // 已存在的边保持不变；返回新建边数量。
    int connectNearestStations(int x);

    // [L3] connectStationToNearest：只为指定站点连接最近的 x 个站点。
    // 返回：新建边数量。
    // 仅为一个站点连接最近的 x 个站点；返回新建边数量。
    int connectStationToNearest(Index station, int x);

private:
    // [L3] resizeMatrix：站点数量变化时，重新分配并复制邻接矩阵。
    void resizeMatrix(Index oldCount, Index newCount);

    // [L5] 本类小结：Map 是“站点 + 无向图 + 背景”的唯一所有者；
    // 所有增删站点/边的操作都必须同时维护 stations_、stationIndex_、
    // adjacency_、edges_ 与矩阵，否则后续规划/导航会读到不一致的数据。
    DynamicArray<Station> stations_;
    // [L4] 键是 std::string，值是该站点在 stations_ 中的下标；
    //      Fnv1aHash 是字符串哈希函数对象。
    HashMap<std::string, Index, Fnv1aHash> stationIndex_;
    // [L4] 二维结构用“数组的数组”表示：adjacency_[站点] 是该站的邻接表。
    DynamicArray<DynamicArray<AdjEdge>> adjacency_;
    DynamicArray<EdgeRecord> edges_;
    // [L4] 矩阵按一维数组存储：下标 = u * stationCount + v。
    DynamicArray<double> matrixUnitCost_;
    DynamicArray<double> matrixLength_;
    DynamicArray<BackgroundFeature> background_;
};

}  // namespace uc
