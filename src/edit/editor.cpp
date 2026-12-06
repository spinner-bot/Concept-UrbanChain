// ============================================================================
// [L1] 文件：edit/editor.cpp
// 模块：edit · 编辑控制
// 职责：实现 Editor 的全部编辑命令、撤销/重做与保存点维护，以及背景要素的
//       交点处理辅助逻辑。
// 关系：依赖 core/network.h / core/map.h 做实际数据修改，依赖 io/map_io.h 与
//       io/line_io.h 做文件读写；被界面层调用。
// 关键概念：
//   - 每个修改命令都是“校验 -> pushUndo -> 修改 -> 失败 rollbackUndo /
//     成功 commitEdit”，保证撤销栈与脏标记同步；
//   - 删除站点采用“重建整张地图 + 重映射所有下标”的方式，避免下标悬空；
//   - 背景线状要素相交时自动插入共享顶点，形成隐式 Junction。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 Editor 类声明（含成员变量与私有辅助函数）。
#include "edit/editor.h"
// [L4] object_id.h 提供 newObjectId：给新站点分配稳定的创建标识。
#include "core/object_id.h"

// [L4] <algorithm> 提供 std::sort / std::max。
#include <algorithm>
// [L4] <cmath> 提供 std::fabs / std::isfinite。
#include <cmath>
// [L4] <utility> 提供 std::move。
#include <utility>
// [L4] <vector> 提供 std::vector / std::vector<std::vector<...>>：
//      交点处理是局部临时数据，用标准容器即可。
#include <vector>

