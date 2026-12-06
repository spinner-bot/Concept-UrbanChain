// ============================================================================
// [L1] 文件：scene/scene_builder.cpp
// 模块：scene · 平台无关渲染场景
// 职责：实现 buildScene：把 Network 中的背景要素、地图边、线路、站点、预览
//       转换成带 z 顺序的 SceneSnapshot。
// 依赖：core/background.h（背景要素与种类）、core/spline.h（Catmull-Rom 平滑）、
//       core/network.h、scene/scene_types.h。
// 关键概念：
//   - 坐标系：业务坐标 y 向上，画布坐标 y 向下，所有点先经 toCanvas 翻转；
//   - 图层：固定层（背景/边 2/线路 3/站点 4/预览 5）+ 背景按 level/layer 动态分层；
//   - 包围盒：所有加入场景的点都扩展 min/max，供视图自适应缩放；
//   - 语义索引：每个图元带 semanticKind/semanticIndex，点击时可反查业务对象。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现 buildScene 与坐标转换；声明见 scene_builder.h。
#include "scene/scene_builder.h"

// [L4] <algorithm> 提供 std::max / std::min，用于夹取与包围盒更新。
#include <algorithm>
// [L4] <cmath> 在平滑、数值处理中备用（本文件以 std::max/min 为主）。
#include <cmath>

// [L4] BackgroundFeature / BackgroundKind：背景要素的数据结构与种类枚举。
#include "core/background.h"
// [L4] catmullRomSpline：把折线平滑成曲线（河流、线路、预览路径）。
#include "core/spline.h"

// [L4] namespace uc + scene：与头文件一致。
namespace uc {
namespace scene {
// [L4] 匿名 namespace：构建辅助函数只在本编译单元可见。
namespace {

// [L4] constexpr：编译期整型常量，用作图层 z 值；语义化命名避免魔法数字散落。
constexpr int kEdgeLayer = 2;
constexpr int kLineLayer = 3;
constexpr int kStationLayer = 4;
constexpr int kOverlayLayer = 5;

// ---------------------------------------------------------------------------
// [L2] Builder：场景构建过程的“工作台”，聚合快照、图层查找、图元创建与包围盒。
// 成员变量表：
//   snapshot  正在构建的快照，最终被移出返回；
//   nextId    下一个图元编号，单调递增，保证快照内 id 唯一。
// 所有权：snapshot 由本对象拥有，最后通过 std::move 交给调用方。
// 生命周期：buildScene 内的局部对象，函数返回时销毁（snapshot 已被移走）。
// 设计：把“创建层/加图元/扩包围盒”这些重复动作集中，避免各 addXxx 重复代码。
// ---------------------------------------------------------------------------
struct Builder {
    SceneSnapshot snapshot;
    int nextId = 0;

    // [L3] layer：按 z 查找图层，找不到就创建。
    // 参数：z 图层顺序值。返回：该层引用（可直接继续添加图元）。
    // 副作用：可能向 snapshot.layers 追加新层。
    // [L4] 返回 SceneLayer& 而不是拷贝：调用方要往层里继续 push 图元。
    // [L4] 注意先 push_back 再取引用：push_back 可能重新分配内存，
    //      若先取引用再 push，引用会失效（悬垂引用）。
    SceneLayer& layer(int z) {
        for (std::size_t i = 0; i < snapshot.layers.size(); ++i) {
            if (snapshot.layers[i].z == z) {
                return snapshot.layers[i];
            }
        }
        // [L4] SceneLayer{} 是聚合初始化（空层）；这里只关心 z。
        snapshot.layers.push_back(SceneLayer{});
        SceneLayer& created = snapshot.layers[snapshot.layers.size() - 1];
        created.z = z;
        return created;
    }

    // [L3] extendBounds：把一个画布点并入全局包围盒。
    // 参数：point 画布坐标。副作用：更新 snapshot.min/max/hasBounds。
    // [L4] 首次调用时 min/max 都设为该点，并置 hasBounds = true；
    //      之后逐分量取 min/max，包围盒始终覆盖所有已加入的点。
    void extendBounds(const Vec2& point) {
        if (!snapshot.hasBounds) {
            snapshot.min = point;
            snapshot.max = point;
            snapshot.hasBounds = true;
            return;
        }
        snapshot.min.x = std::min(snapshot.min.x, point.x);
        snapshot.min.y = std::min(snapshot.min.y, point.y);
        snapshot.max.x = std::max(snapshot.max.x, point.x);
        snapshot.max.y = std::max(snapshot.max.y, point.y);
    }

