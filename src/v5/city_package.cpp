// ============================================================================
// [L1] 文件：v5/city_package.cpp
// 模块：v5 · 城市包目录格式
// 职责：实现目录版城市包导出：手写四段 JSON 并写到目标目录。
// 依赖：v5/city_package.h、core/background.h、v5/city_io.h，
//       标准库 <filesystem>/<fstream>/<sstream>。
// 关系：city_io.h 提供 networkToJson；本文件负责 manifest/map/stations
//       的文本拼装与落盘。cuc5 单文件包是另一条（加密）路径。
// 关键概念：
//   - 目录版明文、未压缩，便于调试；
//   - JSON 用 std::ostringstream 手写，转义由本文件的 escapeJson 负责；
//   - 文件没有原子写入保证（与 export_file 的 cuc5 路径不同）。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] 本文件实现 city_package.h 的接口。
#include "v5/city_package.h"

// [L4] <filesystem>：创建目录、拼路径、取目录名作为默认城市 id。
#include <filesystem>
// [L4] <fstream>：写文件（std::ofstream）。
#include <fstream>
// [L4] <sstream>：std::ostringstream 拼装 JSON 文本。
#include <sstream>

// [L4] core/background.h：BackgroundFeature（背景折线/多边形）的字段定义。
#include "core/background.h"
// [L4] v5/city_io.h：networkToJson 直接复用现有网络序列化。
#include "v5/city_io.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式子命名空间。
namespace v5 {
// [L4] 匿名命名空间：转义/文件名/拼装辅助函数仅本 .cpp 可见。
namespace {

// [L3] escapeJson：把文本转义成可放进 JSON 双引号字符串的形式。
// 处理：反斜杠、双引号、\n、\r、\t；其余字节原样输出。
// [L4] 注意：不处理其它控制字符（<0x20）与非法 UTF-8；项目数据默认不含这些。
std::string escapeJson(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\' || c == '"') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else {
            out += c;
        }
    }
    return out;
}

// [L3] geometryName：按背景要素是否闭合且点数>=3 判断几何类型。
// 返回："polygon" 或 "polyline"。
std::string geometryName(const BackgroundFeature& feature) {
    if (feature.closed && feature.points.size() >= 3) {
        return "polygon";
    }
    return "polyline";
}

// [L3] writeFile：把 content 写入 path。
// 参数：path 目标路径；content 文本；error 可选错误输出。
// 返回：成功 true，失败 false。
// [L4] std::ios::binary | std::ios::trunc：二进制模式并清空已有内容；
//      打开失败时通过 *error 报告路径。
// [L4] output << content 写完后不显式检查写入错误；失败通常由后续读取方发现。
bool writeFile(const std::filesystem::path& path, const std::string& content,
               std::string* error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error != nullptr) {
            *error = "cannot write " + path.u8string();
        }
        return false;
    }
    output << content;
    return true;
}