// [L4] 把保存/加载委托给 io 层，编辑层不直接操作文件格式。
#include "io/line_io.h"
#include "io/map_io.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 匿名命名空间：下面这些辅助函数只在本 .cpp 内可见。
namespace {

// [L3] fail：统一的失败返回辅助函数。
// 参数：error 可空输出参数；message 失败原因。
// 返回：固定 false，方便 `return fail(...)`。
// [L4] error != nullptr 判断后再解引用 *error，允许调用方传 nullptr。
// [L5] 小结：把“写错误 + 返回失败”合成一行，减少重复。
bool fail(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

// [L3] isLinearFeature：判断一个背景要素是否是“线状”要素。
// 参数：feature 只读引用。
// 返回：开放（未闭合）、至少 2 点且种类属于道路/铁路/河流/海岸/边界时为 true。
// 用途：只有线状要素才参与交点打断。
// [L4] feature.closed 是 bool；feature.points.size() < 2 说明连一条线段都不够。
// [L4] switch 遍历 BackgroundKind 枚举，default 兜底返回 false。
// [L5] 小结：面状、点状要素即使有多个顶点也不参与“线线相交”。
bool isLinearFeature(const BackgroundFeature& feature) {
    if (feature.closed || feature.points.size() < 2) {
        return false;
    }
    switch (feature.kind) {
        case BackgroundKind::Road:
        case BackgroundKind::Rail:
        case BackgroundKind::River:
        case BackgroundKind::Coast:
        case BackgroundKind::Boundary:
            return true;
        default:
            return false;
    }
}

// [L3] crossProduct：二维向量叉积（标量）。
// 参数：a / b 两个二维向量（只读引用）。
// 返回：a.x*b.y - a.y*b.x；符号表示 b 在 a 的左侧还是右侧。
// 复杂度：O(1)。
// [L4] 两个 double 相乘再相减；叉积为 0 表示两向量平行/共线。
// [L5] 小结：线段求交的核心工具，只关心数值不关心方向。
double crossProduct(const Vec2& a, const Vec2& b) {
    return a.x * b.y - a.y * b.x;
}

// [L3] SegmentHit：一次线段相交命中记录。
// 成员：segment 被击中的线段下标；t 交点在“被击中线段”上的参数 [0,1]；
//       point 交点坐标。
// [L2] 这是只用于本文件的临时结构体，按值拷贝，不涉及所有权。
struct SegmentHit {
    int segment = 0;
    double t = 0.0;
    Vec2 point;
};

// [L3] intersectSegments：计算两条线段的交点。
// 参数：a1->a2 第一条线段；b1->b2 第二条线段；
//       tOut / uOut 输出参数，交点在两条线段上的比例；point 输出交点坐标。
// 返回：相交（含端点）true；平行/共线或不在线段范围内 false。
// 算法：参数方程 + 叉积解线性方程组：
//       a1 + t*(a2-a1) = b1 + u*(b2-b1)。
// 复杂度：O(1)。
// [L4] double* tOut / double* uOut / Vec2* point 是输出参数（裸指针）：
//      调用方必须传入有效地址；函数通过 *tOut 等写回结果。
// [L4] 1e-12 是浮点容差：叉积绝对值小于它时视为平行，避免除零。
// [L4] t/u 允许略超出 [0,1]（容差 1e-9），用来把“几乎在端点”算作相交。
// [L5] 小结：只处理真正的交叉；平行/共线直接返回 false，不做打断。
bool intersectSegments(const Vec2& a1, const Vec2& a2, const Vec2& b1, const Vec2& b2,
                       double* tOut, double* uOut, Vec2* point) {
    // [L4] 聚合初始化 Vec2{r.x, r.y}：先算两条线段的方向向量。
    const Vec2 r{a2.x - a1.x, a2.y - a1.y};
    const Vec2 s{b2.x - b1.x, b2.y - b1.y};
    const double denominator = crossProduct(r, s);
    if (std::fabs(denominator) < 1e-12) {
        return false;  // 平行或共线，不做打断
    }
    const Vec2 qp{b1.x - a1.x, b1.y - a1.y};
    // [L4] 解出参数 t 和 u；写回时通过指针解引用。
    const double t = crossProduct(qp, s) / denominator;
    const double u = crossProduct(qp, r) / denominator;
    if (t < -1e-9 || t > 1.0 + 1e-9 || u < -1e-9 || u > 1.0 + 1e-9) {
        return false;
    }
    *tOut = t;
    *uOut = u;
    point->x = a1.x + r.x * t;
    point->y = a1.y + r.y * t;
    return true;
}

// 在指定线段之后插入交点；t≈0/1 表示交点就是已有端点，无需重复。
// [L3] applySplitPoints：把一批交点按线段/参数顺序插入要素的顶点序列。
// 参数：feature 要修改的要素（按引用）；hits 交点列表（按引用，可排序）。
// 副作用：改写 feature.points，若原本有 widths 则同步维护 widths。
// [L4] std::sort + lambda：先按线段下标、再按参数 t 升序排列，
//      保证同一线段的交点在输出时顺序正确。
// [L4] SegmentHit& / const SegmentHit& 是引用参数，避免拷贝结构体。
// [L5] 小结：交点作为新顶点插入，宽度取相邻两段宽度的平均值；
// 端点附近的交点会被跳过，避免产生重复顶点。
void applySplitPoints(BackgroundFeature& feature, std::vector<SegmentHit>& hits) {
    if (hits.empty()) {
        return;
    }
    std::sort(hits.begin(), hits.end(), [](const SegmentHit& left, const SegmentHit& right) {
        if (left.segment != right.segment) {
            return left.segment < right.segment;
        }
        return left.t < right.t;
    });

    DynamicArray<Vec2> points;
    DynamicArray<double> widths;
    const bool hasWidths = !feature.widths.empty();
    // [L4] 顶点数 - 1 才是线段数；size() 是无符号，减 1 前已保证 >= 2。
    const std::size_t segmentCount = feature.points.size() - 1;
    std::size_t hitIndex = 0;
    for (std::size_t i = 0; i < segmentCount; ++i) {
        points.push_back(feature.points[i]);
        if (hasWidths && i < feature.widths.size()) {
            widths.push_back(feature.widths[i]);
        }
        // [L4] static_cast<int>(i) 把无符号下标转成 SegmentHit::segment 的 int。
        while (hitIndex < hits.size() && hits[hitIndex].segment == static_cast<int>(i)) {
            const SegmentHit& hit = hits[hitIndex++];
            // [L4] t 太靠近 0 或 1 说明交点就是端点，跳过以免插重复点。
            if (hit.t <= 1e-6 || hit.t >= 1.0 - 1e-6) {
                continue;
            }
            // [L4] points.back() 返回末尾元素引用；与交点太近也跳过。
            const Vec2& last = points.back();
            if (euclideanDistance(last, hit.point) <= 1e-7) {
                continue;
            }
            points.push_back(hit.point);
            if (hasWidths) {
                const double left = i < feature.widths.size() ? feature.widths[i] : feature.width;
                const double right = i + 1 < feature.widths.size() ? feature.widths[i + 1]
                                                                    : feature.width;
                widths.push_back((left + right) * 0.5);
            }
        }
    }
    points.push_back(feature.points.back());
    if (hasWidths) {
        widths.push_back(feature.widths.back());
    }
    // [L4] static_cast<DynamicArray<Vec2>&&> 把局部数组转成右值，移动赋值给要素，
    //      避免复制整条折线。
    feature.points = static_cast<DynamicArray<Vec2>&&>(points);
    if (hasWidths) {
        feature.widths = static_cast<DynamicArray<double>&&>(widths);
    }
}

}  // namespace

// [L3] newDocument：新建空文档。
// 副作用：用空 Network 重置编辑器的全部状态（含历史栈）。
// 调用方：界面“新建”命令。
// [L5] 小结：等价于 resetNetwork(Network{})，把“新建”和“载入城市包”统一成一条路径。
void Editor::newDocument() {
    resetNetwork(Network{});
}

// [L3] load：从地图 + 线路两个文件载入文档。
// 参数：mapPath 地图路径；linePath 线路路径；error 可空错误输出。
// 返回：成功 true；失败 false，当前文档不变。
// 副作用：读磁盘；成功后替换 network_ 并清空历史。
// 算法：先用局部 Network staged 加载地图，再在其上加载线路，
//       两步都成功才提交。
// [L4] std::move(staged) 把局部对象转成右值，resetNetwork 按值接收后移动接管。
// [L5] 小结：先地图后线路，因为线路文件里的站点 id 需要地图来解析。
bool Editor::load(const std::string& mapPath, const std::string& linePath,
                  std::string* error) {
    Network staged;
    if (!io::loadMap(mapPath, staged.map(), error)) {
        return false;
    }
    if (!io::loadLines(linePath, staged, error)) {
        return false;
    }
    resetNetwork(std::move(staged));
    return true;
}

// [L3] save：校验后写出地图与线路文件。
// 参数：mapPath / linePath 目标路径；error 可空错误输出。
// 返回：成功 true；校验或写盘失败 false。
// 副作用：写磁盘；成功后标记为已保存（脏标记清零）。
// 算法：先 network_.validate，再依次 saveMap、saveLines。
// [L4] 局部 validateError 承接校验原因，失败时拼进 error 便于定位。
// [L5] 小结：保存成功才 markClean；任一文件写失败都保留脏状态，用户可重试。
bool Editor::save(const std::string& mapPath, const std::string& linePath,
                  std::string* error) {
    std::string validateError;
    if (!network_.validate(&validateError)) {
        return fail(error, "cannot save: " + validateError);
    }
    if (!io::saveMap(mapPath, network_.map(), error)) {
        return false;
    }
    if (!io::saveLines(linePath, network_, error)) {
        return false;
    }
    markClean();
    return true;
}

// [L3] validate：把校验委托给 Network。
// 参数：error 可空错误输出；返回是否合法。
// [L4] const 成员函数只读；network_ 以 const 身份传给 validate。
bool Editor::validate(std::string* error) const { return network_.validate(error); }

// [L3] nextStationId：生成一个未被占用的站点 id。
// 返回：第一个空闲的 "S<数字>"。
// 算法：从 1 开始递增，逐个用 findStation 检查是否存在。
// 复杂度：O(候选数)，通常很快命中。
// [L4] for (int i = 1;; ++i) 是无条件循环，靠 return 退出；
//      findStation 返回 kInvalidIndex 表示没被占用。
// [L5] 小结：只保证“当前地图内唯一”，不生成全局永久 id。
std::string Editor::nextStationId() const {
    for (int i = 1;; ++i) {
        const std::string id = "S" + std::to_string(i);
        if (network_.map().findStation(id) == kInvalidIndex) {
            return id;
        }
    }
}

// [L3] checkStation：校验站点下标是否合法。
// 返回：合法 true；否则写 error 并返回 false。
// [L4] station 是 Index（int），与 stationCount() 比较；const 成员函数。
bool Editor::checkStation(Index station, std::string* error) const {
    if (station < 0 || station >= network_.map().stationCount()) {
        return fail(error, "invalid station index");
    }
    return true;
}

// [L3] checkLine：校验线路下标是否合法。
// [L4] lines().size() 是无符号，先 static_cast<int> 再与 int 的 line 比较，
//      避免有符号/无符号混用。
bool Editor::checkLine(int line, std::string* error) const {
    if (line < 0 || line >= static_cast<int>(network_.lines().size())) {
        return fail(error, "invalid line index");
    }
    return true;
}

// [L3] addStation：新增站点。
// 参数：name 名称（空则用 id）；x/y 坐标；error 可空错误输出。
// 返回：新站点下标；失败 kInvalidIndex。
// 算法：构造 Station（自动 id、创建标识、默认名称），pushUndo 后调用 Map::addStation，
//       成功 commitEdit，失败 rollbackUndo。
// [L4] addStation(station, &index) 的第二个参数是输出参数（Index*），
//      传局部变量的地址，函数成功后写回下标。
// [L5] 小结：典型编辑命令模板，保证失败时历史和地图都不变。
Index Editor::addStation(const std::string& name, double x, double y, std::string* error) {
    Station station;
    station.id = nextStationId();
    station.creationId = newObjectId();
    station.name = name.empty() ? station.id : name;
    station.position = Vec2{x, y};

    pushUndo();
    Index index = kInvalidIndex;
    if (!network_.map().addStation(station, &index)) {
        rollbackUndo();
        fail(error, "failed to add station");
        return kInvalidIndex;
    }
    commitEdit();
    return index;
}

// [L3] addStationConnected：新增站点并自动连接最近邻。
// 参数：同 addStation，另有 nearestX 指定连接数量。
// 返回：新站点下标；失败 kInvalidIndex。
// 副作用：新增一个站点和若干条边，整体只占一步撤销。
// [L4] connectStationToNearest 的返回值（新增边数）这里不需要，直接忽略。
// [L5] 小结：新建站点时常用；一次 pushUndo 覆盖“加站点 + 连边”。
Index Editor::addStationConnected(const std::string& name, double x, double y, int nearestX,
                                  std::string* error) {
    Station station;
    station.id = nextStationId();
    station.creationId = newObjectId();
    station.name = name.empty() ? station.id : name;
    station.position = Vec2{x, y};

    pushUndo();
    Index index = kInvalidIndex;
    if (!network_.map().addStation(station, &index)) {
        rollbackUndo();
        fail(error, "failed to add station");
        return kInvalidIndex;
    }
    network_.map().connectStationToNearest(index, nearestX);
    commitEdit();
    return index;
}

// [L3] moveStation：移动站点到新坐标。
// 返回：成功 true；下标非法或底层失败 false。
// [L4] const auto& position = ...：只读引用，避免复制 Vec2；
//      坐标完全相同时直接返回，不产生历史记录。
// [L5] 小结：无变化的编辑不写历史，避免撤销栈被空操作污染。
bool Editor::moveStation(Index station, double x, double y, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    const auto& position = network_.map().station(station).position;
    if (position.x == x && position.y == y) return true;
    pushUndo();
    if (!network_.map().setStationPosition(station, Vec2{x, y})) {
        rollbackUndo();
        return fail(error, "failed to move station");
    }
    commitEdit();
    return true;
}

// [L3] renameStation：修改站点名称。
// 返回：成功 true；非法或底层失败 false。
// [L4] 名称相同直接返回，不产生历史。
// [L5] 小结：与 moveStation 相同的“无变化不记历史”策略。
bool Editor::renameStation(Index station, const std::string& name, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    if (network_.map().station(station).name == name) return true;
    pushUndo();
    if (!network_.map().setStationName(station, name)) {
        rollbackUndo();
        return fail(error, "failed to rename station");
    }
    commitEdit();
    return true;
}

// [L3] setStationLabelFont：修改站点标签字体。
// 返回：成功 true；下标非法 false。
// [L4] font 是 const LabelFont&，只读引用，赋给站点时复制。
bool Editor::setStationLabelFont(Index station, const LabelFont& font, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    pushUndo();
    network_.map().setStationLabelFont(station, font);
    commitEdit();
    return true;
}

// [L3] setBackgroundLabelFont：修改背景要素的标签字体。
// 返回：成功 true；下标非法 false。
// [L4] auto& features 是引用，修改 features[...] 即修改地图内部数组；
//      element 是 int，与无符号 size() 比较前先 static_cast<std::size_t>。
bool Editor::setBackgroundLabelFont(int element, const LabelFont& font, std::string* error) {
    auto& features = network_.map().backgroundFeatures();
    if (element < 0 || static_cast<std::size_t>(element) >= features.size()) {
        return fail(error, "invalid background index");
    }
    pushUndo();
    features[static_cast<std::size_t>(element)].labelFont = font;
    commitEdit();
    return true;
}

// [L3] removeStation：删除站点并重建整张地图。
// 参数：station 要删除的站点下标；error 可空错误输出。
// 返回：成功 true；被线路引用、重建失败或校验失败 false。
// 算法：
//   1. 拒绝删除被任何线路引用的站点；
//   2. 建 remap 表：旧下标 -> 新下标，被删站映射为 kInvalidIndex；
//   3. 复制除被删站外的所有站点，再复制不涉及被删站的边；
//   4. 复制背景要素，重映射线路站序与换乘记录；
//   5. 校验候选线网通过后，pushUndo 并整体替换。
// 复杂度：O(站点数 + 边数 + 线路站数)。
// [L4] remap.resize(...) 预分配；先全部填 kInvalidIndex 再逐项覆盖。
// [L4] std::size_t 下标转换：remap 用下标访问，必须是无符号。
// [L5] 小结：删除站点会改变所有后续下标，所以整体重建而不是局部删除；
// 删除前必须确保没有线路占用该站，避免线路出现断点。
bool Editor::removeStation(Index station, std::string* error) {
    if (!checkStation(station, error)) {
        return false;
    }
    for (std::size_t i = 0; i < network_.lines().size(); ++i) {
        if (network_.lines()[i].containsStation(station)) {
            return fail(error, "station is used by line " +
                                   network_.lines()[i].name() +
                                   "; remove it from the line first");
        }
    }

    const Map& oldMap = network_.map();
    const Index oldCount = oldMap.stationCount();
    DynamicArray<Index> remap;
    remap.resize(static_cast<std::size_t>(oldCount));
    for (Index i = 0; i < oldCount; ++i) {
        remap[static_cast<std::size_t>(i)] = kInvalidIndex;
    }

    Map newMap;
    for (Index i = 0; i < oldCount; ++i) {
        if (i == station) {
            continue;
        }
        Index newIndex = kInvalidIndex;
        if (!newMap.addStation(oldMap.station(i), &newIndex)) {
            return fail(error, "failed to rebuild map while removing station");
        }
        remap[static_cast<std::size_t>(i)] = newIndex;
    }
    for (std::size_t i = 0; i < oldMap.edges().size(); ++i) {
        const EdgeRecord& edge = oldMap.edges()[i];
        // [L4] 与被删站相连的边直接跳过；其余边按 remap 换成新下标。
        if (edge.from == station || edge.to == station) {
            continue;
        }
        const Index from = remap[static_cast<std::size_t>(edge.from)];
        const Index to = remap[static_cast<std::size_t>(edge.to)];
        if (from == kInvalidIndex || to == kInvalidIndex ||
            !newMap.addEdge(from, to, edge.unitCost, edge.length)) {
            return fail(error, "failed to rebuild edges while removing station");
        }
    }
    for (std::size_t i = 0; i < oldMap.backgroundFeatures().size(); ++i) {
        newMap.addBackgroundFeature(oldMap.backgroundFeatures()[i]);
    }

    Network staged;
    // [L4] 移动 Map 进候选线网，避免复制整张地图。
    staged.map() = static_cast<Map&&>(newMap);
    for (std::size_t i = 0; i < network_.lines().size(); ++i) {
        // [L4] 复制一条线路再改站序；原 network_ 暂时不动。
        Line line = network_.lines()[i];
        DynamicArray<Index> stops;
        for (std::size_t j = 0; j < line.stations().size(); ++j) {
            const Index remapped = remap[static_cast<std::size_t>(line.stations()[j])];
            // [L4] 理论上前面已检查过线路不引用被删站，这里是防御性判断。
            if (remapped == kInvalidIndex) {
                return fail(error, "line references the station being removed");
            }
            stops.push_back(remapped);
        }
        line.setStations(static_cast<DynamicArray<Index>&&>(stops));
        staged.addLine(static_cast<Line&&>(line));
    }
    const DynamicArray<TransferRecord> transfers = network_.transferRecords();
    for (std::size_t i = 0; i < transfers.size(); ++i) {
        const TransferRecord& record = transfers[i];
        if (record.station == station) {
            continue;
        }
        const Index remapped = remap[static_cast<std::size_t>(record.station)];
        if (remapped == kInvalidIndex) {
            continue;
        }
        staged.setTransferTime(remapped, record.fromLine, record.toLine, record.seconds);
    }

    std::string validateError;
    if (!staged.validate(&validateError)) {
        return fail(error, "cannot delete station: " + validateError);
    }

    pushUndo();
    network_ = static_cast<Network&&>(staged);
    commitEdit();
    return true;
}

// [L3] addEdge（完整版）：新增一条指定成本与长度的无向边。
// 返回：下标非法、自环、已存在或底层失败时 false。
// [L4] 两个 checkStation 用 || 连接：任一失败立即返回 false。
// [L5] 小结：所有前置校验在 pushUndo 之前完成，失败不产生历史。
bool Editor::addEdge(Index from, Index to, double cost, double length, std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    if (from == to) {
        return fail(error, "cannot connect a station to itself");
    }
    if (network_.map().hasEdge(from, to)) {
        return fail(error, "edge already exists");
    }
    pushUndo();
    if (!network_.map().addEdge(from, to, cost, length)) {
        rollbackUndo();
        return fail(error, "failed to add edge");
    }
    commitEdit();
    return true;
}

// [L3] addEdge（便捷版）：默认单位成本 1、长度取几何距离。
// 参数：from/to 端点；error 可空错误输出。
// 返回：见完整版。
// [L4] euclideanDistance 计算两点直线距离；const 引用返回的站点坐标只读。
// [L5] 小结：把常用参数组合委托给完整版，避免重复校验逻辑。
bool Editor::addEdge(Index from, Index to, std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    const double distance = euclideanDistance(network_.map().station(from).position,
                                              network_.map().station(to).position);
    // 默认单位距离成本为 1，长度取几何距离。
    return addEdge(from, to, 1.0, distance, error);
}

// [L3] setEdgeWeight：修改已有边的单位成本与长度。
// 返回：端点非法、边不存在、参数为负或底层失败 false。
// [L4] 先 hasEdge 再改，保证修改的是存在的边；cost/length 不允许负值。
bool Editor::setEdgeWeight(Index from, Index to, double cost, double length,
                           std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    if (!network_.map().hasEdge(from, to)) {
        return fail(error, "edge does not exist");
    }
    if (cost < 0.0 || length < 0.0) {
        return fail(error, "edge unit cost and length cannot be negative");
    }
    pushUndo();
    if (!network_.map().setEdgeWeight(from, to, cost, length)) {
        rollbackUndo();
        return fail(error, "failed to update edge");
    }
    commitEdit();
    return true;
}

// [L3] removeEdge：删除一条边。
// 返回：端点非法、边不存在、被线路使用或底层失败 false。
// 算法：先扫描所有线路的相邻站段，任一段等于该边则拒绝删除。
// [L4] 线路站序里 (a,b) 与 (b,a) 都算使用这条无向边；
//      line.stationCount() 是 int，和 j+1 一起循环。
// [L5] 小结：删除边前必须确认没有线路依赖它，否则线路会变得不合法。
bool Editor::removeEdge(Index from, Index to, std::string* error) {
    if (!checkStation(from, error) || !checkStation(to, error)) {
        return false;
    }
    if (!network_.map().hasEdge(from, to)) {
        return fail(error, "edge does not exist");
    }
    for (std::size_t i = 0; i < network_.lines().size(); ++i) {
        const Line& line = network_.lines()[i];
        for (int j = 0; j + 1 < line.stationCount(); ++j) {
            // [L4] 把 int 下标转成 std::size_t 访问数组。
            const Index a = line.stations()[static_cast<std::size_t>(j)];
            const Index b = line.stations()[static_cast<std::size_t>(j + 1)];
            if ((a == from && b == to) || (a == to && b == from)) {
                return fail(error, "edge is used by line " + line.name() +
                                       "; remove the line first");
            }
        }
    }
    pushUndo();
    if (!network_.map().removeEdge(from, to)) {
        rollbackUndo();
        return fail(error, "failed to remove edge");
    }
    commitEdit();
    return true;
}

// [L3] addLine：新增一条空线路。
// 参数：name 名称（空则自动命名）；color 颜色；error 当前未使用。
// 返回：新线路下标。
// [L4] Line line(-1, ...)：-1 是临时 id，network_.addLine 会重新分配；
//      HeadwayPeriod{0, 86400, 300} 是聚合初始化：0 点到 24 点、间隔 300 秒。
// [L4] (void)error：显式标记参数未使用，避免编译器警告。
// [L5] 小结：新线路默认停站 30 秒、全天 5 分钟一班，交给用户再调整。
int Editor::addLine(const std::string& name, std::uint32_t color, std::string* error) {
    pushUndo();
    Line line(-1, name.empty() ? "Line " + std::to_string(network_.lines().size() + 1) : name,
              color);
    line.ops().dwellSec = 30.0;
    line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
    const int index = network_.addLine(static_cast<Line&&>(line));
    commitEdit();
    (void)error;
    return index;
}

// [L3] addLineWithStops：新增线路并写入站点序列。
// 参数：name/color；stops 站点下标序列（只读引用）；error 可空错误输出。
// 返回：成功返回线路下标；站点不足两个、重复或非法时 -1。
// 算法：先整体校验站序（数量、范围、重复），再创建线路、写站序、补默认区间时间。
// [L4] stops.size() < 2 是无符号比较；kDefaultSegmentRunSec 是编译期常量。
// [L5] 小结：站序在 pushUndo 前校验完毕，失败不产生历史。
int Editor::addLineWithStops(const std::string& name, std::uint32_t color,
                             const DynamicArray<Index>& stops, std::string* error) {
    if (stops.size() < 2) {
        fail(error, "line needs at least two stations");
        return -1;
    }
    for (std::size_t i = 0; i < stops.size(); ++i) {
        if (!checkStation(stops[i], error)) {
            return -1;
        }
        // [L4] 双重循环检查重复站：线路必须是简单路径，不能重复经过同一站。
        for (std::size_t j = 0; j < i; ++j) {
            if (stops[j] == stops[i]) {
                fail(error, "line repeats a station");
                return -1;
            }
        }
    }
    pushUndo();
    Line line(-1, name.empty() ? "Line " + std::to_string(network_.lines().size() + 1) : name,
              color);
    line.ops().dwellSec = 30.0;
    line.ops().headway.push_back(HeadwayPeriod{0, 86400, 300});
    line.setStations(stops);
    // [L4] 每两个相邻站之间补一个默认区间运行时间。
    for (int i = 0; i + 1 < line.stationCount(); ++i) {
        line.ops().segmentRunSec.push_back(kDefaultSegmentRunSec);
    }
    const int index = network_.addLine(static_cast<Line&&>(line));
    commitEdit();
    return index;
}

// [L3] removeLine：删除线路。
// 返回：下标非法或底层失败 false。
bool Editor::removeLine(int line, std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    pushUndo();
    if (!network_.removeLine(line)) {
        rollbackUndo();
        return fail(error, "failed to remove line");
    }
    commitEdit();
    return true;
}

// [L3] appendStop：在线路末尾追加站点。
// 返回：线路/站点非法、重复、与前站无边或失败时 false。
// [L4] current.stations().size() - 1 取末尾下标；stations() 非空由 >0 保证。
// [L5] 小结：追加后若线路达到 2 站，补一个默认区间时间。
bool Editor::appendStop(int line, Index station, std::string* error) {
    if (!checkLine(line, error) || !checkStation(station, error)) {
        return false;
    }
    const Line& current = network_.lines()[static_cast<std::size_t>(line)];
    if (current.containsStation(station)) {
        return fail(error, "line already contains this station");
    }
    if (current.stationCount() > 0) {
        const Index last = current.stations()[current.stations().size() - 1];
        if (!network_.map().hasEdge(last, station)) {
            return fail(error, "consecutive stations have no map edge");
        }
    }

    pushUndo();
    // [L4] 这里重新取一次引用：pushUndo 可能复制网络，但引用仍指向 network_ 内部。
    Line& target = network_.lines()[static_cast<std::size_t>(line)];
    target.stations().push_back(station);
    if (target.stationCount() >= 2) {
        target.ops().segmentRunSec.push_back(kDefaultSegmentRunSec);
    }
    commitEdit();
    return true;
}

// [L3] removeLastStop：删除线路最后一站及对应区间时间。
// 返回：线路非法时 false；否则 true（空线路也算成功）。
// [L4] 站序和区间时间要同步 pop_back，保持“区间数 = 站数 - 1”。
// [L5] 小结：已经是空线路时直接返回，不产生历史。
bool Editor::removeLastStop(int line, std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    Line& target = network_.lines()[static_cast<std::size_t>(line)];
    if (target.stations().empty() && target.ops().segmentRunSec.empty()) return true;
    pushUndo();
    if (!target.stations().empty()) {
        target.stations().pop_back();
    }
    if (!target.ops().segmentRunSec.empty()) {
        target.ops().segmentRunSec.pop_back();
    }
    commitEdit();
    return true;
}

// [L3] setLineStations：整体替换线路站序，并尽量继承区间时间。
// 返回：线路非法、站序非法、候选线路校验失败时 false。
// 算法：
//   1. 校验新站序：范围、不重复、相邻站有边；
//   2. 站序未变化则直接返回；
//   3. 用 sectionTimesForStops 继承旧区间时间，生成候选线路；
//   4. 候选线路校验通过后 pushUndo 并提交。
// [L4] const auto times = ...：返回的是 DynamicArray<SectionTime> 值，const 限定不改。
// [L4] candidate 是局部副本，修改它不影响当前线路，校验失败可安全丢弃。
// [L5] 小结：站序变化时尽量保留用户已设置的区间时间，只有新出现的区间用默认值。
bool Editor::setLineStations(int line, const DynamicArray<Index>& stations,
                             std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    for (std::size_t i = 0; i < stations.size(); ++i) {
        if (!checkStation(stations[i], error)) {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (stations[j] == stations[i]) {
                return fail(error, "line repeats a station");
            }
        }
        if (i > 0 && !network_.map().hasEdge(stations[i - 1], stations[i])) {
            return fail(error, "consecutive stations have no map edge");
        }
    }

    const Line& current = network_.lines()[static_cast<std::size_t>(line)];
    bool unchanged = current.stations().size() == stations.size();
    // [L4] 用 unchanged 做循环条件：一旦不同立即停止比较。
    for (std::size_t i = 0; unchanged && i < stations.size(); ++i) {
        unchanged = current.stations()[i] == stations[i];
    }
    if (unchanged) return true;

    const auto times = sectionTimesForStops(current.stations(), current.ops().segmentRunSec, stations);
    Line candidate = current;
    candidate.setStations(stations);
    candidate.ops().segmentRunSec.clear();
    for (std::size_t i = 0; i < times.size(); ++i) candidate.ops().segmentRunSec.push_back(times[i].seconds);
    // [L4] 少于 2 站时无法校验区间（也没有区间），先允许保存，后续由整体校验把关。
    if (stations.size() >= 2) {
        std::string validateError;
        if (!candidate.validate(network_.map(), &validateError)) {
            return fail(error, validateError);
        }
    }

    pushUndo();
    // [L4] 用移动赋值把候选线路放进数组，避免复制其动态数组。
    network_.lines()[static_cast<std::size_t>(line)] = static_cast<Line&&>(candidate);
    commitEdit();
    return true;
}

// [L3] setLineTimes：设置停站时间与全部区间运行时间。
// 参数：line 线路下标；dwellSec 停站秒数；segmentRunSec 区间秒数（按值传入）；
//       error 可空错误输出。
// 返回：数量不匹配、数值非法时 false；否则 true（无变化也返回 true）。
// 算法：先校验数量与每个数值，检查是否真的变化，有变化才 pushUndo 并提交。
// [L4] segmentRunSec 按值传入，最后用 std::move 移进 ops，避免复制。
// [L4] std::isfinite 排除 NaN / inf；dwellSec < 0 排除负值。
// [L5] 小结：数值无变化时直接返回，不产生无意义的历史记录。
bool Editor::setLineTimes(int line, double dwellSec, DynamicArray<double> segmentRunSec,
                          std::string* error) {
    if (!checkLine(line, error)) return false;
    Line& target = network_.lines()[static_cast<std::size_t>(line)];
    const std::size_t count = target.stations().size();
    // [L4] 区间数必须等于 站数 - 1；count 为 0 时要求 0 个区间。
    if (segmentRunSec.size() != (count > 0 ? count - 1 : 0)) {
        return fail(error, "expected one running time per section");
    }
    if (!std::isfinite(dwellSec) || dwellSec < 0) {
        return fail(error, "dwell time must be a non-negative finite number");
    }
    auto& ops = target.ops();
    bool changed = dwellSec != ops.dwellSec || segmentRunSec.size() != ops.segmentRunSec.size();
    for (std::size_t i = 0; i < segmentRunSec.size(); ++i) {
        const double seconds = segmentRunSec[i];
        if (!std::isfinite(seconds) || seconds < 0) {
            return fail(error, "running time must be a non-negative finite number");
        }
        if (!changed && seconds != ops.segmentRunSec[i]) changed = true;
    }
    if (!changed) return true;
    pushUndo();
    ops.dwellSec = dwellSec;
    // [L4] std::move 把按值传入的数组内容移进成员，避免再复制一遍。
    ops.segmentRunSec = std::move(segmentRunSec);
    commitEdit();
    return true;
}

// [L3] replaceLine：用完整的新线路替换指定线路。
// 参数：line 目标下标；updated 新线路（按值传入）；error 可空错误输出。
// 返回：下标非法或新线路校验失败 false。
// [L4] updated.setId(line) 保证 id 与数组位置一致，避免外部传入错误 id。
// [L4] updated 按值传入，提交时用移动赋值接管，调用方对象不受影响。
bool Editor::replaceLine(int line, Line updated, std::string* error) {
    if (!checkLine(line, error)) {
        return false;
    }
    updated.setId(line);
    std::string validateError;
    if (!updated.validate(network_.map(), &validateError)) {
        return fail(error, validateError);
    }
    pushUndo();
    network_.lines()[static_cast<std::size_t>(line)] =
        static_cast<Line&&>(updated);
    commitEdit();
    return true;
}

// [L3] setLines：整体替换全部线路（用于自动规划结果）。
// 参数：lines 新线路数组（按值传入）；error 可空错误输出。
// 返回：任一条线路校验失败 false；否则 true。
// 算法：先重新编号并逐条校验，全部通过后清空旧线路并逐条移动加入。
// [L4] lines[i].setId(static_cast<int>(i))：下标是无符号，线路 id 是 int，
//      需要显式转换。
// [L5] 小结：先校验后修改，保证失败时不破坏现有线网；整个替换只占一步撤销。
bool Editor::setLines(DynamicArray<Line> lines, std::string* error) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        lines[i].setId(static_cast<int>(i));
        std::string validateError;
        if (!lines[i].validate(network_.map(), &validateError)) {
            return fail(error, validateError);
        }
    }
    pushUndo();
    network_.clearLines();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        network_.addLine(static_cast<Line&&>(lines[i]));
    }
    commitEdit();
    return true;
}

