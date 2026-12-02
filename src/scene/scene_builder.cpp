#include "scene/scene_builder.h"

#include <algorithm>
#include <cmath>

#include "core/background.h"
#include "core/spline.h"

namespace uc {
namespace scene {
namespace {

constexpr int kEdgeLayer = 2;
constexpr int kLineLayer = 3;
constexpr int kStationLayer = 4;
constexpr int kOverlayLayer = 5;

struct Builder {
    SceneSnapshot snapshot;
    int nextId = 0;

    SceneLayer& layer(int z) {
        for (std::size_t i = 0; i < snapshot.layers.size(); ++i) {
            if (snapshot.layers[i].z == z) {
                return snapshot.layers[i];
            }
        }
        snapshot.layers.push_back(SceneLayer{});
        SceneLayer& created = snapshot.layers[snapshot.layers.size() - 1];
        created.z = z;
        return created;
    }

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

    ScenePrimitive& add(int z, PrimitiveKind kind) {
        SceneLayer& target = layer(z);
        target.primitives.push_back(ScenePrimitive{});
        ScenePrimitive& primitive = target.primitives[target.primitives.size() - 1];
        primitive.id = nextId++;
        primitive.kind = kind;
        return primitive;
    }
};

DynamicArray<Vec2> canvasPoints(const BackgroundFeature& feature) {
    DynamicArray<Vec2> points;
    for (std::size_t i = 0; i < feature.points.size(); ++i) {
        const Vec2 point = toCanvas(feature.points[i]);
        points.push_back(point);
    }
    return points;
}

DynamicArray<Vec2> smoothPoints(const DynamicArray<Vec2>& points) {
    if (points.size() < 3) {
        return points;
    }
    return catmullRomSpline(points, 16, 0.5);
}

int backgroundZ(const BackgroundFeature& feature) {
    const int level = std::max(-2, std::min(9, feature.level));
    const int layer = std::max(-200, std::min(200, feature.layer));
    return -10000 + level * 400 + layer;
}

// 背景按 level → layer → 原顺序 排序后绘制。
DynamicArray<std::size_t> sortedBackground(const Map& map) {
    DynamicArray<std::size_t> order;
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        order.push_back(i);
    }
    for (std::size_t i = 1; i < order.size(); ++i) {
        const std::size_t value = order[i];
        const BackgroundFeature& current = map.backgroundFeatures()[value];
        std::size_t j = i;
        while (j > 0) {
            const BackgroundFeature& previous = map.backgroundFeatures()[order[j - 1]];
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
}

void addBackground(Builder& builder, const Network& network) {
    const Map& map = network.map();
    const DynamicArray<std::size_t> order = sortedBackground(map);
    for (std::size_t o = 0; o < order.size(); ++o) {
        const std::size_t i = order[o];
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        if (!feature.visible) {
            continue;
        }
        const int z = backgroundZ(feature);
        if (feature.points.empty()) {
            continue;
        }
        const std::string label = feature.name.empty() ? feature.id : feature.name;
        const DynamicArray<Vec2> points = canvasPoints(feature);
        for (std::size_t p = 0; p < points.size(); ++p) {
            builder.extendBounds(points[p]);
        }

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
                Vec2 center;
                for (std::size_t p = 0; p < points.size(); ++p) {
                    center.x += points[p].x;
                    center.y += points[p].y;
                }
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
        } else if (feature.kind == BackgroundKind::Coast) {
            ScenePrimitive& coast = builder.add(z, PrimitiveKind::Polyline);
            coast.points = smoothPoints(points);
            coast.style.role = StyleRole::Coast;
            coast.style.width = feature.width > 0.0 ? feature.width : 0.6;
            coast.semanticKind = SemanticKind::Background;
            coast.semanticIndex = static_cast<int>(i);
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
        if (feature.kind != BackgroundKind::River && !feature.labelFont.empty()) {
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
}

void addNetwork(Builder& builder, const Network& network, const SceneSelection& selection,
                const SceneDrag& drag) {
    const Map& map = network.map();
    DynamicArray<Vec2> stationPoints;
    stationPoints.resize(static_cast<std::size_t>(map.stationCount()));
    for (Index i = 0; i < map.stationCount(); ++i) {
        stationPoints[static_cast<std::size_t>(i)] = toCanvas(map.station(i).position);
    }
    if (drag.station >= 0 && drag.station < map.stationCount()) {
        stationPoints[static_cast<std::size_t>(drag.station)] = drag.canvasPosition;
    }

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
        DynamicArray<Vec2> keys;
        for (std::size_t i = 0; i < line.stations().size(); ++i) {
            keys.push_back(stationPoints[static_cast<std::size_t>(line.stations()[i])]);
        }
        const DynamicArray<Vec2> samples = catmullRomSpline(keys, 24, 0.5);
        const bool selected = static_cast<int>(lineIndex) == selection.line;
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
}

void addPreview(Builder& builder, const Network& network, const ScenePreview& preview) {
    if (!preview.has) {
        return;
    }
    const Map& map = network.map();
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
}

}  // namespace

SceneSnapshot buildScene(const Network& network, const SceneSelection& selection,
                         const ScenePreview& preview, const SceneDrag& drag) {
    Builder builder;
    builder.snapshot.version = 1;
    addBackground(builder, network);
    addNetwork(builder, network, selection, drag);
    addPreview(builder, network, preview);
    if (!builder.snapshot.hasBounds) {
        builder.snapshot.min = Vec2{0.0, 0.0};
        builder.snapshot.max = Vec2{100.0, 100.0};
        builder.snapshot.hasBounds = true;
    }
    return static_cast<SceneSnapshot&&>(builder.snapshot);
}

}  // namespace scene
}  // namespace uc
