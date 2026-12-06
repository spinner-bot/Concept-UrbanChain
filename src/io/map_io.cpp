// ============================================================================
// [L1] 文件：io/map_io.cpp
// 模块：io · 文件读写
// 职责：实现地图文本格式的解析与写出：
//       - loadMap：逐行读取 CUC3M 1–3 / CUC4M 1，构建 Map；
//       - saveMap：按文件扩展名选择版本，写出站点、边、背景要素。
// 关系：被 Editor::load / Editor::save 调用；数据对象是 core/map.h 的 Map。
//       依赖 core/background.h（经 map.h 引入）提供背景要素类型。
// 关键概念：
//   - 解析先写入局部 Map loaded，全部成功后才移动赋值给调用方，保证原子性；
//   - CUC3M 1–3 的边权是“区间总成本”，CUC4M 1 是“单位距离成本”，
//     读入时统一换算成 Map 内部的单位成本；
//   - 文件按行处理，空行与 # 开头的行是注释；
//   - 行号从 1 开始计数，错误信息带行号便于定位。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 loadMap / saveMap 的声明都在这里。
#include "io/map_io.h"

// [L4] <cctype> 提供 std::tolower：saveMap 判断扩展名时把路径转小写。
#include <cctype>
// [L4] <filesystem> 提供 std::filesystem::u8path：按 UTF-8 构造文件路径，
//      兼容中文目录名（Windows 下尤其重要）。
#include <filesystem>
// [L4] <fstream> 提供 std::ifstream / std::ofstream：读写文件。
#include <fstream>
// [L4] <iomanip> 提供 std::setprecision：写出浮点数时保留足够精度。
#include <iomanip>
// [L4] <sstream> 提供 std::istringstream：把一行文本当作流逐个字段解析。
#include <sstream>
// [L4] <string> 提供 std::string / std::to_string。
#include <string>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 嵌套命名空间 io：文件读写实现。
namespace io {
// [L4] 匿名命名空间：下面的辅助函数只在当前 .cpp 内可见，
//      不会和 line_io.cpp 里同名的 trimLeft / setError / stripBom 冲突。
namespace {

// [L3] trimLeft：去掉字符串开头的空格、制表符和回车符。
// 参数：text 待处理文本（只读）。
// 返回：去掉前导空白后的子串；全空白时返回空串。
// 复杂度：O(字符数)。
// 调用方：loadMap 读取站点名称时使用。
// [L4] substr(begin) 从下标 begin 复制到末尾，返回一个新 std::string；
//      形参是 const std::string&，函数不会修改调用方的字符串。
// [L5] 小结：只裁左侧，不裁右侧；用于把“ID 之后剩下的整段”当作名称。
std::string trimLeft(const std::string& text) {
    std::size_t begin = 0;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r')) {
        ++begin;
    }
    return text.substr(begin);
}

// [L3] setError：统一的失败返回辅助函数。
// 参数：error 可空输出参数；lineNumber 出错行号（从 1 开始）；message 原因。
// 返回：固定返回 false，方便调用处直接 `return setError(...)`。
// 副作用：error 非空时写入 "line N: 原因"。
// [L4] error != nullptr 判断是“输出参数可空”的固定写法；
//      只有非空才解引用 *error 写入，避免空指针崩溃。
// [L5] 小结：把“记录错误 + 返回失败”合并成一行，减少重复代码。
bool setError(std::string* error, std::size_t lineNumber, const std::string& message) {
    if (error != nullptr) {
        *error = "line " + std::to_string(lineNumber) + ": " + message;
    }
    return false;
}

// [L3] stripBom：如果行首有 UTF-8 BOM，就去掉这三个字节。
// 参数：line 待处理的行（按引用修改）。
// 副作用：可能从 line 头部删除 3 个字节。
// 背景：Windows 记事本保存的 UTF-8 文件开头会带 BOM（EF BB BF），
//       不去掉的话第一个关键字会变成 "\xEF\xBB\xBFCUC3M"，导致识别失败。
// [L4] static_cast<unsigned char> 是关键：char 在部分平台上是有符号的，
//      0xEF 会被解释成负数，和 0xef 比较时可能不相等；转成无符号再比较。
// [L4] 0xef / 0xbb / 0xbf 是三个字节的十六进制常量，按位与字符值比较。
// [L5] 小结：只在第一行调用一次，避免误删正文中出现的相同字节。
void stripBom(std::string& line) {
    if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xef &&
        static_cast<unsigned char>(line[1]) == 0xbb &&
        static_cast<unsigned char>(line[2]) == 0xbf) {
        line.erase(0, 3);
    }
}

}  // namespace