// [L3] setTransferTime：设置某站两条线路之间的换乘时间。
// 返回：站点/线路非法、两条线路相同、时间为负或底层失败 false。
// [L4] fromLine/toLine 先用 checkLine 校验范围；seconds 不允许负数。
bool Editor::setTransferTime(Index station, int fromLine, int toLine, double seconds,
                             std::string* error) {
    if (!checkStation(station, error) || !checkLine(fromLine, error) ||
        !checkLine(toLine, error)) {
        return false;
    }
    if (fromLine == toLine) {
        return fail(error, "transfer lines must differ");
    }
    if (seconds < 0.0) {
        return fail(error, "transfer time cannot be negative");
    }
    pushUndo();
    if (!network_.setTransferTime(station, fromLine, toLine, seconds)) {
        rollbackUndo();
        return fail(error, "failed to set transfer time");
    }
    commitEdit();
    return true;
}

// [L3] setTransferTimes：批量设置换乘时间。
// 参数：records 换乘记录数组（只读引用）；error 可空错误输出。
// 返回：任一条非法 false；空数组也返回 true。
// 算法：先整体校验，全部通过后在一次 pushUndo 内逐条写入。
// [L4] kTransferIndexLimit 限制线路/站点编号上限，防止越界或非法值；
//      std::isfinite 排除 NaN / inf。
// [L5] 小结：批量写入只占一步撤销；任一记录非法时整个批次都不提交。
bool Editor::setTransferTimes(const DynamicArray<TransferRecord>& records,
                              std::string* error) {
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        if (!checkStation(record.station, error) || !checkLine(record.fromLine, error) ||
            !checkLine(record.toLine, error)) {
            return false;
        }
        if (record.fromLine == record.toLine) {
            return fail(error, "transfer lines must differ");
        }
        if (!std::isfinite(record.seconds) || record.seconds < 0.0 ||
            record.station >= kTransferIndexLimit || record.fromLine >= kTransferIndexLimit ||
            record.toLine >= kTransferIndexLimit) {
            return fail(error, "invalid transfer record");
        }
    }
    if (records.empty()) {
        return true;
    }
    pushUndo();
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        network_.setTransferTime(record.station, record.fromLine, record.toLine,
                                 record.seconds);
    }
    commitEdit();
    return true;
}