    // [L3] add：在指定图层新建一个图元并返回其引用。
    // 参数：z 图层；kind 几何形状。返回：新图元引用（调用方填写其余字段）。
    // 副作用：可能创建图层；nextId 递增。
    // [L4] 同样避免“先取引用后 push_back”：先 push 空图元，再取末尾引用。
    // [L4] nextId++ 是后置自增：先用当前值赋 id，再自增给下一个。
    ScenePrimitive& add(int z, PrimitiveKind kind) {
        SceneLayer& target = layer(z);
        target.primitives.push_back(ScenePrimitive{});
        ScenePrimitive& primitive = target.primitives[target.primitives.size() - 1];
        primitive.id = nextId++;
        primitive.kind = kind;
        return primitive;
    }
};

// [L3] canvasPoints：把背景要素的地图坐标批量转换为画布坐标。
// 参数：feature 背景要素。返回：新的画布坐标数组。
// [L4] feature.points 是地图坐标（y 向上），逐个调用 toCanvas 翻转 y。
DynamicArray<Vec2> canvasPoints(const BackgroundFeature& feature) {
    DynamicArray<Vec2> points;
    for (std::size_t i = 0; i < feature.points.size(); ++i) {
        const Vec2 point = toCanvas(feature.points[i]);
        points.push_back(point);
    }
    return points;
}

// [L3] smoothPoints：对点数足够多的折线做 Catmull-Rom 平滑。
// 参数：points 画布坐标。返回：平滑后的点序列；少于 3 点原样返回。
// [L4] 少于 3 点无法构造样条，直接返回输入；返回类型是值，调用方拿到独立副本。
// [L4] catmullRomSpline(points, 16, 0.5)：每段插值 16 份，张力 0.5。
DynamicArray<Vec2> smoothPoints(const DynamicArray<Vec2>& points) {
    if (points.size() < 3) {
        return points;
    }
    return catmullRomSpline(points, 16, 0.5);
}

// [L3] backgroundZ：把背景要素的 level/layer 映射成唯一且有序的 z 值。
// 参数：feature 背景要素。返回：z 值。
// [L4] 灵魂公式：z = -10000 + level*400 + layer。
//      level 先夹到 [-2,9]、layer 夹到 [-200,200]，保证相邻 level 区间不重叠；
//      背景整体排在固定图层（边=2、线路=3…）之前，所以基数取 -10000。
// 复杂度：O(1)。
int backgroundZ(const BackgroundFeature& feature) {
    const int level = std::max(-2, std::min(9, feature.level));
    const int layer = std::max(-200, std::min(200, feature.layer));
    return -10000 + level * 400 + layer;
}

// [L3] sortedBackground：计算背景要素的绘制顺序（稳定升序）。
// 参数：map 提供背景要素数组。返回：下标数组 order，按 level 升序、
//       同 level 按 layer 升序、完全相同则保持原顺序。
// 算法：对下标做插入排序，比较的是要素的 level/layer；相等时因 `<=` 提前停止，
//       保持稳定（原顺序不变）。
// 复杂度：O(n²)，背景数量通常不大，实现简单。
// 背景按 level → layer → 原顺序 排序后绘制。
DynamicArray<std::size_t> sortedBackground(const Map& map) {
    DynamicArray<std::size_t> order;
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        order.push_back(i);
    }
    // [L4] 对“下标数组”排序，而不是对要素本体排序：避免复制大对象，
    //      比较时再通过 order[j-1] 去 map 中取要素。
    for (std::size_t i = 1; i < order.size(); ++i) {
        const std::size_t value = order[i];
        const BackgroundFeature& current = map.backgroundFeatures()[value];
        std::size_t j = i;
        while (j > 0) {
            const BackgroundFeature& previous = map.backgroundFeatures()[order[j - 1]];
            // [L4] after 为 true 表示 previous 应排在 current 之前（已有序），停止内移；
            //      `<=` 让相同 level/layer 的要素保持原相对顺序（稳定排序）。
            const bool after =
                previous.level < current.level ||
                (previous.level == current.level && previous.layer <= current.layer);
            if (after) {
                break;
            }
            order[j] = order[j - 1];
            --j;
        }
        order[j] = value;
    }
    return order;
    // [L5] 小结：先排序再绘制，保证“低 level/低 layer 的背景先画、被后画的高层覆盖”。
}

// [L3] addBackground：把所有可见背景要素转换为图元并加入场景。
// 参数：builder 构建工作台；network 提供 Map 与背景要素。
// 副作用：向 builder 的图层追加图元、扩展包围盒。
// 处理分支（按要素类型/形状）：
//   - Place 或单点：画一个圆点 + 名称文字；
//   - 闭合且 >=3 点：Polygon，按 Region/Park/Hospital/Water 选填充角色并加居中标题；
//   - Road：双层折线（外描边 + 路面），宽度可配置；
//   - Rail：单折线；River：平滑双层（河岸 + 水面）+ 居中名称；
//   - Coast：平滑折线；其他未处理类型：虚线 Boundary/Mountain。
//   - 非 River 且有字体：在折线中点附近补名称文字。
// 复杂度：O(要素数 × 点数)；平滑会增加采样点，但仍线性。
void addBackground(Builder& builder, const Network& network) {
    const Map& map = network.map();
    const DynamicArray<std::size_t> order = sortedBackground(map);
    for (std::size_t o = 0; o < order.size(); ++o) {
        const std::size_t i = order[o];
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        // [L4] 不可见要素直接跳过；z 先算好，后续所有图元共用一个图层。
        if (!feature.visible) {
            continue;
        }
        const int z = backgroundZ(feature);
        // [L4] 没有点就无法画任何几何；保护 points[0] 等后续访问不越界。
        if (feature.points.empty()) {
            continue;
        }
        // [L4] 名称优先用 name，为空时退回 id；三元表达式返回 const char&/std::string，
        //      这里整体赋给 std::string 做一次构造。
        const std::string label = feature.name.empty() ? feature.id : feature.name;
        const DynamicArray<Vec2> points = canvasPoints(feature);
        // [L4] 所有背景点都参与包围盒，即使某些点最终只用于引线/标签。
        for (std::size_t p = 0; p < points.size(); ++p) {
            builder.extendBounds(points[p]);
        }

        // [L4] Place 或退化单点都按“点标注”处理：圆点 + 右上角文字。
        if (feature.kind == BackgroundKind::Place || points.size() == 1) {
            ScenePrimitive& dot = builder.add(z, PrimitiveKind::Circle);
            dot.center = points[0];
            dot.radius = 4.5;
            dot.screenSpace = true;
            dot.style.role = StyleRole::Place;
            dot.style.hasColor = feature.hasColor;
            dot.style.color = feature.color;
            dot.semanticKind = SemanticKind::Background;
            dot.semanticIndex = static_cast<int>(i);
            ScenePrimitive& name = builder.add(z, PrimitiveKind::Text);
            name.text = label;
            name.font = feature.labelFont;
            name.textPosition = Vec2{points[0].x + 7.0, points[0].y - 7.0};
            name.screenSpace = true;
            name.style.role = StyleRole::Label;
            name.style.hasColor = true;
            name.style.color = 0x334155;
            name.semanticKind = SemanticKind::Background;
            name.semanticIndex = static_cast<int>(i);
            continue;
        }

        // [L4] 闭合多边形：至少 3 点才能构成面；按背景种类选择填充角色。
        if (feature.closed && points.size() >= 3) {
            StyleRole role = StyleRole::Boundary;
            if (feature.kind == BackgroundKind::Region) {
                role = StyleRole::Region;
            } else if (feature.kind == BackgroundKind::Park) {
                role = StyleRole::Park;
            } else if (feature.kind == BackgroundKind::Hospital) {
                role = StyleRole::Hospital;
            } else if (feature.kind == BackgroundKind::Water) {
                role = StyleRole::Water;
            } else {
                continue;
            }
            ScenePrimitive& primitive = builder.add(z, PrimitiveKind::Polygon);
            primitive.points = points;
            primitive.style.role = role;
            primitive.style.width = 1.2;
            primitive.style.hasColor = feature.hasColor;
            primitive.style.color = feature.color;
            primitive.semanticKind = SemanticKind::Background;
            primitive.semanticIndex = static_cast<int>(i);

            if (role == StyleRole::Water || role == StyleRole::Park ||
                role == StyleRole::Hospital || role == StyleRole::Region) {
                // [L4] 用顶点算术平均近似多边形中心，作为标题文字锚点；
                //      这不是几何质心，但对区域/水面/公园的标注足够。
                Vec2 center;
                for (std::size_t p = 0; p < points.size(); ++p) {
                    center.x += points[p].x;
                    center.y += points[p].y;
                }
                // [L4] points.size() 是 std::size_t，必须转 double 再做浮点除法，
                //      否则得到的是整数除法（这里显式转换以表达意图）。
                center.x /= static_cast<double>(points.size());
                center.y /= static_cast<double>(points.size());
                ScenePrimitive& caption = builder.add(z, PrimitiveKind::Text);
                caption.text = label;
                caption.font = feature.labelFont;
                caption.textPosition = center;
                caption.screenSpace = true;
                caption.style.role = StyleRole::Label;
                caption.style.hasColor = true;
                caption.style.bold = true;
                caption.style.color = role == StyleRole::Water ? 0x2c6e8f
                                      : role == StyleRole::Park ? 0x3d6b35
                                      : role == StyleRole::Hospital ? 0x9b2c2c
                                                                    : 0x475569;
                caption.semanticKind = SemanticKind::Background;
                caption.semanticIndex = static_cast<int>(i);
            }
            continue;
        }

        // [L4] 道路画两层：先画更宽的 RoadOuter 作为描边，再画较窄的 RoadSurface，
        //      形成“黑边 + 彩色路面”的观感；两层 z 相同，靠加入顺序决定覆盖。
        if (feature.kind == BackgroundKind::Road) {
            const double width = feature.width > 0.0 ? feature.width : 1.2;
            ScenePrimitive& outer = builder.add(z, PrimitiveKind::Polyline);
            outer.points = points;
            outer.style.role = StyleRole::RoadOuter;
            outer.style.width = width + std::max(0.012, width * 0.18);
            outer.semanticKind = SemanticKind::Background;
            outer.semanticIndex = static_cast<int>(i);
            ScenePrimitive& surface = builder.add(z, PrimitiveKind::Polyline);
            surface.points = points;
            surface.style.role = StyleRole::RoadSurface;
            surface.style.width = width * 0.72;
            surface.style.hasColor = feature.hasColor;
            surface.style.color = feature.color;
            surface.semanticKind = SemanticKind::Background;
            surface.semanticIndex = static_cast<int>(i);
        } else if (feature.kind == BackgroundKind::Rail) {
            ScenePrimitive& rail = builder.add(z, PrimitiveKind::Polyline);
            rail.points = points;
            rail.style.role = StyleRole::Rail;
            rail.style.width = feature.width > 0.0 ? feature.width : 0.6;
            rail.style.hasColor = feature.hasColor;
            rail.style.color = feature.color;
            rail.semanticKind = SemanticKind::Background;
            rail.semanticIndex = static_cast<int>(i);
        // [L4] 河流先平滑再画双层：较宽的 RiverBank 作河岸，较窄的 RiverSurface 作水面。
        } else if (feature.kind == BackgroundKind::River) {
            const double width = feature.width > 0.0 ? feature.width : 3.2;
            const DynamicArray<Vec2> smooth = smoothPoints(points);
            ScenePrimitive& bank = builder.add(z, PrimitiveKind::Polyline);
            bank.points = smooth;
            bank.style.role = StyleRole::RiverBank;
            bank.style.width = width + std::max(0.02, width * 0.18);
            bank.semanticKind = SemanticKind::Background;
            bank.semanticIndex = static_cast<int>(i);
            ScenePrimitive& water = builder.add(z, PrimitiveKind::Polyline);
            water.points = smooth;
            water.style.role = StyleRole::RiverSurface;
            water.style.width = width;
            water.style.hasColor = feature.hasColor;
            water.style.color = feature.color;
            water.semanticKind = SemanticKind::Background;
            water.semanticIndex = static_cast<int>(i);
            if (!label.empty()) {
                const Vec2 middle = smooth[smooth.size() / 2];
                ScenePrimitive& name = builder.add(z, PrimitiveKind::Text);
                name.text = label;
                name.font = feature.labelFont;
                name.textPosition = middle;
                name.screenSpace = true;
                name.style.role = StyleRole::Label;
                name.style.hasColor = true;
                name.style.color = 0x2c6e8f;
                name.semanticKind = SemanticKind::Background;
                name.semanticIndex = static_cast<int>(i);
            }
        // [L4] 海岸线平滑后画单层折线；宽度可配置，未设置用 0.6。
        } else if (feature.kind == BackgroundKind::Coast) {
            ScenePrimitive& coast = builder.add(z, PrimitiveKind::Polyline);
            coast.points = smoothPoints(points);
            coast.style.role = StyleRole::Coast;
            coast.style.width = feature.width > 0.0 ? feature.width : 0.6;
            coast.semanticKind = SemanticKind::Background;
            coast.semanticIndex = static_cast<int>(i);
        // [L4] 兜底分支：未在上面处理、且不是“本该闭合却未闭合”的区域类要素，
        //      统一画成虚线边界（Mountain 单独用 Mountain 角色）。
        } else if (feature.kind != BackgroundKind::Region &&
                   feature.kind != BackgroundKind::Park &&
                   feature.kind != BackgroundKind::Hospital &&
                   feature.kind != BackgroundKind::Water) {
            ScenePrimitive& line = builder.add(z, PrimitiveKind::Polyline);
            line.points = points;
            line.style.role = feature.kind == BackgroundKind::Mountain
                                  ? StyleRole::Mountain
                                  : StyleRole::Boundary;
            line.style.width = 1.1;
            line.style.dashed = true;
            line.semanticKind = SemanticKind::Background;
            line.semanticIndex = static_cast<int>(i);
        }
        // [L4] 非 River 且有字体配置时，在线路中段两个相邻点之间放名称文字；
        //      River 的标签已在上面单独处理，避免重复。
        if (feature.kind != BackgroundKind::River && !feature.labelFont.empty()) {
            // [L4] (size-1)/2 与 size/2 取中间两个相邻点，二者小数组时可能相同，
            //      取平均后仍是合法锚点。
            const Vec2 a = points[(points.size() - 1) / 2];
            const Vec2 b = points[points.size() / 2];
            ScenePrimitive& name = builder.add(z, PrimitiveKind::Text);
            name.text = label;
            name.font = feature.labelFont;
            name.textPosition = Vec2{(a.x + b.x) / 2, (a.y + b.y) / 2};
            name.screenSpace = true;
            name.style.role = StyleRole::Label;
            name.semanticKind = SemanticKind::Background;
            name.semanticIndex = static_cast<int>(i);
        }
    }
    // [L5] 本函数小结：按“排序后的背景顺序”逐要素生成图元，所有图元都带
    // SemanticKind::Background + 背景数组下标，点击可反查；所有点都并入包围盒。
}

// [L3] addNetwork：把地图边、线路、站点加入场景。
// 参数：builder 工作台；network 线网；selection 选中项；drag 拖拽状态。
// 副作用：追加图元、扩展包围盒。
// 步骤：
//   1. 先把所有站点位置转成画布坐标缓存到 stationPoints；
//   2. 若正在拖拽某站，用 drag.canvasPosition 覆盖其缓存位置（预览跟随鼠标）；
//   3. 每条 Map 边画一条 MapEdge 折线；
//   4. 每条线路用 Catmull-Rom 平滑，选中线路额外加光晕；
//   5. 每个站点画圆点 + 名称文字。
// 复杂度：O(边数 + 线路数 × 站数 + 站数)。
void addNetwork(Builder& builder, const Network& network, const SceneSelection& selection,
                const SceneDrag& drag) {
    const Map& map = network.map();
    // [L4] 预计算站点画布位置缓存：边和线路都引用同一份坐标，
    //      拖拽时只改缓存，所有引用它的图元自动跟随。
    DynamicArray<Vec2> stationPoints;
    stationPoints.resize(static_cast<std::size_t>(map.stationCount()));
    for (Index i = 0; i < map.stationCount(); ++i) {
        stationPoints[static_cast<std::size_t>(i)] = toCanvas(map.station(i).position);
    }
    // [L4] 拖拽覆盖：索引合法时用鼠标位置替换该站的缓存坐标（仍是画布坐标）。
    if (drag.station >= 0 && drag.station < map.stationCount()) {
        stationPoints[static_cast<std::size_t>(drag.station)] = drag.canvasPosition;
    }

    // [L4] 每条边是一段两点折线；semanticIndex 指向 Map::edges 下标，便于选边。
    for (std::size_t i = 0; i < map.edges().size(); ++i) {
        const EdgeRecord& edge = map.edges()[i];
        ScenePrimitive& primitive = builder.add(kEdgeLayer, PrimitiveKind::Polyline);
        primitive.points.push_back(stationPoints[static_cast<std::size_t>(edge.from)]);
        primitive.points.push_back(stationPoints[static_cast<std::size_t>(edge.to)]);
        primitive.style.role = StyleRole::MapEdge;
        primitive.style.width = 2.0;
        primitive.semanticKind = SemanticKind::Edge;
        primitive.semanticIndex = static_cast<int>(i);
        builder.extendBounds(primitive.points[0]);
        builder.extendBounds(primitive.points[1]);
    }

    for (std::size_t lineIndex = 0; lineIndex < network.lines().size(); ++lineIndex) {
        const Line& line = network.lines()[lineIndex];
        if (line.stationCount() < 2) {
            continue;
        }
        // [L4] 收集线路停靠站的画布位置作为样条控制点，再平滑成曲线；
        //      24 表示每段插值 24 个采样点，0.5 是张力。
        DynamicArray<Vec2> keys;
        for (std::size_t i = 0; i < line.stations().size(); ++i) {
            keys.push_back(stationPoints[static_cast<std::size_t>(line.stations()[i])]);
        }
        const DynamicArray<Vec2> samples = catmullRomSpline(keys, 24, 0.5);
        // [L4] lineIndex 是 std::size_t，selection.line 是 int，显式转换后比较。
        const bool selected = static_cast<int>(lineIndex) == selection.line;
        // [L4] 选中线路先画一层更宽、半透明的光晕，再画主线路覆盖其上。
        if (selected) {
            ScenePrimitive& halo = builder.add(kLineLayer, PrimitiveKind::Polyline);
            halo.points = samples;
            halo.style.role = StyleRole::SelectedLineHalo;
            halo.style.width = 13.0;
            halo.style.opacity = 0.35;
            halo.style.hasColor = true;
            halo.style.color = line.color();
        }
        ScenePrimitive& primitive = builder.add(kLineLayer, PrimitiveKind::Polyline);
        primitive.points = samples;
        primitive.style.role = StyleRole::Line;
        primitive.style.width = selected ? 6.5 : 5.0;
        primitive.style.hasColor = true;
        primitive.style.color = line.color();
        primitive.semanticKind = SemanticKind::Line;
        primitive.semanticIndex = static_cast<int>(lineIndex);
    }

    // [L4] 站点是 screenSpace 圆点：半径按屏幕像素，不随地图缩放变小；
    //      选中站用 SelectedStation 角色，其余用 Station。
    for (Index i = 0; i < map.stationCount(); ++i) {
        const Vec2 position = stationPoints[static_cast<std::size_t>(i)];
        const bool selected = i == selection.station;
        ScenePrimitive& circle = builder.add(kStationLayer, PrimitiveKind::Circle);
        circle.center = position;
        circle.radius = 7.0;
        circle.screenSpace = true;
        circle.style.role = selected ? StyleRole::SelectedStation : StyleRole::Station;
        circle.semanticKind = SemanticKind::Station;
        circle.semanticIndex = i;
        builder.extendBounds(position);

        ScenePrimitive& label = builder.add(kStationLayer, PrimitiveKind::Text);
        label.text = map.station(i).name;
        label.textPosition = position;
        label.font = map.station(i).labelFont;
        label.screenSpace = true;
        label.style.role = StyleRole::Label;
        label.style.hasColor = true;
        label.style.color = 0x111827;
        label.semanticKind = SemanticKind::Station;
        label.semanticIndex = i;
    }
    // [L5] 本函数小结：站点坐标只算一次，边/线路/站点共享；线路用样条美化，
    // 选中项通过额外光晕或不同角色突出；所有图元都带语义索引供命中检测使用。
}

// [L3] addPreview：把编辑中的临时预览（连线、线路延伸）加入覆盖层。
// 参数：builder 工作台；network 线网；preview 预览状态。
// 副作用：向 kOverlayLayer 追加虚线图元。
// 分支：
//   - pendingStation >= 0：从该站到鼠标位置画一条虚线；
//   - activeLine >= 0 且合法：把该线路当前站序 + 鼠标位置作为控制点，平滑后画虚线。
// [L4] 预览层 z=5 高于站点，保证编辑辅助线始终可见。
void addPreview(Builder& builder, const Network& network, const ScenePreview& preview) {
    // [L4] 没有预览就直接返回，避免无谓分配。
    if (!preview.has) {
        return;
    }
    const Map& map = network.map();
    // [L4] lambda 按引用捕获 map（[&map]），按值接收 station；
    //      返回该站的画布坐标，供下面调用。
    auto stationPoint = [&map](int station) {
        return toCanvas(map.station(station).position);
    };
    if (preview.pendingStation >= 0) {
        ScenePrimitive& line = builder.add(kOverlayLayer, PrimitiveKind::Polyline);
        line.points.push_back(stationPoint(preview.pendingStation));
        line.points.push_back(preview.position);
        line.style.role = StyleRole::Preview;
        line.style.width = 2.0;
        line.style.dashed = true;
        line.style.hasColor = true;
        line.style.color = 0x2563eb;
    }
    if (preview.activeLine >= 0 &&
        preview.activeLine < static_cast<int>(network.lines().size())) {
        const Line& line = network.lines()[static_cast<std::size_t>(preview.activeLine)];
        if (line.stationCount() >= 2) {
            DynamicArray<Vec2> keys;
            for (std::size_t i = 0; i < line.stations().size(); ++i) {
                keys.push_back(stationPoint(line.stations()[i]));
            }
            keys.push_back(preview.position);
            ScenePrimitive& path = builder.add(kOverlayLayer, PrimitiveKind::Polyline);
            path.points = catmullRomSpline(keys, 24, 0.5);
            path.style.role = StyleRole::Preview;
            path.style.width = 4.0;
            path.style.dashed = true;
            path.style.opacity = 0.7;
            path.style.hasColor = true;
            path.style.color = line.color();
        }
    }
    // [L5] 本函数小结：预览只画辅助虚线，不改动真实线路/站点图元；
    // 它把“用户正在做什么”以最上层覆盖物的形式提示出来。
}

}  // namespace

// [L3] buildScene：场景构建的总入口。
// 参数：network 只读线网；selection 选中项；preview 预览；drag 拖拽。
// 返回：完整的 SceneSnapshot（图层已按 z 排好，背景在固定层之下）。
// 副作用：无（只创建的局部 Builder 和快照）。
// 顺序：背景 -> 网络（边/线路/站点）-> 预览；最后兜底包围盒。
SceneSnapshot buildScene(const Network& network, const SceneSelection& selection,
                         const ScenePreview& preview, const SceneDrag& drag) {
    Builder builder;
    // [L4] version 固定为 1：前端/序列化协议版本；未来场景结构变更时递增。
    builder.snapshot.version = 1;
    // [L4] 三段构建共享同一个 Builder：图层在第一次访问时惰性创建，
    //      最终 snapshot.layers 的顺序由首次创建顺序决定。
    addBackground(builder, network);
    addNetwork(builder, network, selection, drag);
    addPreview(builder, network, preview);
    // [L4] 空场景（没有任何点）也要给前端一个合法包围盒，避免除零/NaN；
    //      默认取 [0,100]×[0,100] 的画布范围。
    if (!builder.snapshot.hasBounds) {
        builder.snapshot.min = Vec2{0.0, 0.0};
        builder.snapshot.max = Vec2{100.0, 100.0};
        builder.snapshot.hasBounds = true;
    }
    // [L4] static_cast<SceneSnapshot&&> 把左值转成右值引用，触发移动构造：
    //      图层/图元数组整体搬走，不再深拷贝；builder 随后析构，不会重复释放。
    return static_cast<SceneSnapshot&&>(builder.snapshot);
    // [L5] 本函数小结：它是“业务数据 -> 可渲染快照”的唯一入口；
    // 输出不含任何平台类型，渲染后端只需按 z 顺序消费图元。
}

}  // namespace scene
}  // namespace uc
