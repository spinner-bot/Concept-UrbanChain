#pragma once

#include <cstdint>
#include <string>

#include "core/label_font.h"
#include "core/types.h"
#include "ds/dynamic_array.h"

namespace uc {

enum class BackgroundKind {
    Region,
    Water,
    Park,
    Hospital,
    Road,
    Rail,
    River,
    Coast,
    Boundary,
    Mountain,
    Place,
};

struct BackgroundFeature {
    std::string id;
    std::string name;
    // 预设标识（road/main-road/river/lake/park/mall...）；空时按 kind 推断。
    std::string preset;
    BackgroundKind kind = BackgroundKind::Boundary;
    bool closed = false;
    // 线性要素（河流/道路）在数据坐标中的宽度；面状要素忽略。
    double width = 0.0;
    // 变宽折线的逐点宽度；为空时使用 width。
    DynamicArray<double> widths;
    // 渲染与编辑属性。
    int layer = 0;
    int level = 0;
    bool visible = true;
    bool locked = false;
    bool hasColor = false;
    std::uint32_t color = 0;  // 0xRRGGBB
    DynamicArray<Vec2> points;
    LabelFont labelFont;
};

inline const char* backgroundKindName(BackgroundKind kind) {
    switch (kind) {
        case BackgroundKind::Region:
            return "region";
        case BackgroundKind::Water:
            return "water";
        case BackgroundKind::Park:
            return "park";
        case BackgroundKind::Hospital:
            return "hospital";
        case BackgroundKind::Road:
            return "road";
        case BackgroundKind::Rail:
            return "rail";
        case BackgroundKind::River:
            return "river";
        case BackgroundKind::Coast:
            return "coast";
        case BackgroundKind::Boundary:
            return "boundary";
        case BackgroundKind::Mountain:
            return "mountain";
        case BackgroundKind::Place:
            return "place";
    }
    return "boundary";
}

inline bool parseBackgroundKind(const std::string& text, BackgroundKind* kind) {
    if (text == "region") {
        *kind = BackgroundKind::Region;
        return true;
    }
    if (text == "water") {
        *kind = BackgroundKind::Water;
        return true;
    }
    if (text == "park") {
        *kind = BackgroundKind::Park;
        return true;
    }
    if (text == "hospital") {
        *kind = BackgroundKind::Hospital;
        return true;
    }
    if (text == "road") {
        *kind = BackgroundKind::Road;
        return true;
    }
    if (text == "rail") {
        *kind = BackgroundKind::Rail;
        return true;
    }
    if (text == "river") {
        *kind = BackgroundKind::River;
        return true;
    }
    if (text == "coast") {
        *kind = BackgroundKind::Coast;
        return true;
    }
    if (text == "boundary") {
        *kind = BackgroundKind::Boundary;
        return true;
    }
    if (text == "mountain") {
        *kind = BackgroundKind::Mountain;
        return true;
    }
    if (text == "place") {
        *kind = BackgroundKind::Place;
        return true;
    }
    return false;
}

}  // namespace uc
