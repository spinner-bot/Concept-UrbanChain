// ============================================================================
// [L1] 文件：core/map.cpp
// 模块：core · 业务数据模型
// 职责：实现 Map 的站点增删改查、无向边维护、连通性判断、背景要素与近邻连边。
// 关系：Network 拥有 Map；Line/plan/nav/scene 通过 const Map& 读取。
// 关键概念：
//   - 站点下标 Index 是内部引用，站点 id 是外部稳定引用；
//   - 无向边在边表只有一条记录，在邻接表有两条有向条目，在矩阵中对称；
//   - 矩阵用 kInfinity 表示“无边”，用 unitCost 存单位距离成本；
//   - 删除边会改变 edgeId，因此需要重建邻接表与矩阵。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

#include "core/map.h"

// [L4] <cmath> 提供 std::isinf；edgeBuildCost 用它判断无边。
#include <cmath>

// [L4] UnionFind：isConnected 用并查集统计连通分量。
#include "ds/union_find.h"

namespace uc {

// ---------------------------------------------------------------------------
// [L3] addStation：追加一个站点。
// 参数：station 要复制的站点；outIndex 可选输出参数，返回新站点下标。
// 返回：id 为空或重复时 false；否则 true。
// [L4] station 用 const 引用传入，函数内部 push_back 时复制一份；
//      站点归 Map 所有，调用方的 Station 可以继续使用。
// ---------------------------------------------------------------------------
bool Map::addStation(const Station& station, Index* outIndex) {
    // [L4] id 是外部稳定标识：空 id 或重复 id 都不能进入地图，
    //      否则 stationIndex_ 的“id -> 下标”映射会失去唯一性。
    if (station.id.empty() || findStation(station.id) != kInvalidIndex) {
        return false;
    }
    // [L4] 新站点下标就是当前数组长度；size() 是无符号，转成 Index。
    const Index index = static_cast<Index>(stations_.size());
    stations_.push_back(station);
    // [L4] 同步维护 id 哈希表；之后 findStation 是 O(1) 平均查找。
    stationIndex_.insert(station.id, index);
    // [L4] 邻接表必须与站点数组等长：每个站点都有自己的邻接数组。
    adjacency_.push_back(DynamicArray<AdjEdge>());
    // [L4] 站点数从 index 增加到 index+1，矩阵随之扩容并保留旧内容。
    resizeMatrix(index, index + 1);
    // [L4] outIndex 是可选输出参数：调用方可能不关心下标而传 nullptr，
    //      所以先判断非空再解引用。
    if (outIndex != nullptr) {
        *outIndex = index;
    }
    return true;
}

// ---------------------------------------------------------------------------
// [L3] setStationPosition：修改站点坐标。
// 返回：下标非法时 false；否则 true。
// ---------------------------------------------------------------------------
bool Map::setStationPosition(Index index, const Vec2& position) {
    if (index < 0 || index >= stationCount()) {
        return false;
    }
    stations_[static_cast<std::size_t>(index)].position = position;
    return true;
}

// ---------------------------------------------------------------------------
// [L3] setStationName：修改站点名称。
// [L4] name 是 const 引用，赋值给成员时复制字符串；站点 id 不变。
// ---------------------------------------------------------------------------
bool Map::setStationName(Index index, const std::string& name) {
    if (index < 0 || index >= stationCount()) {
        return false;
    }
    stations_[static_cast<std::size_t>(index)].name = name;
    return true;
}

// ---------------------------------------------------------------------------
// [L3] findStation：按稳定 id 查站点下标。
// 返回：找到返回 Index；找不到返回 kInvalidIndex。
// [L4] HashMap::find 返回 const Index*：找到是元素地址，找不到是 nullptr。
//      这里用指针是否为空区分“找到 0 号站”和“没找到”。
// ---------------------------------------------------------------------------
Index Map::findStation(const std::string& id) const {
    const Index* found = stationIndex_.find(id);
    return found == nullptr ? kInvalidIndex : *found;
}

// ---------------------------------------------------------------------------
// [L3] setStationLabelFont：修改站点字体。
// [L4] 这里用 at() 而不是 operator[]：at() 会检查越界，非法下标抛异常。
// ---------------------------------------------------------------------------
void Map::setStationLabelFont(Index index, const LabelFont& font) {
    stations_.at(static_cast<std::size_t>(index)).labelFont = font;
}

// ---------------------------------------------------------------------------
// [L3] addEdge：添加一条无向边。
// 参数：u/v 站点下标；unitCost 单位距离成本；length 缺省 -1 表示自动计算。
// 返回：下标非法、自环、负成本、重复边时 false；否则 true。
// ---------------------------------------------------------------------------
bool Map::addEdge(Index u, Index v, double unitCost, double length) {
    // [L4] 先做边界检查：负下标、越界、自环都不允许。
    const Index count = stationCount();
    if (u < 0 || v < 0 || u >= count || v >= count || u == v) {
        return false;
    }
    // [L4] 负成本没有业务意义；重复边会破坏“一条无向边一条记录”的不变量。
    if (unitCost < 0.0 || hasEdge(u, v)) {
        return false;
    }
    // [L4] length 的默认值是 -1，作为“未提供”的哨兵；
    //      小于 0 时用两端站点的欧氏距离补上。
    double actualLength = length;
    if (actualLength < 0.0) {
        actualLength = euclideanDistance(stations_[static_cast<std::size_t>(u)].position,
                                         stations_[static_cast<std::size_t>(v)].position);
    }
    // [L4] 两端坐标重合时几何长度为 0，会让成本/比例计算失去意义；
    //      这里退回单位长度 1.0，避免零长度边。
    if (actualLength < 1e-9) {
        // 两端重合时无法给出有意义的长度，退回单位长度，避免零长度边。
        actualLength = 1.0;
    }
    // [L4] edgeId 就是新边在 edges_ 中的下标；邻接表条目靠它回查边表。
    const Index edgeId = static_cast<Index>(edges_.size());
    // [L4] EdgeRecord{u, v, unitCost, actualLength} 是聚合初始化：
    //      按 from/to/unitCost/length 的声明顺序赋值。
    edges_.push_back(EdgeRecord{u, v, unitCost, actualLength});
    // [L4] 无向边要生成两条有向邻接条目：u->v 与 v->u，edgeId 相同。
    adjacency_[static_cast<std::size_t>(u)].push_back(AdjEdge{v, unitCost, actualLength, edgeId});
    adjacency_[static_cast<std::size_t>(v)].push_back(AdjEdge{u, unitCost, actualLength, edgeId});

    // [L4] 矩阵按一维数组存储，下标 = u * count + v；
    //      无向边要在 (u,v) 与 (v,u) 两个位置同时写入。
    const std::size_t offsetUV = static_cast<std::size_t>(u) * count + static_cast<std::size_t>(v);
    const std::size_t offsetVU = static_cast<std::size_t>(v) * count + static_cast<std::size_t>(u);
    matrixUnitCost_[offsetUV] = unitCost;
    matrixUnitCost_[offsetVU] = unitCost;
    matrixLength_[offsetUV] = actualLength;
    matrixLength_[offsetVU] = actualLength;
    return true;
}

// ---------------------------------------------------------------------------
// [L3] removeEdge：删除一条无向边。
// 返回：边不存在时 false；删除成功 true。
// [L4] 删除会改变 edges_ 的下标，因此邻接表的 edgeId 与矩阵不能只改局部，
//      统一采用“清空后按边表重建”的方式，保证三套结构一致。
// ---------------------------------------------------------------------------
bool Map::removeEdge(Index u, Index v) {
    if (!hasEdge(u, v)) {
        return false;
    }
    // [L4] 边表只存一条记录，但 from/to 的方向可能与传入的 u/v 相反，
    //      所以两个方向都要匹配。
    Index found = kInvalidIndex;
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        const EdgeRecord& edge = edges_[i];
        if ((edge.from == u && edge.to == v) || (edge.from == v && edge.to == u)) {
            found = static_cast<Index>(i);
            break;
        }
    }
    if (found == kInvalidIndex) {
        return false;
    }
    // [L4] erase 会把后面的边前移，已有 edgeId 全部可能变化；
    //      下面的重建就是为此。
    edges_.erase(static_cast<std::size_t>(found));