// [L3] pushUndo：把当前状态压入撤销栈。
// 副作用：undo_ 多一条快照。
// [L4] undo_.push_back({network_, metadata_.nearestX}) 是聚合初始化 HistoryEntry：
//      复制当前 Network 与 nearestX，形成完整快照。
// [L5] 小结：必须在修改数据之前调用；之后失败要 rollbackUndo。
void Editor::pushUndo() {
    undo_.push_back({network_, metadata_.nearestX});
}

// [L3] updateCounts：同步元数据中的站点数与线路数。
// [L4] lines().size() 是无符号，显式 static_cast<int> 写入 lineCount。
void Editor::updateCounts() {
    metadata_.stationCount = network_.map().stationCount();
    metadata_.lineCount = static_cast<int>(network_.lines().size());
}

// [L3] commitEdit：一次成功修改后的收尾。
// 副作用：更新计数、必要时让保存点失效、清空重做栈。
// [L4] savedPosition_ && *savedPosition_ >= undo_.size()：
//      optional 先判断有值，再解引用取保存位置；
//      pushUndo 已经让历史位置 +1，若保存点不在这条分支上则丢弃。
// [L5] 小结：成功分支会丢弃原重做栈；失败分支不调用本函数，因此重做栈保留。
void Editor::commitEdit() {
    updateCounts();
    // pushUndo has already advanced the cursor by one. The former future is lost
    // only when the edit succeeds; a rejected edit retains its redo and savepoint.
    if (savedPosition_ && *savedPosition_ >= undo_.size()) {
        savedPosition_.reset();
    }
    redo_.clear();
}

