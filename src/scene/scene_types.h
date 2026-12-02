#pragma once

#include <cstdint>
#include <string>

#include "core/label_font.h"
#include "core/types.h"
#include "ds/dynamic_array.h"

namespace uc {
namespace scene {

// 平台无关的虚拟画布：只描述“画什么”，不包含任何 Qt/Web 类型。
// 坐标统一为画布坐标：x 向右，y 向下；构建器负责从地图坐标 (x, y) 转成 (x, -y)。
enum class PrimitiveKind {
    Polygon,
    Polyline,
    Circle,
    Text,
};

enum class StyleRole {
    Region,
    Park,
    Hospital,
    Water,
    RiverBank,
    RiverSurface,
    Coast,
    RoadOuter,
    RoadSurface,
    Boundary,
    Mountain,
    MapEdge,
    Line,
    SelectedLineHalo,
    Station,
    SelectedStation,
    Label,
    Preview,
    Rail,
    Place,
    SelectedBackground,
};

enum class SemanticKind {
    None,
    Background,
    Edge,
    Line,
    Station,
};

struct SceneStyle {
    StyleRole role = StyleRole::Boundary;
    double width = 1.0;
    bool dashed = false;
    double opacity = 1.0;
    bool hasColor = false;
    std::uint32_t color = 0;  // 0xRRGGBB
    bool bold = false;
};

struct ScenePrimitive {
    int id = 0;
    PrimitiveKind kind = PrimitiveKind::Polyline;
    DynamicArray<Vec2> points;
    Vec2 center;
    double radius = 0.0;
    std::string text;
    Vec2 textPosition;
    LabelFont font;
    bool screenSpace = false;  // 文字/站点：尺寸按屏幕像素，不随缩放变化
    SceneStyle style;
    SemanticKind semanticKind = SemanticKind::None;
    int semanticIndex = -1;
};

struct SceneLayer {
    int z = 0;
    DynamicArray<ScenePrimitive> primitives;
};

struct SceneSnapshot {
    DynamicArray<SceneLayer> layers;
    Vec2 min;
    Vec2 max;
    bool hasBounds = false;
    int version = 0;
};

struct SceneSelection {
    int station = -1;
    int line = -1;
    int background = -1;
};

struct ScenePreview {
    bool has = false;
    Vec2 position;
    int pendingStation = -1;
    int activeLine = -1;
};

struct SceneDrag {
    int station = -1;
    Vec2 canvasPosition;
};

}  // namespace scene
}  // namespace uc
