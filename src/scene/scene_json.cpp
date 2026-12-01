#include "scene/scene_json.h"

#include <cstdio>
#include <sstream>

namespace uc {
namespace scene {
namespace {

const char* primitiveKindName(PrimitiveKind kind) {
    switch (kind) {
        case PrimitiveKind::Polygon: return "polygon";
        case PrimitiveKind::Polyline: return "polyline";
        case PrimitiveKind::Circle: return "circle";
        case PrimitiveKind::Text: return "text";
    }
    return "polyline";
}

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

std::string escapeJson(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buffer[8];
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

std::string colorHex(std::uint32_t rgb) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xffffffu);
    return buffer;
}

void writeNumber(std::ostringstream& out, double value) {
    out << value;
}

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

std::string sceneToJson(const SceneSnapshot& snapshot) {
    std::ostringstream out;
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
        out << "\"min\":[0,0],\"max\":[0,0]";
    }
    out << "},\"layers\":[";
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
            out << "{\"id\":" << primitive.id
                << ",\"kind\":\"" << primitiveKindName(primitive.kind) << "\"";
            if (!primitive.points.empty()) {
                out << ",\"points\":";
                writePoints(out, primitive.points);
            }
            if (primitive.kind == PrimitiveKind::Circle) {
                out << ",\"center\":[";
                writeNumber(out, primitive.center.x);
                out << ',';
                writeNumber(out, primitive.center.y);
                out << "],\"radius\":";
                writeNumber(out, primitive.radius);
            }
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
            if (primitive.screenSpace) {
                out << ",\"screenSpace\":true";
            }
            out << ",\"style\":{\"role\":\"" << styleRoleName(primitive.style.role)
                << "\",\"width\":";
            writeNumber(out, primitive.style.width);
            if (primitive.style.dashed) {
                out << ",\"dashed\":true";
            }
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
    return out.str();
}

}  // namespace scene
}  // namespace uc