// [L3] rollbackUndo：撤销刚才压入的快照。
// 副作用：undo_ 弹出一条。
// [L5] 小结：修改失败后调用，恢复“命令开始前”的历史状态。
void Editor::rollbackUndo() {
    if (!undo_.empty()) {
        undo_.pop_back();
    }
}

// [L3] restoreHistory：在 undo/redo 之间搬运一份快照。
// 参数：from 来源栈；to 目标栈（两者都是引用，直接操作成员数组）。
// 返回：来源为空 false；否则 true。
// 算法：把当前状态压入目标栈，再从来源栈顶恢复 network 与 nearestX。
// [L4] to.push_back(HistoryEntry{}) 先放一个空条目占位，随后用赋值填充；
//      这样避免在 push_back 时复制整份网络。
// [L4] std::move 把当前网络移入历史、再把历史移回当前，交换语义但不复制数据。
// [L5] 小结：撤销/重做共用本函数，只是源/目标栈互换；保证历史数据不丢失。
bool Editor::restoreHistory(DynamicArray<HistoryEntry>& from, DynamicArray<HistoryEntry>& to) {
    if (from.empty()) return false;
    to.push_back(HistoryEntry{});
    auto& previous = from.back();
    to.back().network = std::move(network_);
    to.back().nearestX = metadata_.nearestX;
    network_ = std::move(previous.network);
    metadata_.nearestX = previous.nearestX;
    updateCounts();
    from.pop_back();
    return true;
}