    const Index count = stationCount();
    // [L4] 清空所有邻接表，准备按剩余边表重新生成。
    for (Index i = 0; i < count; ++i) {
        adjacency_[static_cast<std::size_t>(i)].clear();
    }
    // [L4] 矩阵重置：kInfinity 表示“无边”，长度置 0。
    for (std::size_t i = 0; i < matrixUnitCost_.size(); ++i) {
        matrixUnitCost_[i] = kInfinity;
        matrixLength_[i] = 0.0;
    }
    // [L4] 用剩余边表重建邻接表与矩阵，保证 edgeId 与新下标一致。
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        const EdgeRecord& edge = edges_[i];
        const Index edgeId = static_cast<Index>(i);
        adjacency_[static_cast<std::size_t>(edge.from)].push_back(
            AdjEdge{edge.to, edge.unitCost, edge.length, edgeId});
        adjacency_[static_cast<std::size_t>(edge.to)].push_back(
            AdjEdge{edge.from, edge.unitCost, edge.length, edgeId});
        const std::size_t offset =
            static_cast<std::size_t>(edge.from) * count + static_cast<std::size_t>(edge.to);
        const std::size_t reverse =
            static_cast<std::size_t>(edge.to) * count + static_cast<std::size_t>(edge.from);
        matrixUnitCost_[offset] = edge.unitCost;
        matrixUnitCost_[reverse] = edge.unitCost;
        matrixLength_[offset] = edge.length;
        matrixLength_[reverse] = edge.length;
    }
    return true;
}