// [L3] loadMap：读取地图文件并填充 map。
// 参数：path 文件路径；map 输出参数；error 可空错误输出。
// 返回：成功 true；失败 false 且 map 不变。
// 算法：逐行读取，先识别文件头（文件格式与版本），再按关键字
//       BACKGROUND / BG / STATION / EDGE / END 分派处理。
// 复杂度：O(文件行数 + 站点数 + 边数)。
// 调用方：Editor::load。
// [L4] std::filesystem::u8path 把 UTF-8 字符串转成平台路径；
//      std::ios::binary 禁止文本模式换行转换，保证 \r\n 由我们手动处理。
// [L4] 这里用局部 Map loaded 承接解析结果，最后才移动赋值给 map，
//      因此中途任何 return false 都不会破坏调用方原有的地图。
bool loadMap(const std::string& path, Map& map, std::string* error) {
    std::ifstream input(std::filesystem::u8path(path), std::ios::in | std::ios::binary);
    // [L4] ifstream 可隐式转 bool：打开失败时为 false。
    if (!input) {
        if (error != nullptr) {
            *error = "cannot open map file: " + path;
        }
        return false;
    }

    Map loaded;
    std::string line;
    std::size_t lineNumber = 0;
    bool headerSeen = false;
    bool finished = false;
    bool backgroundSeen = false;
    int version = 0;
    int layoutVersion = 0;
    bool unitCostFormat = false;
    int expectedBackground = 0;

    // [L4] std::getline 每次读一行（不含换行符）；binary 模式下 \r 会留在行尾。
    while (std::getline(input, line)) {
        ++lineNumber;
        if (lineNumber == 1) {
            stripBom(line);
        }
        // [L4] 去掉 Windows 换行残留的回车符，否则关键字/字段可能带 \r。
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        // [L4] 空行与 # 开头视为注释，直接跳过。
        if (line.empty() || line[0] == '#') {
            continue;
        }

        // [L4] 把这一行包成输入流，用 >> 逐个提取空白分隔的字段。
        std::istringstream stream(line);
        std::string keyword;
        stream >> keyword;

        // [L4] 文件第一行必须是版本头；headerSeen 用来区分“头”和“正文”。
        if (!headerSeen) {
            if (keyword == "CUC4M") {
                // CUC4M 1：边权是单位距离建设成本，背景与线宽布局同 CUC3M 3。
                // [L4] 版本必须严格等于 1；否则整份文件拒绝加载。
                if (!(stream >> version) || version != 1) {
                    return setError(error, lineNumber, "unsupported CUC4M version");
                }
                unitCostFormat = true;
                layoutVersion = 4;
            } else if (keyword == "CUC3M") {
                // CUC3M 1–3：边权是区间总成本，按旧语义读取。
                // [L4] 版本范围 1–3；layoutVersion 决定后续是否允许背景与线宽。
                if (!(stream >> version) || version < 1 || version > 3) {
                    return setError(error, lineNumber, "unsupported CUC3M version");
                }
                unitCostFormat = false;
                layoutVersion = version;
            } else {
                return setError(error, lineNumber, "expected CUC3M or CUC4M header");
            }
            headerSeen = true;
            continue;
        }

        if (keyword == "END") {
            finished = true;
            break;
        }

        if (keyword == "BACKGROUND") {
            // [L4] 背景声明只能出现一次，防止计数被覆盖。
            if (backgroundSeen) {
                return setError(error, lineNumber, "duplicate BACKGROUND line");
            }
            if (!(stream >> expectedBackground) || expectedBackground < 0) {
                return setError(error, lineNumber, "BACKGROUND expects a layer count");
            }
            // [L4] CUC3M 1 没有背景概念，只允许计数为 0。
            if (layoutVersion < 2 && expectedBackground != 0) {
                return setError(error, lineNumber, "background layers require CUC3M 2");
            }
            backgroundSeen = true;
            continue;
        }

        if (keyword == "BG") {
            if (layoutVersion < 2) {
                return setError(error, lineNumber, "background layers require CUC3M 2 or CUC4M 1");
            }
            // [L4] BG 必须出现在 BACKGROUND 之后，否则无法核对数量。
            if (!backgroundSeen) {
                return setError(error, lineNumber, "BG appears before BACKGROUND");
            }
            // [L4] backgroundFeatures().size() 是无符号，转 int 后与计数比较。
            if (static_cast<int>(loaded.backgroundFeatures().size()) >= expectedBackground) {
                return setError(error, lineNumber, "more BG lines than BACKGROUND count");
            }
            std::string kind;
            int closed = 0;
            BackgroundFeature feature;
            if (!(stream >> kind >> closed >> feature.id)) {
                return setError(error, lineNumber, "BG expects kind, closed flag and id");
            }
            if (!parseBackgroundKind(kind, &feature.kind)) {
                return setError(error, lineNumber, "unknown background kind: " + kind);
            }
            // [L4] closed 在文件里用 0/1 表示；!= 0 转成 bool。
            feature.closed = closed != 0;
            // [L4] 线宽字段只有布局版本 >= 3（或 CUC4M）才有。
            if (layoutVersion >= 3) {
                if (!(stream >> feature.width) || feature.width < 0.0) {
                    return setError(error, lineNumber,
                                    "BG expects a non-negative width after id");
                }
            }
            double x = 0.0;
            double y = 0.0;
            // [L4] 每次成对读取 x/y，直到流里没有整数/小数；点数由实际读到的决定。
            while (stream >> x >> y) {
                feature.points.push_back(Vec2{x, y});
            }
            if (feature.points.size() < 2) {
                return setError(error, lineNumber, "BG needs at least 2 points");
            }
            if (feature.closed && feature.points.size() < 3) {
                return setError(error, lineNumber, "closed BG needs at least 3 points");
            }
            // [L4] static_cast<BackgroundFeature&&>(feature) 把局部对象转成右值，
            //      让 Map 直接移动其数组内容而不是复制。
            loaded.addBackgroundFeature(static_cast<BackgroundFeature&&>(feature));
            continue;
        }

        if (keyword == "STATION") {
            std::string id;
            double x = 0.0;
            double y = 0.0;
            if (!(stream >> id >> x >> y)) {
                return setError(error, lineNumber, "STATION expects id, x, y");
            }
            // [L4] 坐标之后可能还有名称；getline 取走整行剩余部分再裁左侧空白。
            std::string name;
            std::getline(stream, name);
            name = trimLeft(name);
            // [L4] 名称为空时退回使用 id，保证界面总有可显示的文本。
            if (name.empty()) {
                name = id;
            }
            Station station;
            station.id = id;
            station.name = name;
            station.position = Vec2{x, y};
            // [L4] addStation 返回 false 说明 id 重复；地图要求 id 唯一。
            if (!loaded.addStation(station)) {
                return setError(error, lineNumber, "duplicate station id: " + id);
            }
            continue;
        }

        if (keyword == "EDGE") {
            std::string fromId;
            std::string toId;
            double value = 0.0;
            if (!(stream >> fromId >> toId >> value)) {
                return setError(error, lineNumber, "EDGE expects two station ids and a cost");
            }
            // [L4] 第四段长度是可选的：先给哨兵 -1，再用 >> 尝试读取。
            double length = -1.0;
            const bool hasLength = static_cast<bool>(stream >> length);
            // [L4] 文件存的是站点 id，Map 内部用下标；这里换算成 Index。
            const Index from = loaded.findStation(fromId);
            const Index to = loaded.findStation(toId);
            if (from == kInvalidIndex || to == kInvalidIndex) {
                return setError(error, lineNumber, "EDGE references an unknown station");
            }

            double unitCost = 0.0;
            if (unitCostFormat) {
                // CUC3M 4：第三个字段就是单位距离建设成本，length 缺省取几何距离。
                unitCost = value;
            } else {
                // CUC3M 1–3：第三个字段是区间总成本。转换为单位成本，
                // 同时保留旧的“省略长度时长度 = 成本”语义。
                if (!hasLength) {
                    length = value;
                    // [L4] 除以长度得到单位成本；长度接近 0 时退回 1.0，避免除零。
                    unitCost = length > 1e-9 ? value / length : 1.0;
                } else if (length > 1e-9) {
                    unitCost = value / length;
                } else {
                    // [L4] 长度为 0 或负数的旧数据：退化为把总成本当长度、单位成本 1。
                    length = value > 1e-9 ? value : 1.0;
                    unitCost = value > 1e-9 ? 1.0 : value;
                }
            }

            if (!loaded.addEdge(from, to, unitCost, length)) {
                return setError(error, lineNumber, "invalid or duplicate EDGE");
            }
            continue;
        }

        return setError(error, lineNumber, "unknown keyword: " + keyword);
    }

    // [L4] 下面这些是“文件整体完整性”检查：缺少头、缺少 END、背景数量不符。
    if (!headerSeen) {
        if (error != nullptr) {
            *error = "map file is empty or has no header";
        }
        return false;
    }
    if (!finished) {
        if (error != nullptr) {
            *error = "map file has no END marker";
        }
        return false;
    }
    if (backgroundSeen &&
        static_cast<int>(loaded.backgroundFeatures().size()) != expectedBackground) {
        if (error != nullptr) {
            *error = "BACKGROUND count does not match BG lines";
        }
        return false;
    }

    // [L4] 全部成功后才把临时 Map 移动给调用方；移动后 loaded 不再持有原数据。
    // [L5] 本函数小结：解析阶段只写局部 loaded，成功末尾才移动赋值，
    // 因此失败时调用方的 map 完全不受影响；错误信息带行号便于定位。
    map = static_cast<Map&&>(loaded);
    return true;
}

