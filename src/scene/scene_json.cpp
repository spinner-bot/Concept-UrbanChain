// ============================================================================
// [L1] 文件：scene/scene_json.cpp
// 模块：scene · 平台无关渲染场景
// 职责：把 SceneSnapshot 手写序列化为 v5 前端协议 JSON：
//       - 枚举值映射为前端约定的字符串；
//       - 字符串按 JSON 规则转义；
//       - 颜色 0xRRGGBB 转 "#rrggbb"；
//       - 坐标/宽高按字段拼接。
// 依赖：<cstdio>（std::snprintf）、<sstream>（std::ostringstream）、
//       scene/scene_types.h。不依赖任何 JSON 库。
// 关键概念：
//   - 紧凑输出：字段之间只用 ',' 和 ':'，不输出空格；
//   - 可选字段：points/center/text/font/style 细节/semantic 按需出现；
//   - 颜色取低 24 位并格式化为 6 位十六进制。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] sceneToJson 的声明与 SceneSnapshot 类型。
#include "scene/scene_json.h"

// [L4] <cstdio> 提供 std::snprintf：转义控制字符和格式化颜色。
#include <cstdio>
// [L4] <sstream> 提供 std::ostringstream：逐步拼接 JSON 文本。
#include <sstream>

// [L4] namespace uc + scene：与头文件一致。
namespace uc {
namespace scene {
// [L4] 匿名 namespace：序列化辅助函数不对外暴露。
namespace {

// [L3] primitiveKindName：把图元形状枚举映射成前端协议字符串。
// 参数：kind 图元形状。返回：约定的字符串；未知值兜底 "polyline"。
// [L4] switch 覆盖所有枚举值后，函数末尾仍保留 return：防止编译器警告
//      “并非所有路径都有返回值”，也防御非法枚举值。
const char* primitiveKindName(PrimitiveKind kind) {
    switch (kind) {
        case PrimitiveKind::Polygon: return "polygon";
        case PrimitiveKind::Polyline: return "polyline";
        case PrimitiveKind::Circle: return "circle";
        case PrimitiveKind::Text: return "text";
    }
    return "polyline";
}

// [L3] styleRoleName：把样式角色枚举映射成前端协议字符串。
// 参数：role 样式角色。返回：约定的驼峰式字符串（如 "riverSurface"）。
// 说明：字符串是前后端协议的一部分，改名会破坏兼容性，需同步前端。
const char* styleRoleName(StyleRole role) {
    switch (role) {
        case StyleRole::Region: return "region";
        case StyleRole::Park: return "park";
        case StyleRole::Hospital: return "hospital";
        case StyleRole::Water: return "water";
        case StyleRole::RiverBank: return "riverBank";
        case StyleRole::RiverSurface: return "riverSurface";
        case StyleRole::Coast: return "coast";
        case StyleRole::RoadOuter: return "roadOuter";
        case StyleRole::RoadSurface: return "roadSurface";
        case StyleRole::Boundary: return "boundary";
        case StyleRole::Mountain: return "mountain";
        case StyleRole::MapEdge: return "mapEdge";
        case StyleRole::Line: return "line";
        case StyleRole::SelectedLineHalo: return "selectedLineHalo";
        case StyleRole::Station: return "station";
        case StyleRole::SelectedStation: return "selectedStation";
        case StyleRole::Label: return "label";
        case StyleRole::Preview: return "preview";
        case StyleRole::Rail: return "rail";
        case StyleRole::Place: return "place";
        case StyleRole::SelectedBackground: return "selectedBackground";
    }
    return "boundary";
}

// [L3] semanticKindName：把业务语义枚举映射成前端协议字符串。
// 参数：kind 语义类型。返回：约定的字符串；未知值兜底 "none"。
const char* semanticKindName(SemanticKind kind) {
    switch (kind) {
        case SemanticKind::None: return "none";
        case SemanticKind::Background: return "background";
        case SemanticKind::Edge: return "edge";
        case SemanticKind::Line: return "line";
        case SemanticKind::Station: return "station";
    }
    return "none";
}

// [L3] escapeJson：把任意文本转义成可安全放进 JSON 字符串的形式。
// 参数：text 原始文本。返回：转义后的文本（不含两侧引号）。
// 规则：\" \\ \n \r \t 用短转义；其他 <0x20 的控制字符写成 \u00xx。
// 复杂度：O(文本长度)。
std::string escapeJson(const std::string& text) {
    std::string out;
    // [L4] reserve 预分配容量，减少反复扩容；+8 是给常见转义留余量。
    out.reserve(text.size() + 8);
    // [L4] 范围 for：逐个字符读取，char c 是副本（字符很小，无需引用）。
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                // [L4] 关键：char 可能是有符号的，直接和 0x20 比较会把非 ASCII 字节
                //      当成负数；先 static_cast<unsigned char> 再比较。
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buffer[8];
                    // [L4] snprintf 最多写 sizeof(buffer) 字节（含结尾 '\0'），
                    //      "\\u%04x" 生成 6 个字符 + 结尾，8 字节足够。
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                                  static_cast<unsigned char>(c));
                    out += buffer;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

// [L3] colorHex：把 0xRRGGBB 颜色转成 "#rrggbb" 字符串。
// 参数：rgb 32 位颜色值（高字节可能含 alpha，被忽略）。
// 返回：小写十六进制颜色字符串。
// [L4] 位运算：rgb & 0xffffffu 只保留低 24 位（去掉可能的 alpha），
//      "%06x" 保证不足 6 位时左侧补 0。
std::string colorHex(std::uint32_t rgb) {
    char buffer[8];
    // [L4] 8 字节足够容纳 '#'+6 位十六进制+结尾 '\0'。
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xffffffu);
    return buffer;
}

// [L3] writeNumber：把 double 写入输出流。
// 参数：out 输出流；value 数值。
// 说明：单独成函数便于以后统一控制浮点格式（如固定小数位）。
// [L4] 参数 std::ostringstream& 是引用：流不可拷贝，必须按引用传递。
void writeNumber(std::ostringstream& out, double value) {
    out << value;
}

// [L3] writePoints：把点序列写成 JSON 的扁平坐标数组 "[x0,y0,x1,y1,...]"。
// 参数：out 输出流；points 画布坐标数组。
// 格式：每个点输出两个数字，点之间用 ','，整体用 [] 包围。
// [L4] 用 i > 0 判断是否要写逗号，避免末尾多一个逗号（非法 JSON）。
void writePoints(std::ostringstream& out, const DynamicArray<Vec2>& points) {
    out << '[';
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (i > 0) {
            out << ',';
        }
        writeNumber(out, points[i].x);
        out << ',';
        writeNumber(out, points[i].y);
    }
    out << ']';
}

}  // namespace