// ---------------------------------------------------------------------------
// [L3] setEdgeWeight：修改已有边的单位成本与长度。
// 返回：边不存在、成本/长度非法时 false；成功 true。
// ---------------------------------------------------------------------------
bool Map::setEdgeWeight(Index u, Index v, double cost, double length) {
    if (!hasEdge(u, v) || cost < 0.0 || length < 0.0) {
        return false;
    }
    // [L4] 在边表里找这条边；同样要兼容 from/to 两个方向。
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        EdgeRecord& edge = edges_[i];
        const bool forward = edge.from == u && edge.to == v;
        const bool backward = edge.from == v && edge.to == u;
        if (!forward && !backward) {
            continue;
        }
        edge.unitCost = cost;
        edge.length = length;
        // [L4] 邻接表里 u 和 v 各有一条条目，都要同步更新。
        for (std::size_t j = 0; j < adjacency_[static_cast<std::size_t>(u)].size(); ++j) {
            AdjEdge& candidate = adjacency_[static_cast<std::size_t>(u)][j];
            if (candidate.to == v && candidate.edgeId == static_cast<Index>(i)) {
                candidate.unitCost = cost;
                candidate.length = length;
            }
        }
        for (std::size_t j = 0; j < adjacency_[static_cast<std::size_t>(v)].size(); ++j) {
            AdjEdge& candidate = adjacency_[static_cast<std::size_t>(v)][j];
            if (candidate.to == u && candidate.edgeId == static_cast<Index>(i)) {
                candidate.unitCost = cost;
                candidate.length = length;
            }
        }
        // [L4] 矩阵是对称的，两个方向都要写。
        const Index count = stationCount();
        const std::size_t offset =
            static_cast<std::size_t>(u) * count + static_cast<std::size_t>(v);
        const std::size_t reverse =
            static_cast<std::size_t>(v) * count + static_cast<std::size_t>(u);
        matrixUnitCost_[offset] = cost;
        matrixUnitCost_[reverse] = cost;
        matrixLength_[offset] = length;
        matrixLength_[reverse] = length;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// [L3] hasEdge：判断两点之间是否已有边。
// [L4] 用矩阵 O(1) 判断：kInfinity 表示无边；自环与越界一律返回 false。
// ---------------------------------------------------------------------------
bool Map::hasEdge(Index u, Index v) const {
    const Index count = stationCount();
    if (u < 0 || v < 0 || u >= count || v >= count || u == v) {
        return false;
    }
    return matrixUnitCost_[static_cast<std::size_t>(u) * count + static_cast<std::size_t>(v)] != kInfinity;
}

// ---------------------------------------------------------------------------
// [L3] edgeUnitCost：返回单位距离建设成本。
// [L4] 同站返回 0；越界返回 kInfinity（表示不可用）。
// ---------------------------------------------------------------------------
double Map::edgeUnitCost(Index u, Index v) const {
    if (u == v) {
        return 0.0;
    }
    const Index count = stationCount();
    if (u < 0 || v < 0 || u >= count || v >= count) {
        return kInfinity;
    }
    return matrixUnitCost_[static_cast<std::size_t>(u) * count + static_cast<std::size_t>(v)];
}

// ---------------------------------------------------------------------------
// [L3] edgeLength：返回区间几何长度。
// [L4] 与 edgeUnitCost 相同：同站 0，越界 kInfinity。
// ---------------------------------------------------------------------------
double Map::edgeLength(Index u, Index v) const {
    if (u == v) {
        return 0.0;
    }
    const Index count = stationCount();
    if (u < 0 || v < 0 || u >= count || v >= count) {
        return kInfinity;
    }
    return matrixLength_[static_cast<std::size_t>(u) * count + static_cast<std::size_t>(v)];
}

// ---------------------------------------------------------------------------
// [L3] edgeBuildCost：区间总建设成本 = 单位成本 × 长度。
// [L4] 任一端不可用（inf）时整体返回 inf，避免 inf * 0 产生 NaN。
// ---------------------------------------------------------------------------
double Map::edgeBuildCost(Index u, Index v) const {
    const double unit = edgeUnitCost(u, v);
    const double length = edgeLength(u, v);
    if (std::isinf(unit) || std::isinf(length)) {
        return kInfinity;
    }
    return unit * length;
}

// ---------------------------------------------------------------------------
// [L3] isConnected：判断物理站点图是否连通。
// [L4] 用并查集把所有边合并，最后看集合数是否为 1；
//      空图/单站视为连通。
// ---------------------------------------------------------------------------
bool Map::isConnected() const {
    const Index count = stationCount();
    if (count <= 1) {
        return true;
    }
    UnionFind sets(count);
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        sets.unite(edges_[i].from, edges_[i].to);
    }
    return sets.count() == 1;
}

