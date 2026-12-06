// ============================================================================
// [L1] 文件：core/background.h
// 模块：core · 业务数据模型
// 职责：定义背景地图要素（区域、水系、道路、铁路、公园、地点等）及其类型枚举。
// 关系：Map 持有 BackgroundFeature 数组；scene 把它们转成场景图元；
//       v5 负责 JSON 读写；edit 负责新增/修改/删除。
// 关键概念：
//   - kind 是业务类型，preset 是更细的预设标识（可为空）；
//   - closed 区分面状要素（多边形）与线状要素（折线）；
//   - width 是线宽（地图单位），widths 支持“变宽折线”的逐点宽度；
//   - layer 控制绘制层级，level 表示高程（同高程线状要素才打断）；
//   - color 用 0xRRGGBB 保存，hasColor 表示是否用户显式设置。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstdint> 提供 std::uint32_t（颜色）。
#include <cstdint>
// [L4] <string> 提供 std::string（id/name/preset）。
#include <string>

// [L4] LabelFont：背景注记的字体设置。
#include "core/label_font.h"
// [L4] Vec2：背景要素的顶点坐标。
#include "core/types.h"
// [L4] DynamicArray：顶点数组与逐点宽度数组。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] BackgroundKind：背景要素的业务类型。
// [L4] enum class 是“作用域枚举”：使用时必须写 BackgroundKind::Road，
//      不会和全局的 Road 等名字冲突；底层仍是整数。
// ---------------------------------------------------------------------------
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

// ---------------------------------------------------------------------------
// [L2] BackgroundFeature：一个背景要素。
// 成员说明：
//   id/name       稳定标识与展示名；
//   preset        预设标识（road/main-road/river/lake...），空时按 kind 推断；
//   kind          业务类型；
//   closed        true 表示面状（多边形），false 表示线状（折线）；
//   width         线状要素的地图单位宽度；面状要素忽略；
//   widths        变宽折线的逐点宽度；为空时退回 width；
//   layer/level   绘制层级与高程；
//   visible/locked 可见性与锁定状态；
//   hasColor/color 是否显式设置颜色 + 0xRRGGBB；
//   points        顶点坐标（地图坐标系，y 向上）；
//   labelFont     注记字体。
// 所有权：points/widths 是 DynamicArray，随要素一起拷贝；要素归 Map 所有。
// 不变量：closed 为 true 时 points 至少 3 个点；widths 非空时长度应与 points 对应。
// ---------------------------------------------------------------------------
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
    // [L4] std::uint32_t 固定 32 位无符号；0xRRGGBB 不会受平台 int 宽度影响。
    std::uint32_t color = 0;  // 0xRRGGBB
    DynamicArray<Vec2> points;
    LabelFont labelFont;
};

// ---------------------------------------------------------------------------
// [L3] backgroundKindName：把枚举转成 JSON/日志用的字符串。
// 返回：静态字符串字面量，调用方不需要释放。
// [L4] inline 让函数可以放在头文件里而不重复定义。
// [L4] switch 覆盖所有枚举值；函数末尾的 return 是防御性兜底。
// ---------------------------------------------------------------------------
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

// ---------------------------------------------------------------------------
// [L3] parseBackgroundKind：把字符串解析成 BackgroundKind。
// 参数：text 输入字符串；kind 是输出参数，解析成功时写入枚举值。
// 返回：识别成功返回 true；未知字符串返回 false，且不修改 *kind。
// [L4] BackgroundKind* kind 是“输出参数”的常见写法：函数通过指针把结果带回。
//      调用方必须保证 kind 不是空指针；这里没有做 nullptr 检查。
// [L4] const std::string&：只读引用，避免复制字符串。
// ---------------------------------------------------------------------------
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
    // [L5] 本函数小结：字符串与枚举一一对应；未知值返回 false，
    // 调用方应保留原 kind 或使用默认值，避免把数据读“坏”。
    return false;
}

}  // namespace uc