// [L3] sceneToJson：把快照序列化为紧凑 JSON。
// 参数：snapshot 只读快照。
// 返回：{"version":..,"bounds":{..},"layers":[{"z":..,"primitives":[..]}]}
// 输出策略：
//   - 必选字段：version、bounds、layers、每个图元的 id/kind/style 基础项；
//   - 可选字段按需输出：points、center/radius、text/textPosition/font、
//     screenSpace、style 的 dashed/opacity/color/bold、semantic；
//   - 布尔值只在 true 时输出；opacity 接近 1 时省略，减小体积。
// 复杂度：O(图元数 + 总点数)。调用方：Web 前端协议输出。
std::string sceneToJson(const SceneSnapshot& snapshot) {
    std::ostringstream out;
    // [L4] JSON 的 {},[] 都是手写字符串字面量；\" 在 C++ 字符串里表示 "。
    out << "{\"version\":" << snapshot.version << ",\"bounds\":{";
    if (snapshot.hasBounds) {
        out << "\"min\":[";
        writeNumber(out, snapshot.min.x);
        out << ',';
        writeNumber(out, snapshot.min.y);
        out << "],\"max\":[";
        writeNumber(out, snapshot.max.x);
        out << ',';
        writeNumber(out, snapshot.max.y);
        out << ']';
    } else {
        // [L4] 没有有效包围盒时给前端一个合法的零矩形，避免字段缺失导致解析失败。
        out << "\"min\":[0,0],\"max\":[0,0]";
    }
    out << "},\"layers\":[";
    // [L4] 逐层输出；l > 0 才写逗号，保证数组元素之间正好一个分隔符。
    for (std::size_t l = 0; l < snapshot.layers.size(); ++l) {
        if (l > 0) {
            out << ',';
        }
        const SceneLayer& layer = snapshot.layers[l];
        out << "{\"z\":" << layer.z << ",\"primitives\":[";
        for (std::size_t i = 0; i < layer.primitives.size(); ++i) {
            if (i > 0) {
                out << ',';
            }
            const ScenePrimitive& primitive = layer.primitives[i];
            // [L4] 每个图元以 id 和 kind 开头；kind 通过映射函数变成前端字符串。
            out << "{\"id\":" << primitive.id
                << ",\"kind\":\"" << primitiveKindName(primitive.kind) << "\"";
            // [L4] points 只在非空时输出；Polyline/Polygon 依赖它。
            if (!primitive.points.empty()) {
                out << ",\"points\":";
                writePoints(out, primitive.points);
            }
            // [L4] Circle 额外输出 center/radius；其他类型不写这两个字段。
            if (primitive.kind == PrimitiveKind::Circle) {
                out << ",\"center\":[";
                writeNumber(out, primitive.center.x);
                out << ',';
                writeNumber(out, primitive.center.y);
                out << "],\"radius\":";
                writeNumber(out, primitive.radius);
            }
            // [L4] Text 额外输出 text/textPosition/font；font 为空则省略整个对象。
            if (primitive.kind == PrimitiveKind::Text) {
                out << ",\"text\":\"" << escapeJson(primitive.text) << "\""
                    << ",\"textPosition\":[";
                writeNumber(out, primitive.textPosition.x);
                out << ',';
                writeNumber(out, primitive.textPosition.y);
                out << ']';
                if (!primitive.font.empty()) {
                    out << ",\"font\":{\"family\":\"" << escapeJson(primitive.font.family)
                        << "\",\"sizePx\":" << primitive.font.sizePx
                        << ",\"weight\":" << primitive.font.weight << '}';
                }
            }
            // [L4] screenSpace 只在 true 时输出，前端缺省按 false 处理。
            if (primitive.screenSpace) {
                out << ",\"screenSpace\":true";
            }
            // [L4] style 对象：role/width 必选，其余按条件追加。
            out << ",\"style\":{\"role\":\"" << styleRoleName(primitive.style.role)
                << "\",\"width\":";
            writeNumber(out, primitive.style.width);
            if (primitive.style.dashed) {
                out << ",\"dashed\":true";
            }
            // [L4] 0.999 作为“接近不透明”的阈值；等于 1 时省略 opacity，节省体积。
            if (primitive.style.opacity < 0.999) {
                out << ",\"opacity\":";
                writeNumber(out, primitive.style.opacity);
            }
            if (primitive.style.hasColor) {
                out << ",\"color\":\"" << colorHex(primitive.style.color) << "\"";
            }
            if (primitive.style.bold) {
                out << ",\"bold\":true";
            }
            out << '}';
            // [L4] semantic 只在有业务对象时输出；None 表示纯装饰，不参与命中。
            if (primitive.semanticKind != SemanticKind::None) {
                out << ",\"semantic\":{\"kind\":\""
                    << semanticKindName(primitive.semanticKind)
                    << "\",\"index\":" << primitive.semanticIndex << '}';
            }
            out << '}';
        }
        out << "]}";
    }
    out << "]}";
    // [L4] str() 返回流内完整字符串的副本，函数结束流析构。
    return out.str();
    // [L5] 本函数小结：手写序列化保证输出严格符合 v5 协议、字段顺序稳定；
    // 所有可选字段都采用“有才输出”的策略，前端需按字段存在性解析。
}

}  // namespace scene
}  // namespace uc