// ---------------------------------------------------------------------------
// [L3] addBackgroundFeature：追加背景要素。
// [L4] 形参按值传入，这里用 static_cast<BackgroundFeature&&> 把它的
//      points/widths 等数组成员移进数组，避免深拷贝。
// ---------------------------------------------------------------------------
void Map::addBackgroundFeature(BackgroundFeature feature) {
    background_.push_back(static_cast<BackgroundFeature&&>(feature));
}

// ---------------------------------------------------------------------------
// [L3] clear：清空地图的所有数据与辅助结构。
// [L4] 七个成员必须一起清，否则会出现“站点没了但矩阵还留着”的不一致。
// ---------------------------------------------------------------------------
void Map::clear() {
    stations_.clear();
    stationIndex_.clear();
    adjacency_.clear();
    edges_.clear();
    matrixUnitCost_.clear();
    matrixLength_.clear();
    background_.clear();
}

// ---------------------------------------------------------------------------
// [L3] resizeMatrix：站点数变化时扩容邻接矩阵。
// 参数：oldCount 旧站点数；newCount 新站点数。
// [L4] 矩阵是 n*n 的一维数组；扩容后旧内容要按行列搬运到新布局。
// ---------------------------------------------------------------------------
void Map::resizeMatrix(Index oldCount, Index newCount) {
    // [L4] 新矩阵大小 = newCount²；用 size_t 避免乘法溢出成负数。
    const std::size_t newSize = static_cast<std::size_t>(newCount) * static_cast<std::size_t>(newCount);
    DynamicArray<double> newCost;
    DynamicArray<double> newLength;
    // [L4] resize 会值初始化成 0；下面再统一改成 kInfinity。
    newCost.resize(newSize);
    newLength.resize(newSize);
    for (std::size_t i = 0; i < newSize; ++i) {
        newCost[i] = kInfinity;
        newLength[i] = 0.0;
    }
    // [L4] 双重循环按 (row, column) 把旧矩阵内容搬到新矩阵对应位置；
    //      旧行列数和新行列数不同，偏移公式也要分别计算。
    for (Index row = 0; row < oldCount; ++row) {
        for (Index column = 0; column < oldCount; ++column) {
            const std::size_t oldOffset =
                static_cast<std::size_t>(row) * static_cast<std::size_t>(oldCount) +
                static_cast<std::size_t>(column);
            const std::size_t newOffset =
                static_cast<std::size_t>(row) * static_cast<std::size_t>(newCount) +
                static_cast<std::size_t>(column);
            newCost[newOffset] = matrixUnitCost_[oldOffset];
            newLength[newOffset] = matrixLength_[oldOffset];
        }
    }
    // [L4] 移动赋值：新数组接管内存，避免复制 n² 个 double。
    matrixUnitCost_ = static_cast<DynamicArray<double>&&>(newCost);
    matrixLength_ = static_cast<DynamicArray<double>&&>(newLength);
}