// [L3] saveMap：把 Map 写成地图文件。
// 参数：path 目标路径；map 只读数据源；error 可空错误输出。
// 返回：成功 true；打开失败或写盘失败 false。
// 格式选择：扩展名 .cuc3m2 -> CUC3M 2；.cuc3m3 -> CUC3M 3；
//           .cuc4m -> CUC4M 1（单位成本格式）。
// 复杂度：O(背景要素数 + 站点数 + 边数)。
// 调用方：Editor::save。
// [L4] 先复制一份路径并逐字符转小写，只用于扩展名判断；
//      std::tolower 要求参数是无符号 char 或 EOF，所以先 static_cast<unsigned char>。
bool saveMap(const std::string& path, const Map& map, std::string* error) {
    std::string lowerPath = path;
    for (std::size_t i = 0; i < lowerPath.size(); ++i) {
        lowerPath[i] = static_cast<char>(
            std::tolower(static_cast<unsigned char>(lowerPath[i])));
    }
    // [L4] compare(pos, len, str) 做子串比较；先检查长度避免越界。
    const bool endsWithM2 =
        lowerPath.size() >= 7 && lowerPath.compare(lowerPath.size() - 7, 7, ".cuc3m2") == 0;
    const bool endsWithM3 =
        lowerPath.size() >= 7 && lowerPath.compare(lowerPath.size() - 7, 7, ".cuc3m3") == 0;
    const bool endsWithM4 =
        lowerPath.size() >= 6 && lowerPath.compare(lowerPath.size() - 6, 6, ".cuc4m") == 0;
    const bool endsWithM1 =
        lowerPath.size() >= 6 && lowerPath.compare(lowerPath.size() - 6, 6, ".cuc3m") == 0;

    // [L4] .cuc3m 是旧扩展名，会被 .cuc3m2 / .cuc3m3 的后缀包含，
    //      所以要排除后两者，只拒绝“纯 .cuc3m”。
    if (endsWithM1 && !endsWithM2 && !endsWithM3) {
        if (error != nullptr) {
            *error = "map files must use .cuc4m, .cuc3m3 or .cuc3m2 extension";
        }
        return false;
    }
    if (!endsWithM4 && !endsWithM2 && !endsWithM3) {
        if (error != nullptr) {
            *error = "map files must use .cuc4m, .cuc3m3 or .cuc3m2 extension";
        }
        return false;
    }

    // [L4] 只有 .cuc3m2 写版本 2，其余（.cuc3m3 / .cuc4m）写版本 3。
    const int version = endsWithM2 ? 2 : 3;
    // [L4] CUC3M2 不支持背景线宽；有宽度就拒绝保存，避免信息丢失。
    if (version == 2 && !endsWithM4) {
        for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
            if (map.backgroundFeatures()[i].width > 0.0) {
                if (error != nullptr) {
                    *error = "CUC3M2 cannot store background widths; save as .cuc3m3 or .cuc4m";
                }
                return false;
            }
        }
    }

    // [L4] trunc 表示覆盖已有文件；binary 保持字节原样（我们不写 BOM）。
    std::ofstream output(std::filesystem::u8path(path),
                         std::ios::out | std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error != nullptr) {
            *error = "cannot open map file for writing: " + path;
        }
        return false;
    }

    if (endsWithM4) {
        output << "CUC4M 1\n";
    } else {
        output << "CUC3M " << version << '\n';
    }
    // [L4] setprecision(17)：double 用 17 位有效数字可以无损往返。
    output << std::setprecision(17);
    output << "BACKGROUND " << map.backgroundFeatures().size() << '\n';
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        // [L4] const 引用避免逐要素复制点数组。
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        output << "BG " << backgroundKindName(feature.kind) << ' '
               << (feature.closed ? 1 : 0) << ' '
               << (feature.id.empty() ? std::string("bg") : feature.id);
        // [L4] 只有能表达宽度的格式才写 width 字段。
        if (endsWithM4 || version >= 3) {
            output << ' ' << feature.width;
        }
        for (std::size_t j = 0; j < feature.points.size(); ++j) {
            output << ' ' << feature.points[j].x << ' ' << feature.points[j].y;
        }
        output << '\n';
    }
    for (std::size_t i = 0; i < map.stations().size(); ++i) {
        // [L4] 只读引用；站点按数组顺序写出。
        const Station& station = map.stations()[i];
        output << "STATION " << station.id << ' ' << station.position.x << ' '
               << station.position.y << ' ' << station.name << '\n';
    }
    for (std::size_t i = 0; i < map.edges().size(); ++i) {
        // [L4] 只读引用；边的 from/to 是下标，写出时要换成站点 id。
        const EdgeRecord& edge = map.edges()[i];
        // CUC3M 1–3 写回旧的区间总成本；CUC4M 写单位距离建设成本。
        const double costValue =
            endsWithM4 ? edge.unitCost : edge.unitCost * edge.length;
        output << "EDGE " << map.station(edge.from).id << ' ' << map.station(edge.to).id << ' '
               << costValue << ' ' << edge.length << '\n';
    }
    output << "END\n";
    // [L4] 写完后再检查一次流状态，捕获磁盘满、权限等延迟错误。
    // [L5] 本函数小结：扩展名决定版本，CUC3M 1–3 写“总成本”，CUC4M 写单位成本；
    // 保存前拒绝无法表达的格式组合，保证写出的文件能被 loadMap 原样读回。
    if (!output) {
        if (error != nullptr) {
            *error = "failed to write map file: " + path;
        }
        return false;
    }
    return true;
}

}  // namespace io
}  // namespace uc