// [L3] buildMapFile：把 Map 的背景要素序列化成 cuc5m JSON 文本。
// 返回：完整 JSON 字符串。复杂度 O(要素数 + 总点数)。
// [L4] 用 std::ostringstream 逐个拼字段；数字直接 <<，沿用流的默认格式
//      （可能与高精度 JSON 序列化不同，这是目录版格式的既有行为）。
// [L4] first 标志保证元素之间逗号正确：只有非首个元素前加 ','。
// [L4] 跳过 points.size() < 2 的要素：几何上没有意义的折线/多边形。
// [L4] out << '[' << point.x << ',' << point.y << ']' 手写点坐标数组。
std::string buildMapFile(const Map& map) {
    std::ostringstream out;
    out << "{\"format\":\"cuc5m\",\"version\":1,\"elements\":[";
    bool first = true;
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        if (feature.points.size() < 2) {
            continue;
        }
        if (!first) {
            out << ',';
        }
        first = false;
        out << "{\"id\":\"bg-" << i << "\""
            << ",\"type\":\"" << backgroundKindName(feature.kind) << "\""
            << ",\"geometry\":\"" << geometryName(feature) << "\""
            << ",\"layer\":" << i
            << ",\"level\":0"
            << ",\"tags\":{\"name\":\"" << escapeJson(feature.id) << "\""
            << ",\"width\":" << feature.width << "}"
            << ",\"points\":[";
        for (std::size_t p = 0; p < feature.points.size(); ++p) {
            if (p > 0) {
                out << ',';
            }
            out << '[' << feature.points[p].x << ',' << feature.points[p].y << ']';
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

// [L3] buildStationsFile：把站点序列化成 cuc5s JSON 文本。
// 返回：完整 JSON 字符串。nearestX 采用 1 + stationCount/10 的经验值。
// [L4] station.position.x/y 以默认浮点格式输出；站点 id/name 走 escapeJson。
std::string buildStationsFile(const Map& map) {
    std::ostringstream out;
    const int nearestX = 1 + map.stationCount() / 10;
    out << "{\"format\":\"cuc5s\",\"version\":1,\"nearestX\":" << nearestX
        << ",\"stations\":[";
    for (Index i = 0; i < map.stationCount(); ++i) {
        const Station& station = map.station(i);
        if (i > 0) {
            out << ',';
        }
        out << "{\"id\":\"" << escapeJson(station.id) << "\""
            << ",\"name\":\"" << escapeJson(station.name) << "\""
            << ",\"x\":" << station.position.x
            << ",\"y\":" << station.position.y << '}';
    }
    out << "],\"supplementalEdges\":[]}";
    return out.str();
}

// [L3] buildManifest：生成 manifest.json 文本。
// 参数：map/network 提供计数；options 提供名称与来源；id 已解析好的城市 id。
// [L4] options.name.empty() ? id : options.name：名称为空时回退到 id。
// [L4] nearestX 与 stations 文件里的公式一致（1 + stationCount/10），
//      保持两处元信息一致。
std::string buildManifest(const Map& map, const Network& network,
                          const CityPackageOptions& options, const std::string& id) {
    std::ostringstream out;
    out << "{\"format\":\"cuc5\",\"version\":1"
        << ",\"id\":\"" << escapeJson(id) << "\""
        << ",\"name\":\"" << escapeJson(options.name.empty() ? id : options.name) << "\""
        << ",\"stationCount\":" << map.stationCount()
        << ",\"lineCount\":" << network.lines().size()
        << ",\"nearestX\":" << (1 + map.stationCount() / 10)
        << ",\"sourceMap\":\"" << escapeJson(options.sourceMap) << "\""
        << ",\"sourceLines\":\"" << escapeJson(options.sourceLines) << "\""
        << ",\"thumbnail\":\"\"}";
    return out.str();
}

// [L4] 匿名命名空间结束。
}  // namespace

// [L3] writeCityPackage：导出目录版城市包。
// 参数：见 city_package.h。返回：成功 true，失败 false。
// 流程：建目录 -> 解析城市 id -> 依次写 4 个文件（短路：任一失败即返回）。
// [L4] std::error_code ec 重载：create_directories 不抛异常，失败通过 ec 报告。
// [L4] options.id 为空时用 root.filename().u8string()（目录名）兜底。
// [L4] 四个 writeFile 用 || 串联短路求值：前一个失败就不会继续写后面。
// [L5] 小结：本函数产出一个明文目录包；不加密、不做原子替换。
bool writeCityPackage(const std::string& directory, const Map& map, const Network& network,
                      const CityPackageOptions& options, std::string* error) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(directory), ec);
    if (ec) {
        if (error != nullptr) {
            *error = "cannot create city directory: " + ec.message();
        }
        return false;
    }
    const std::filesystem::path root = std::filesystem::u8path(directory);
    const std::string id = options.id.empty() ? root.filename().u8string() : options.id;

    if (!writeFile(root / "map.cuc5m", buildMapFile(map), error) ||
        !writeFile(root / "stations.cuc5s", buildStationsFile(map), error) ||
        !writeFile(root / "network.cuc5n", networkToJson(network), error) ||
        !writeFile(root / "manifest.json", buildManifest(map, network, options, id),
                   error)) {
        return false;
    }
    return true;
}

}  // namespace v5
}  // namespace uc