// ---------------------------------------------------------------------------
// [L3] connectStationToNearest：为单个站点连接最近的 x 个邻居。
// 返回：新增边数量。
// [L4] 候选按 (距离, 站点下标) 排序，距离相同用下标兜底，保证结果可复现。
// ---------------------------------------------------------------------------
int Map::connectStationToNearest(Index station, int x) {
    if (station < 0 || station >= stationCount()) {
        return 0;
    }
    // [L4] x <= 0 时按 1 处理，避免“连 0 个邻居”的退化配置。
    const int limit = x > 0 ? x : 1;
    // [L4] order 保存除自己以外的所有站点下标，随后做插入排序。
    DynamicArray<int> order;
    for (int j = 0; j < stationCount(); ++j) {
        if (j != station) {
            order.push_back(j);
        }
    }
    // [L4] 插入排序：按距离升序，距离相同按站点下标升序；
    //      排序结果确定，便于测试与复现。
    for (std::size_t a = 1; a < order.size(); ++a) {
        const int value = order[a];
        const double distance = euclideanDistance(
            stations_[static_cast<std::size_t>(station)].position,
            stations_[static_cast<std::size_t>(value)].position);
        std::size_t b = a;
        while (b > 0) {
            const int previous = order[b - 1];
            const double previousDistance = euclideanDistance(
                stations_[static_cast<std::size_t>(station)].position,
                stations_[static_cast<std::size_t>(previous)].position);
            if (previousDistance < distance ||
                (previousDistance == distance && previous < value)) {
                break;
            }
            order[b] = order[b - 1];
            --b;
        }
        order[b] = value;
    }
    // [L4] 实际连接数 = min(x, 候选数)；转成 int 以匹配循环变量。
    const int nearest = limit < static_cast<int>(order.size()) ? limit
                                                               : static_cast<int>(order.size());
    int added = 0;
    for (int k = 0; k < nearest; ++k) {
        const int j = order[static_cast<std::size_t>(k)];
        // [L4] 已存在的边跳过；新边单位成本固定为 1.0，长度由 addEdge 自动计算。
        if (!hasEdge(station, j) && addEdge(station, j, 1.0)) {
            ++added;
        }
    }
    return added;
}

// ---------------------------------------------------------------------------
// [L3] connectNearestStations：为每个站点连接最近的 x 个邻居。
// 返回：新增边总数。
// [L4] 与 connectStationToNearest 使用同一套排序规则；
//      两个站点互为最近邻时，后处理的会通过 hasEdge 跳过，避免重复边。
// ---------------------------------------------------------------------------
int Map::connectNearestStations(int x) {
    const int count = stationCount();
    const int limit = x > 0 ? x : 1;
    int added = 0;
    for (int i = 0; i < count; ++i) {
        DynamicArray<int> order;
        for (int j = 0; j < count; ++j) {
            if (j != i) {
                order.push_back(j);
            }
        }
        // [L4] 按 (距离, 索引) 升序插入排序，保证结果确定。
        // 按 (距离, 索引) 升序插入排序，保证结果确定。
        for (std::size_t a = 1; a < order.size(); ++a) {
            const int value = order[a];
            const double distance = euclideanDistance(
                stations_[static_cast<std::size_t>(i)].position,
                stations_[static_cast<std::size_t>(value)].position);
            std::size_t b = a;
            while (b > 0) {
                const int previous = order[b - 1];
                const double previousDistance = euclideanDistance(
                    stations_[static_cast<std::size_t>(i)].position,
                    stations_[static_cast<std::size_t>(previous)].position);
                if (previousDistance < distance ||
                    (previousDistance == distance && previous < value)) {
                    break;
                }
                order[b] = order[b - 1];
                --b;
            }
            order[b] = value;
        }
        // [L4] 实际连接数 = min(x, 候选数)。
        const int nearest = limit < static_cast<int>(order.size()) ? limit
                                                                   : static_cast<int>(order.size());
        for (int k = 0; k < nearest; ++k) {
            const int j = order[static_cast<std::size_t>(k)];
            if (!hasEdge(i, j) && addEdge(i, j, 1.0)) {
                ++added;
            }
        }
    }
    return added;
}

// [L5] 本文件小结：Map 的三套图结构必须同步维护——
// 边表负责持久化/统计，邻接表负责遍历，矩阵负责 O(1) 判边。
// 增删边后要么局部同步所有副本，要么像 removeEdge 一样整体重建；
// 近邻连边排序用 (距离, 下标) 双关键字保证确定性。
}  // namespace uc