// [L3] undo：回退一步。
// [L4] 把 undo_ 作为来源、redo_ 作为目标；返回是否成功。
bool Editor::undo() { return restoreHistory(undo_, redo_); }
// [L3] redo：前进一步。
// [L4] 把 redo_ 作为来源、undo_ 作为目标。
bool Editor::redo() { return restoreHistory(redo_, undo_); }

// [L3] resolveJunctions：为指定背景要素处理与其他线状要素的交点。
// 参数：element 被修改/新增的背景要素下标。
// 算法：
//   1. 只处理开放线状要素，且只与同高程（level 相同）的线状要素求交；
//   2. 逐线段两两求交，把交点按“哪个要素、哪段、参数”记录；
//   3. 对所有有交点的要素调用 applySplitPoints 插入共享顶点。
// 复杂度：O(要素数 × 线段数²)，要素规模小可接受。
// [L4] std::vector<std::vector<SegmentHit>> splits(features.size())：
//      外层按要素分组，内层是该要素上的交点集合。
// [L4] &t / &u / &point：把局部变量地址作为输出参数传给 intersectSegments。
// [L5] 小结：这让“道路与河流交叉”在数据上真正共享一个顶点，形成隐式 Junction；
// 平行/共线不打断，避免退化。
void Editor::resolveJunctions(int element) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return;
    }
    DynamicArray<BackgroundFeature>& features = network_.map().backgroundFeatures();
    const BackgroundFeature& changed = features[static_cast<std::size_t>(element)];
    if (!isLinearFeature(changed)) {
        return;
    }
    std::vector<std::vector<SegmentHit>> splits(features.size());
    for (std::size_t other = 0; other < features.size(); ++other) {
        // [L4] other 是无符号，和 int 的 element 比较前先转 int。
        if (static_cast<int>(other) == element) {
            continue;
        }
        const BackgroundFeature& target = features[other];
        // [L4] 只与同高程的线状要素相交；不同高程表示立体交叉，不打断。
        if (!isLinearFeature(target) || target.level != changed.level) {
            continue;
        }
        for (std::size_t i = 0; i + 1 < changed.points.size(); ++i) {
            for (std::size_t j = 0; j + 1 < target.points.size(); ++j) {
                double t = 0.0;
                double u = 0.0;
                Vec2 point;
                if (!intersectSegments(changed.points[i], changed.points[i + 1],
                                       target.points[j], target.points[j + 1], &t, &u,
                                       &point)) {
                    continue;
                }
                // [L4] static_cast<int>(i) / (j)：把线段下标转成 SegmentHit::segment。
                splits[static_cast<std::size_t>(element)].push_back(
                    SegmentHit{static_cast<int>(i), t, point});
                splits[other].push_back(SegmentHit{static_cast<int>(j), u, point});
            }
        }
    }
    for (std::size_t i = 0; i < features.size(); ++i) {
        if (!splits[i].empty()) {
            applySplitPoints(features[i], splits[i]);
        }
    }
}

// [L3] nextBackgroundId：按前缀生成唯一背景要素 id。
// 参数：prefix 前缀（空则用 "bg"）；返回 "<前缀>-<数字>"。
// 算法：从 1 递增，扫描现有要素 id，找到未占用的立即返回。
// 复杂度：O(候选数 × 要素数)。
// [L4] base 是局部副本：prefix 为空时替换成 "bg"，不修改调用方字符串。
// [L5] 小结：只保证当前地图内唯一；删除后编号可能被复用。
std::string Editor::nextBackgroundId(const std::string& prefix) const {
    const std::string base = prefix.empty() ? "bg" : prefix;
    for (int i = 1;; ++i) {
        const std::string id = base + "-" + std::to_string(i);
        bool taken = false;
        for (std::size_t k = 0; k < network_.map().backgroundFeatures().size(); ++k) {
            if (network_.map().backgroundFeatures()[k].id == id) {
                taken = true;
                break;
            }
        }
        if (!taken) {
            return id;
        }
    }
}

// [L3] addBackground：新增背景要素。
// 参数：feature 要素（按值传入，内部可补 id/名称）；error 可空错误输出。
// 返回：新要素下标；点为空时 kInvalidIndex。
// 算法：补 id/名称 -> pushUndo -> 加入地图 -> 处理交点 -> commitEdit。
// [L4] feature 按值传入，函数内的修改只作用于副本，提交时移动进地图。
// [L4] 新要素下标 = 加入后的 size - 1。
// [L5] 小结：交点处理在加入后立即执行，保证新线与其他线共享交点。
int Editor::addBackground(BackgroundFeature feature, std::string* error) {
    if (feature.points.empty()) {
        fail(error, "background element has no points");
        return kInvalidIndex;
    }
    if (feature.id.empty()) {
        feature.id = nextBackgroundId(backgroundKindName(feature.kind));
    }
    if (feature.name.empty() && feature.kind != BackgroundKind::Boundary) {
        feature.name = feature.id;
    }
    pushUndo();
    network_.map().addBackgroundFeature(feature);
    const int index = static_cast<int>(network_.map().backgroundFeatures().size()) - 1;
    resolveJunctions(index);
    commitEdit();
    return index;
}

// [L3] replaceBackground：整体替换背景要素。
// 参数：index 目标下标；feature 新要素；error 可空错误输出。
// 返回：下标非法或点为空 false。
// [L4] 保留原 id：若新要素没带 id，就用旧 id，避免引用失效。
// [L5] 小结：替换后重新处理交点；旧交点不会自动移除，属于已知限制。
bool Editor::replaceBackground(int index, BackgroundFeature feature, std::string* error) {
    if (index < 0 ||
        index >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    if (feature.points.empty()) {
        return fail(error, "background element has no points");
    }
    const std::string id = network_.map().backgroundFeatures()[index].id;
    if (feature.id.empty()) {
        feature.id = id;
    }
    pushUndo();
    network_.map().backgroundFeatures()[static_cast<std::size_t>(index)] = feature;
    resolveJunctions(index);
    commitEdit();
    return true;
}

// [L3] removeBackground：删除背景要素。
// 返回：下标非法 false；否则 true。
// [L4] erase(下标) 会把后续要素前移，外部若持有下标需要重新获取。
bool Editor::removeBackground(int index, std::string* error) {
    if (index < 0 ||
        index >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    pushUndo();
    network_.map().backgroundFeatures().erase(static_cast<std::size_t>(index));
    commitEdit();
    return true;
}

// [L3] moveBackgroundVertex：移动一个顶点。
// 返回：要素或顶点下标非法 false；否则 true。
// [L4] 先取要素引用，再校验顶点范围；两处 int 与无符号 size 比较都显式转换。
bool Editor::moveBackgroundVertex(int element, int vertex, double x, double y,
                                  std::string* error) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    BackgroundFeature& feature =
        network_.map().backgroundFeatures()[static_cast<std::size_t>(element)];
    if (vertex < 0 || vertex >= static_cast<int>(feature.points.size())) {
        return fail(error, "invalid vertex index");
    }
    pushUndo();
    feature.points[static_cast<std::size_t>(vertex)] = Vec2{x, y};
    commitEdit();
    return true;
}

// [L3] insertBackgroundVertex：在指定顶点之后插入新顶点。
// 参数：element 要素下标；afterVertex 在它之后插入（-1 表示插到最前）；
//       x/y 新顶点坐标；error 可空错误输出。
// 返回：要素或顶点下标非法 false。
// 算法：push_back 空位 -> 从尾部向前搬运 -> 在目标位置写入新点；
//       widths 非空时同步插入一个宽度。
// [L4] position = afterVertex + 1：-1 时 position 为 0，即插到最前。
// [L4] 从 size-1 递减到 position 的循环把元素整体后移一位。
// [L5] 小结：保持 points 与 widths 长度一致；新宽度取要素默认宽或 0.05。
bool Editor::insertBackgroundVertex(int element, int afterVertex, double x, double y,
                                    std::string* error) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    BackgroundFeature& feature =
        network_.map().backgroundFeatures()[static_cast<std::size_t>(element)];
    if (afterVertex < -1 || afterVertex >= static_cast<int>(feature.points.size())) {
        return fail(error, "invalid vertex index");
    }
    pushUndo();
    const std::size_t position = static_cast<std::size_t>(afterVertex + 1);
    feature.points.push_back(Vec2{});
    for (std::size_t i = feature.points.size() - 1; i > position; --i) {
        feature.points[i] = feature.points[i - 1];
    }
    feature.points[position] = Vec2{x, y};
    if (!feature.widths.empty()) {
        const double width = feature.width > 0.0 ? feature.width : 0.05;
        feature.widths.push_back(width);
        for (std::size_t i = feature.widths.size() - 1; i > position; --i) {
            feature.widths[i] = feature.widths[i - 1];
        }
        feature.widths[position] = width;
    }
    commitEdit();
    return true;
}

// [L3] removeBackgroundVertex：删除一个顶点。
// 返回：下标非法或剩余点数低于下限 false。
// [L4] 最小点数：闭合要素 3 个（成面），开放要素 1 个（至少一个点）。
// [L4] 宽度数组存在且下标有效时同步删除，保持 points/widths 对齐。
// [L5] 小结：删除后不再恢复交点，属于已知限制。
bool Editor::removeBackgroundVertex(int element, int vertex, std::string* error) {
    if (element < 0 ||
        element >= static_cast<int>(network_.map().backgroundFeatures().size())) {
        return fail(error, "invalid background index");
    }
    BackgroundFeature& feature =
        network_.map().backgroundFeatures()[static_cast<std::size_t>(element)];
    if (vertex < 0 || vertex >= static_cast<int>(feature.points.size())) {
        return fail(error, "invalid vertex index");
    }
    const int minimum = feature.closed ? 3 : 1;
    if (static_cast<int>(feature.points.size()) <= minimum) {
        return fail(error, "element needs at least " + std::to_string(minimum) +
                               " points");
    }
    pushUndo();
    feature.points.erase(static_cast<std::size_t>(vertex));
    if (!feature.widths.empty() && vertex < static_cast<int>(feature.widths.size())) {
        feature.widths.erase(static_cast<std::size_t>(vertex));
    }
    commitEdit();
    return true;
}

// [L3] setNearestX：修改最近邻站点数设置。
// 参数：value 新值（内部钳到 >= 1）。
// 副作用：值变化时记录一步历史。
// [L4] std::max(1, value) 保证至少连 1 个邻居，避免退化配置。
// [L5] 小结：只是元数据修改，不改动现有边；重建边由 rebuildNearestEdges 负责。
void Editor::setNearestX(int value) {
    value = std::max(1, value);
    if (value == metadata_.nearestX) return;
    pushUndo();
    metadata_.nearestX = value;
    commitEdit();
}

// [L3] rebuildNearestEdges：按最近邻参数为所有站点补齐边。
// 参数：nearestX 每个站点连接数量（钳到 >= 1）。
// 返回：新增边数。
// 算法：pushUndo -> connectNearestStations -> 有新增或参数变化才提交，否则回滚。
// [L4] added > 0 || nearestX != metadata_.nearestX：只有确实发生变化才保留历史，
//      否则 rollbackUndo 丢弃空操作。
// [L5] 小结：已有边不会被删除，只“补齐”；无变化时不污染撤销栈。
int Editor::rebuildNearestEdges(int nearestX) {
    nearestX = std::max(1, nearestX);
    pushUndo();
    const int added = network_.map().connectNearestStations(nearestX);
    if (added > 0 || nearestX != metadata_.nearestX) {
        metadata_.nearestX = nearestX;
        commitEdit();
    } else {
        rollbackUndo();
    }
    return added;
}

// [L3] resetNetwork：整体载入一个网络并重置编辑器状态。
// 参数：network 新网络（按值传入）。
// 副作用：替换 network_、重置 metadata_、清空 undo_/redo_、标记为已保存。
// [L4] metadata_ = CityMeta{} 用聚合/默认构造重置所有字段，再单独设 nearestX。
// [L4] static_cast<Network&&>(network) 移动接管，避免复制整份网络。
// [L5] 小结：新建文档、载入文件、载入城市包都走这里，保证历史与脏标记一致。
void Editor::resetNetwork(Network network) {
    metadata_ = CityMeta{};
    metadata_.nearestX = 1;
    network_ = static_cast<Network&&>(network);
    updateCounts();
    undo_.clear();
    redo_.clear();
    markClean();
}

// [L5] 本文件小结：所有编辑命令统一遵循“校验 -> pushUndo -> 修改 ->
// rollbackUndo/commitEdit”的模板；失败不产生历史，成功才清空重做栈并维护保存点。
// 删除站点、整体替换线网采用“先在候选对象上构建并校验，再整体移动替换”的方式，
// 保证编辑失败时当前文档不被破坏。
}  // namespace uc
