// ============================================================================
// [L1] 文件：v5/city_io.cpp
// 模块：v5 · 城市包读写（实现）
// 职责：
//   1. 把 Map / Network / CityMeta 编码成 v5 的四种 JSON 文本（cuc5m/cuc5s/cuc5n/manifest）；
//   2. 从这些 JSON 文本反过来重建内存对象；
//   3. 通过 city_directory 的 readCityFiles / publishCityFiles 读写整个城市目录；
//   4. 导入旧格式（cuc3m + cuc3l）线路。
// 关系：被 city_session（编辑会话）与 UI/城市库调用；
//       下游是 core（Map/Network/CityMeta）、io（旧格式加载）与 v5/city_directory。
// 关键不变量 / 概念：
//   - JSON 中的“线路/站点”用稳定 ID 引用，不用数组下标，改名/重排后仍能解析；
//   - 解析函数失败时返回 false 并尽量写 std::string* error，且不留下半成品；
//   - 保存时数据文件先写、manifest 最后发布（由 city_directory 保证原子性）；
//   - 所有路径字符串都是 UTF-8，用 std::filesystem::u8path 转成平台路径。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的函数声明、CityFiles 前向声明都在这个头里。
#include "v5/city_io.h"
// [L4] city_directory.h 提供 CityFiles 完整定义、readCityFiles / publishCityFiles。
#include "v5/city_directory.h"

// [L4] <algorithm> 提供 std::min（补齐数组长度）与 std::none_of（字体名控制字符检查）。
#include <algorithm>
// [L4] <cmath> 提供 std::floor（校验换乘线路编号是整数）与 std::isfinite（校验秒数）。
#include <cmath>
// [L4] <cstdio> 提供 std::snprintf；colorHex 用它格式化十六进制颜色。
#include <cstdio>
// [L4] <filesystem> 提供 std::filesystem::u8path：把 UTF-8 字符串转成平台路径。
#include <filesystem>
// [L4] <sstream> 标准流头；保留原包含关系（当前主要用 std::string 拼接）。
#include <sstream>
// [L4] <utility> 提供 std::move；把临时 JsonValue / 数组内容移动而不是深拷贝。
#include <utility>

// [L4] background.h：背景要素类型 BackgroundFeature / BackgroundKind 与名称映射。
#include "core/background.h"
// [L4] line_io.h：importLegacy 复用旧格式线路加载 io::loadLines。
#include "io/line_io.h"
// [L4] map_io.h：importLegacy 复用旧格式地图加载 io::loadMap。
#include "io/map_io.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 嵌套命名空间 v5：v5 城市包相关实现。
namespace v5 {
// [L4] 匿名命名空间：只在本 .cpp 可见的内部函数（内部链接），
//      避免污染 v5 命名空间、也避免与其他文件的同名辅助函数冲突。
namespace {

// [L3] colorHex：把 0xRRGGBB 颜色编码成 "#rrggbb" 文本。
// 参数：rgb 32 位颜色；返回 7 字符小写十六进制串。
// [L4] buffer[8]：6 位十六进制 + '#' + 结尾 '\0'，刚好 8 字节。
// [L4] rgb & 0xffffffu 是位掩码：只保留低 24 位，丢弃可能的高位 alpha。
// [L4] std::snprintf 不会越界写 buffer；函数返回后 buffer 内容复制进 std::string。
std::string colorHex(std::uint32_t rgb) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xffffffu);
    return buffer;
}

// [L3] parseColor：解析 "#rrggbb" 文本为 0xRRGGBB。
// 参数：text 只读文本；out 输出参数（调用方保证非空）。
// 返回：格式正确 true；长度不对、缺少 '#' 或含非十六进制字符时 false。
// [L4] out 是 std::uint32_t* 输出参数：函数通过 *out 写回结果；
//      本函数只在成功分支解引用，失败时不修改调用方的值。
// [L4] digit = c - '0' 等是字符到数值的转换；'a'-'f' 转 10-15。
// [L4] value = value * 16 + digit 逐位左移 4 bit，最终得到 24 位颜色。
bool parseColor(const std::string& text, std::uint32_t* out) {
    if (text.size() != 7 || text[0] != '#') {
        return false;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const char c = text[i];
        int digit = -1;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        }
        if (digit < 0) {
            return false;
        }
        value = value * 16 + static_cast<std::uint32_t>(digit);
    }
    *out = value;
    return true;
}

// [L3] arrayField：从 JSON 对象里取一个数组字段。
// 返回：字段存在且是数组时返回其地址；否则 nullptr。
// [L4] 返回 const JsonValue* 而不是 JsonValue：避免复制整棵子树，
//      也用 nullptr 表示“没有这个字段/类型不对”，调用方必须判空后再用。
const JsonValue* arrayField(const JsonValue& value, const char* key) {
    const JsonValue* field = value.find(key);
    if (field == nullptr || !field->isArray()) {
        return nullptr;
    }
    return field;
}

// [L3] geometryFor：根据背景要素的类型/点数/是否闭合推断 geometry 字符串。
// 返回："point" / "polygon" / "variable-width-polyline" / "polyline"。
// 用途：写 cuc5m 时让读端能区分点的渲染方式。
std::string geometryFor(const BackgroundFeature& feature) {
    if (feature.kind == BackgroundKind::Place || feature.points.size() == 1) {
        return "point";
    }
    if (feature.closed) {
        return "polygon";
    }
    if (!feature.widths.empty()) {
        return "variable-width-polyline";
    }
    return "polyline";
}

// [L3] mapToJsonImpl：把 Map 的背景要素编码成 cuc5m 文本。
// 参数：map 只读。
// 返回：紧凑 JSON 字符串。
// 算法：为每个要素建一个 JSON 对象，逐字段 set；最后 root.set("elements", ...)。
// 复杂度：O(要素数 + 总点数 + 总宽度数)。
// [L4] new JsonValue(...) 得到裸指针；set/push 的指针重载会“接管所有权”，
//      节点挂到 root 之下，root 析构时递归 delete，因此这里不需要手动 delete。
std::string mapToJsonImpl(const Map& map) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5m"));
    root.set("version", JsonValue::makeNumber(1));
    JsonValue* elements = new JsonValue(JsonValue::makeArray());
    for (std::size_t i = 0; i < map.backgroundFeatures().size(); ++i) {
        const BackgroundFeature& feature = map.backgroundFeatures()[i];
        JsonValue element = JsonValue::makeObject();
        element.set("id", JsonValue::makeString(feature.id));
        element.set("name", JsonValue::makeString(feature.name));
        element.set("preset", JsonValue::makeString(feature.preset));
        element.set("type", JsonValue::makeString(backgroundKindName(feature.kind)));
        element.set("geometry", JsonValue::makeString(geometryFor(feature)));
        element.set("layer", JsonValue::makeNumber(feature.layer));
        element.set("level", JsonValue::makeNumber(feature.level));
        element.set("visible", JsonValue::makeBool(feature.visible));
        element.set("locked", JsonValue::makeBool(feature.locked));
        writeLabelFont(element, feature.labelFont);
        if (feature.hasColor) {
            element.set("color", JsonValue::makeString(colorHex(feature.color)));
        }
        if (feature.width > 0.0) {
            element.set("width", JsonValue::makeNumber(feature.width));
        }
        if (!feature.widths.empty()) {
            JsonValue widths = JsonValue::makeArray();
            for (std::size_t w = 0; w < feature.widths.size(); ++w) {
                widths.push(JsonValue::makeNumber(feature.widths[w]));
            }
            element.set("widths", widths);
        }
        JsonValue points = JsonValue::makeArray();
        for (std::size_t p = 0; p < feature.points.size(); ++p) {
            JsonValue pair = JsonValue::makeArray();
            pair.push(JsonValue::makeNumber(feature.points[p].x));
            pair.push(JsonValue::makeNumber(feature.points[p].y));
            points.push(pair);
        }
        element.set("points", points);
        elements->push(element);
    }
    root.set("elements", elements);
    // [L5] 本函数只做序列化：不校验几何是否合法，也不写文件。
    // 输出字段的顺序是固定的，便于人工查看与测试比对。
    return jsonToString(root);
}

// [L3] stationsToJsonImpl：把站点表、补充边与 nearestX 编码成 cuc5s 文本。
// 参数：map 只读；nearestX 每站连接最近邻数（写回文件供下次打开沿用）。
// 返回：紧凑 JSON 字符串。
// 关键：边用两端的“稳定站点 ID”表示，不用下标；这样文件与数组顺序解耦。
// [L4] JsonValue* stations / edges 是裸指针，push 后所有权归 root。
std::string stationsToJsonImpl(const Map& map, int nearestX) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5s"));
    root.set("version", JsonValue::makeNumber(1));
    root.set("nearestX", JsonValue::makeNumber(nearestX));
    JsonValue* stations = new JsonValue(JsonValue::makeArray());
    for (Index i = 0; i < map.stationCount(); ++i) {
        const Station& station = map.station(i);
        JsonValue item = JsonValue::makeObject();
        item.set("id", JsonValue::makeString(station.id));
        if (!station.creationId.empty()) item.set("creationId", JsonValue::makeString(station.creationId));
        item.set("name", JsonValue::makeString(station.name));
        item.set("x", JsonValue::makeNumber(station.position.x));
        item.set("y", JsonValue::makeNumber(station.position.y));
        writeLabelFont(item, station.labelFont);
        stations->push(item);
    }
    root.set("stations", stations);
    JsonValue* edges = new JsonValue(JsonValue::makeArray());
    for (std::size_t e = 0; e < map.edges().size(); ++e) {
        const EdgeRecord& record = map.edges()[e];
        JsonValue item = JsonValue::makeObject();
        item.set("from", JsonValue::makeString(map.station(record.from).id));
        item.set("to", JsonValue::makeString(map.station(record.to).id));
        item.set("unitCost", JsonValue::makeNumber(record.unitCost));
        edges->push(item);
    }
    root.set("supplementalEdges", edges);
    return jsonToString(root);
}

// [L3] networkToJsonImpl：把线路、运营参数与换乘编码成 cuc5n 文本。
// 参数：network 只读。
// 返回：紧凑 JSON 字符串。
// [L4] 线路 id 为负时退回数组下标，保证每个 line 都有唯一编号；
//      static_cast<int>(i) 把无符号下标显式转成有符号，避免隐式转换警告。
// [L4] item.set("transfers", std::move(transfers))：按值重载，先构造新 JsonValue
//      再移动入对象；std::move 把 transfers 的内部数组“搬走”，避免深拷贝。
std::string networkToJsonImpl(const Network& network) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5n"));
    root.set("version", JsonValue::makeNumber(1));
    JsonValue* lines = new JsonValue(JsonValue::makeArray());
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        const Line& line = network.lines()[i];
        JsonValue item = JsonValue::makeObject();
        item.set("id", JsonValue::makeNumber(line.id() >= 0 ? line.id() : static_cast<int>(i)));
        item.set("name", JsonValue::makeString(line.name()));
        item.set("color", JsonValue::makeString(colorHex(line.color())));
        JsonValue stops = JsonValue::makeArray();
        for (std::size_t s = 0; s < line.stations().size(); ++s) {
            stops.push(JsonValue::makeString(network.map().station(line.stations()[s]).id));
        }
        item.set("stops", stops);
        JsonValue ops = JsonValue::makeObject();
        ops.set("dwellSec", JsonValue::makeNumber(line.ops().dwellSec));
        ops.set("segmentRunSec", segmentRunTimesToJson(line.ops().segmentRunSec));
        ops.set("headway", headwayToJson(line.ops().headway));
        item.set("ops", ops);
        lines->push(item);
    }
    root.set("lines", lines);
    JsonValue transfers = transfersToJson(network);
    if (!transfers.array.empty()) root.set("transfers", std::move(transfers));
    return jsonToString(root);
}

// [L3] transferLineIndex：读取换乘记录里的线路编号字段并做范围/整数校验。
// 参数：item 一条换乘 JSON 对象；field 字段名；offset 当前线网已有线路数。
// 返回：合法时 offset + 文件中编号；非法时 -1。
// [L4] value ? value->numberOr(-1) : -1：指针非空才解引用，否则用 -1 兜底。
// [L4] std::floor(index) != index 用于拒绝 1.5 这类非整数编号。
// [L4] 上界是 kTransferIndexLimit - offset，防止加上 offset 后溢出限制范围。
int transferLineIndex(const JsonValue& item, const char* field, int offset) {
    const JsonValue* value = item.find(field);
    const double index = value ? value->numberOr(-1) : -1;
    if (index < 0 || index >= kTransferIndexLimit - offset || std::floor(index) != index) {
        return -1;
    }
    return offset + static_cast<int>(index);
}

// [L3] readTransfers：解析 cuc5n 的 "transfers" 数组。
// 参数：root 整个文档；network 只读，用来把站点 ID 解析成下标并取当前线路数；
//       records 输出（追加，不清空）；error 可选错误输出。
// 返回：成功/没有 transfers 字段 true；格式错误 false。
// 副作用：records 追加已校验记录；失败时可能已追加了前面的记录，
//        但调用方（networkFromJson）会整体放弃，不会写进 Network。
// [L4] transfers 不存在时 find 返回 nullptr，`if (!transfers)` 即“字段缺失”。
// [L4] TransferRecord record; 的成员都有默认值，未赋值的字段不会读到垃圾数据。
bool readTransfers(const JsonValue& root, const Network& network,
                   DynamicArray<TransferRecord>& records, std::string* error) {
    const JsonValue* transfers = root.find("transfers");
    if (!transfers) {
        return true;
    }
    if (!transfers->isArray()) {
        if (error) *error = "cuc5n: transfers must be an array";
        return false;
    }
    const int offset = static_cast<int>(network.lines().size());
    for (std::size_t i = 0; i < transfers->array.size(); ++i) {
        const JsonValue* item = transfers->array[i];
        const JsonValue* station = item->find("station");
        const JsonValue* seconds = item->find("seconds");
        TransferRecord record;
        record.station = station ? network.map().findStation(station->stringOr("")) : kInvalidIndex;
        record.fromLine = transferLineIndex(*item, "fromLine", offset);
        record.toLine = transferLineIndex(*item, "toLine", offset);
        record.seconds = seconds ? seconds->numberOr(-1) : -1;
        if (record.station < 0 || record.station >= kTransferIndexLimit || record.fromLine < 0 ||
            record.toLine < 0 || record.fromLine == record.toLine ||
            !std::isfinite(record.seconds) || record.seconds < 0) {
            if (error) *error = "cuc5n: invalid transfer record " + std::to_string(records.size());
            return false;
        }
        records.push_back(record);
    }
    // [L5] 本函数小结：先逐条校验再追加，任何一条非法就整体返回 false；
    // 站点用 ID 查下标，线路用整数编号，避免依赖数组顺序。
    return true;
}

// [L3] pushSupplemental：把 cuc5s 里的补充边应用到 map。
// 参数：map 可修改；from/to/costs 三个等长数组（按站点稳定 ID 和单位成本）。
// 返回：无；非法端点（找不到/自环）的条目被跳过。
// 算法：取三者最小长度，逐条 findStation -> 已有边则改权重，否则新增边。
// [L4] std::min 嵌套取三个长度，防止某个数组较短时越界。
// [L4] & 出现在参数类型中表示“引用”：传数组不复制；这里虽非 const&，
//      但函数只读它们（按项目既有签名保持）。
void pushSupplemental(Map& map, DynamicArray<std::string>& from, DynamicArray<std::string>& to,
                      DynamicArray<double>& costs) {
    const std::size_t count = std::min(from.size(), std::min(to.size(), costs.size()));
    for (std::size_t i = 0; i < count; ++i) {
        const Index u = map.findStation(from[i]);
        const Index v = map.findStation(to[i]);
        if (u == kInvalidIndex || v == kInvalidIndex || u == v) {
            continue;
        }
        if (map.hasEdge(u, v)) {
            map.setEdgeWeight(u, v, costs[i],
                              euclideanDistance(map.station(u).position, map.station(v).position));
        } else {
            map.addEdge(u, v, costs[i]);
        }
    }
}

}  // namespace

// [L3] defaultNearestX：默认近邻数 = 1 + 站点数/10。
// [L4] 整数除法向下取整；站点少于 10 时结果仍为 1，保证至少连一条边。
int defaultNearestX(int stationCount) {
    return 1 + stationCount / 10;
}

// [L3] buildNearestEdges：直接委托 Map::connectNearestStations。
// 返回：新增边数。
int buildNearestEdges(Map& map, int nearestX) { return map.connectNearestStations(nearestX); }

// [L3] transfersToJson：把 Network 内部的换乘哈希表展开成 JSON 数组。
// 返回：JsonValue 数组；每条记录含 station（站点 ID）、fromLine、toLine、seconds。
// [L4] const auto records = ...：auto 推导为 DynamicArray<TransferRecord>（值），
//      拷贝一份快照，遍历期间不受 Network 修改影响。
// [L4] transfers.push(std::move(item))：把整个 JsonValue 移入数组，避免深拷贝。
JsonValue transfersToJson(const Network& network) {
    const auto records = network.transferRecords();
    JsonValue transfers = JsonValue::makeArray();
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        JsonValue item = JsonValue::makeObject();
        item.set("station", JsonValue::makeString(network.map().station(record.station).id));
        item.set("fromLine", JsonValue::makeNumber(record.fromLine));
        item.set("toLine", JsonValue::makeNumber(record.toLine));
        item.set("seconds", JsonValue::makeNumber(record.seconds));
        transfers.push(std::move(item));
    }
    return transfers;
}

// [L3] segmentRunTimesToJson：把每段运行秒数编码成 JSON 数字数组。
// [L4] const DynamicArray<double>& 只读引用；size() 与 operator[] 都是 O(1)。
JsonValue segmentRunTimesToJson(const DynamicArray<double>& seconds) {
    JsonValue array = JsonValue::makeArray();
    for (std::size_t i = 0; i < seconds.size(); ++i) {
        array.push(JsonValue::makeNumber(seconds[i]));
    }
    return array;
}

// [L3] headwayToJson：把发车间隔时段编码成对象数组（start/end/headway）。
// [L4] row 是局部 JsonValue，push(std::move(row)) 移入数组，不产生深拷贝。
JsonValue headwayToJson(const DynamicArray<HeadwayPeriod>& periods) {
    JsonValue array = JsonValue::makeArray();
    for (std::size_t i = 0; i < periods.size(); ++i) {
        const HeadwayPeriod& period = periods[i];
        JsonValue row = JsonValue::makeObject();
        row.set("start", JsonValue::makeNumber(period.startSec));
        row.set("end", JsonValue::makeNumber(period.endSec));
        row.set("headway", JsonValue::makeNumber(period.headwaySec));
        array.push(std::move(row));
    }
    return array;
}

// [L3] mapToJson：公开入口，委托匿名命名空间的实现。
std::string mapToJson(const Map& map) { return mapToJsonImpl(map); }
// [L3] stationsToJson：公开入口，委托实现。
std::string stationsToJson(const Map& map, int nearestX) {
    return stationsToJsonImpl(map, nearestX);
}
// [L3] networkToJson：公开入口，委托实现。
std::string networkToJson(const Network& network) { return networkToJsonImpl(network); }

// [L3] writeLabelFont：只有字体非默认时才写 "labelFont" 字段。
// 参数：object 被修改的 JSON 对象引用；font 只读字体。
// [L4] font.empty() 为空表示三项都是默认值，省略字段可减小文件。
// [L4] JsonValue field 是局部值对象；object.set("labelFont", field) 走“按值”重载，
//      内部会 new 一个新 JsonValue 并移动 field 的内容，避免与 field 共享所有权。
void writeLabelFont(JsonValue& object, const LabelFont& font) {
    if (font.empty()) {
        return;
    }
    JsonValue field = JsonValue::makeObject();
    if (!font.family.empty()) {
        field.set("family", JsonValue::makeString(font.family));
    }
    if (font.sizePx != 0) {
        field.set("sizePx", JsonValue::makeNumber(font.sizePx));
    }
    if (font.weight != 0) {
        field.set("weight", JsonValue::makeNumber(font.weight));
    }
    object.set("labelFont", field);
}

// [L3] readLabelFont：读取字体字段，缺失/非法时保留传入默认值。
// 参数：object 只读 JSON 对象；font 按值传入的默认/初始字体（会被修改并返回）。
// 返回：合并后的 LabelFont。
// [L4] field->isNull() 表示显式写了 null，返回空字体（而不是默认字体）。
// [L4] std::none_of + lambda：检查 family 中是否有 < 0x20 的控制字符；
//      lambda 参数是 unsigned char，避免中文/负值被误判。
// [L4] auto readNumber = [field](...) { ... } 是 lambda：以 field 为捕获，
//      在函数内部定义的小函数；返回类型由编译器自动推导（int）。
// [L4] std::lround 四舍五入后 static_cast<int> 显式转成整数，
//      并只接受 0（表示未设置）或 [min,max] 范围内的值。
LabelFont readLabelFont(const JsonValue& object, LabelFont font) {
    const JsonValue* field = object.find("labelFont");
    if (field == nullptr) {
        return font;
    }
    if (field->isNull()) {
        return {};
    }
    const JsonValue* family = field->find("family");
    if (family != nullptr && family->isString() &&
        std::none_of(family->string.begin(), family->string.end(),
                     [](unsigned char c) { return c < 0x20; })) {
        font.family = family->string;
    }
    auto readNumber = [field](const char* key, int current, int min, int max) {
        const JsonValue* member = field->find(key);
        const double value = member == nullptr ? current : member->numberOr(current);
        if (value == 0 || (value >= min && value <= max)) {
            return static_cast<int>(std::lround(value));
        }
        return current;
    };
    font.sizePx = readNumber("sizePx", font.sizePx, 8, 48);
    font.weight = readNumber("weight", font.weight, 100, 900);
    return font;
}

// [L3] manifestToJson：把 CityMeta 编码成 manifest.json。
// [L4] name 为空时退回 id，保证城市列表总有可显示名称；
//      三元表达式两个分支都是 std::string，返回临时值再传给 makeString 拷贝。
std::string manifestToJson(const CityMeta& meta) {
    JsonValue root = JsonValue::makeObject();
    root.set("format", JsonValue::makeString("cuc5"));
    root.set("version", JsonValue::makeNumber(1));
    root.set("id", JsonValue::makeString(meta.id));
    root.set("name", JsonValue::makeString(meta.name.empty() ? meta.id : meta.name));
    root.set("stationCount", JsonValue::makeNumber(meta.stationCount));
    root.set("lineCount", JsonValue::makeNumber(meta.lineCount));
    root.set("nearestX", JsonValue::makeNumber(meta.nearestX));
    root.set("sourceMap", JsonValue::makeString(meta.sourceMap));
    root.set("sourceLines", JsonValue::makeString(meta.sourceLines));
    root.set("thumbnail", JsonValue::makeString(meta.thumbnail));
    root.set("createdAt", JsonValue::makeString(meta.createdAt));
    return jsonToString(root);
}

// [L3] mapFromJson：解析 cuc5m 背景要素，追加到 map。
// 参数：text UTF-8 JSON；map 输出（追加，不清空）；error 可选错误输出。
// 返回：成功 true；JSON 语法错或缺少 elements 数组时 false。
// 算法：逐要素读取字段，缺失字段用默认值；最后 addBackgroundFeature。
// [L4] parseJson(text, &root, error)：解析到局部 root；失败时已写好 error。
// [L4] *elements->array[i]：array 存的是 JsonValue*，先解引用再绑定到 const 引用，
//      避免复制节点。
// [L4] static_cast<int>(layer->numberOr(0))：JSON 数字是 double，显式转 int。
// [L4] Vec2{...} 是聚合初始化：按 Vec2 的成员顺序给 x/y 赋值。
bool mapFromJson(const std::string& text, Map& map, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    const JsonValue* elements = arrayField(root, "elements");
    if (elements == nullptr) {
        if (error != nullptr) {
            *error = "cuc5m: missing elements";
        }
        return false;
    }
    for (std::size_t i = 0; i < elements->array.size(); ++i) {
        const JsonValue& element = *elements->array[i];
        if (!element.isObject()) {
            continue;
        }
        BackgroundFeature feature;
        feature.labelFont = readLabelFont(element);
        const JsonValue* id = element.find("id");
        feature.id = id != nullptr ? id->stringOr("") : "";
        const JsonValue* name = element.find("name");
        feature.name = name != nullptr ? name->stringOr("") : "";
        const JsonValue* preset = element.find("preset");
        feature.preset = preset != nullptr ? preset->stringOr("") : "";
        const JsonValue* type = element.find("type");
        BackgroundKind kind = BackgroundKind::Boundary;
        if (type != nullptr) {
            parseBackgroundKind(type->stringOr("boundary"), &kind);
        }
        feature.kind = kind;
        const JsonValue* geometry = element.find("geometry");
        const std::string geometryName = geometry != nullptr ? geometry->stringOr("polyline")
                                                             : "polyline";
        feature.closed = geometryName == "polygon";
        const JsonValue* layer = element.find("layer");
        feature.layer = layer != nullptr ? static_cast<int>(layer->numberOr(0)) : 0;
        const JsonValue* level = element.find("level");
        feature.level = level != nullptr ? static_cast<int>(level->numberOr(0)) : 0;
        const JsonValue* visible = element.find("visible");
        feature.visible = visible == nullptr || visible->boolOr(true);
        const JsonValue* locked = element.find("locked");
        feature.locked = locked != nullptr && locked->boolOr(false);
        const JsonValue* color = element.find("color");
        if (color != nullptr && color->isString()) {
            std::uint32_t rgb = 0;
            if (parseColor(color->string, &rgb)) {
                feature.hasColor = true;
                feature.color = rgb;
            }
        }
        const JsonValue* width = element.find("width");
        if (width != nullptr) {
            feature.width = width->numberOr(0.0);
        }
        const JsonValue* widths = arrayField(element, "widths");
        if (widths != nullptr) {
            for (std::size_t w = 0; w < widths->array.size(); ++w) {
                feature.widths.push_back(widths->array[w]->numberOr(feature.width));
            }
        }
        const JsonValue* points = arrayField(element, "points");
        if (points != nullptr) {
            for (std::size_t p = 0; p < points->array.size(); ++p) {
                const JsonValue& pair = *points->array[p];
                if (pair.isArray() && pair.array.size() >= 2) {
                    feature.points.push_back(Vec2{pair.array[0]->numberOr(0.0),
                                                  pair.array[1]->numberOr(0.0)});
                }
            }
        }
        if (feature.id.empty()) {
            feature.id = "bg-" + std::to_string(i);
        }
        if (feature.width <= 0.0 && geometryName != "polygon" &&
            feature.kind != BackgroundKind::Place) {
            feature.width = feature.kind == BackgroundKind::Road ? 1.2
                             : feature.kind == BackgroundKind::River ? 3.2
                                                                     : 0.6;
        }
        map.addBackgroundFeature(feature);
    }
    // [L5] 本函数小结：只恢复背景要素，不恢复站点/线路；
    // 缺失 id 会生成 "bg-<序号>"，宽度缺失按要素类型补默认值，方便直接渲染。
    return true;
}

// [L3] stationsFromJson：解析 cuc5s，向 map 追加站点并重建边。
// 参数：text JSON；map 输出（追加）；nearestX 可选输出；error 可选错误。
// 返回：成功 true；JSON 错、缺少 stations、站点 id 重复时 false。
// 算法：先逐站 addStation；再读 nearestX；最后按 nearestX 重建近邻边，
//       再应用文件中保存的补充边（覆盖近邻边的成本）。
// [L4] if (const auto* created = item.find("creationId")) 是 C++17 的
//      “if 初始化语句 + 指针条件”：created 作用域限于 if，非空即存在。
// [L4] x->numberOr(0.0) 中 x 是 const JsonValue*；只在非空分支解引用。
// [L4] nearestX 是 int* 输出参数：调用方可能传 nullptr，先判空再写。
bool stationsFromJson(const std::string& text, Map& map, int* nearestX, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    const JsonValue* stations = arrayField(root, "stations");
    if (stations == nullptr) {
        if (error != nullptr) {
            *error = "cuc5s: missing stations";
        }
        return false;
    }
    for (std::size_t i = 0; i < stations->array.size(); ++i) {
        const JsonValue& item = *stations->array[i];
        if (!item.isObject()) {
            continue;
        }
        Station station;
        station.labelFont = readLabelFont(item);
        if (const auto* created = item.find("creationId")) station.creationId = created->stringOr("");
        const JsonValue* id = item.find("id");
        station.id = id != nullptr ? id->stringOr("") : "";
        if (station.id.empty()) {
            station.id = "S" + std::to_string(i + 1);
        }
        const JsonValue* name = item.find("name");
        station.name = name != nullptr ? name->stringOr(station.id) : station.id;
        const JsonValue* x = item.find("x");
        const JsonValue* y = item.find("y");
        station.position.x = x != nullptr ? x->numberOr(0.0) : 0.0;
        station.position.y = y != nullptr ? y->numberOr(0.0) : 0.0;
        // [L4] addStation 失败通常表示 id 重复（或空 id，但上面已补默认）；
        //      error 非空时写入具体 id，便于定位文件问题。
        if (!map.addStation(station) && error != nullptr) {
            *error = "cuc5s: duplicate or invalid station id " + station.id;
            return false;
        }
    }
    const JsonValue* x = root.find("nearestX");
    const int xValue = x != nullptr ? static_cast<int>(x->numberOr(0)) : 0;
    if (nearestX != nullptr) {
        *nearestX = xValue;
    }

    DynamicArray<std::string> from;
    DynamicArray<std::string> to;
    DynamicArray<double> costs;
    const JsonValue* edges = arrayField(root, "supplementalEdges");
    if (edges != nullptr) {
        for (std::size_t i = 0; i < edges->array.size(); ++i) {
            const JsonValue& item = *edges->array[i];
            if (!item.isObject()) {
                continue;
            }
            const JsonValue* a = item.find("from");
            const JsonValue* b = item.find("to");
            const JsonValue* cost = item.find("unitCost");
            from.push_back(a != nullptr ? a->stringOr("") : "");
            to.push_back(b != nullptr ? b->stringOr("") : "");
            costs.push_back(cost != nullptr ? cost->numberOr(1.0) : 1.0);
        }
    }
    const int effectiveX = xValue > 0 ? xValue : defaultNearestX(map.stationCount());
    buildNearestEdges(map, effectiveX);
    pushSupplemental(map, from, to, costs);
    // [L5] 本函数小结：站点 ID 是稳定引用，补充边因此可以跨保存/加载保持；
    // nearestX 缺失时用默认值；近邻边先建、补充边后覆盖，最终成本以文件为准。
    return true;
}

// [L3] networkFromJson：解析 cuc5n，向 network 追加线路与换乘。
// 参数：text JSON；network 输出；error 可选错误。
// 返回：成功 true；JSON 错、线路引用未知站点、换乘非法时 false。
// 设计：先解析进局部 parsedLines，全部合法后再 addLine，避免半成品进入线网。
// [L4] std::move(line) 把局部 Line 移入数组，避免复制站点序列与运营参数。
// [L4] network.addLine(std::move(parsedLines[i]))：addLine 形参按值接收，
//      这里显式移动，同样避免第二次深拷贝。
bool networkFromJson(const std::string& text, Network& network, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    DynamicArray<TransferRecord> records;
    if (!readTransfers(root, network, records, error)) {
        return false;
    }
    const JsonValue* lines = arrayField(root, "lines");
    if (lines == nullptr) {
        if (!records.empty()) {
            if (error) *error = "cuc5n: missing lines for transfer records";
            return false;
        }
        return true;  // 允许空线网
    }
    DynamicArray<Line> parsedLines;
    for (std::size_t i = 0; i < lines->array.size(); ++i) {
        const JsonValue& item = *lines->array[i];
        if (!item.isObject()) {
            continue;
        }
        std::uint32_t color = 0x2563eb;
        const JsonValue* colorField = item.find("color");
        if (colorField != nullptr && colorField->isString()) {
            parseColor(colorField->string, &color);
        }
        const JsonValue* nameField = item.find("name");
        Line line(static_cast<int>(i),
                  nameField != nullptr ? nameField->stringOr("Line") : "Line", color);
        const JsonValue* stops = arrayField(item, "stops");
        if (stops != nullptr) {
            DynamicArray<Index> indices;
            bool valid = true;
            for (std::size_t s = 0; s < stops->array.size(); ++s) {
                const Index index = network.map().findStation(stops->array[s]->stringOr(""));
                if (index == kInvalidIndex) {
                    valid = false;
                    break;
                }
                indices.push_back(index);
            }
            if (valid) {
                line.setStations(indices);
            } else {
                if (error) *error = "cuc5n: line references unknown station";
                return false;
            }
        }
        const JsonValue* ops = item.find("ops");
        if (ops != nullptr && ops->isObject()) {
            const JsonValue* dwell = ops->find("dwellSec");
            if (dwell != nullptr) {
                line.ops().dwellSec = dwell->numberOr(30.0);
            }
            const JsonValue* run = arrayField(*ops, "segmentRunSec");
            if (run != nullptr) {
                line.ops().segmentRunSec.clear();
                for (std::size_t r = 0; r < run->array.size(); ++r) {
                    line.ops().segmentRunSec.push_back(run->array[r]->numberOr(120.0));
                }
            }
            const JsonValue* headway = arrayField(*ops, "headway");
            if (headway != nullptr) {
                line.ops().headway.clear();
                for (std::size_t h = 0; h < headway->array.size(); ++h) {
                    const JsonValue& period = *headway->array[h];
                    HeadwayPeriod entry;
                    const JsonValue* start = period.find("start");
                    const JsonValue* end = period.find("end");
                    const JsonValue* interval = period.find("headway");
                    entry.startSec = start != nullptr ? static_cast<int>(start->numberOr(0)) : 0;
                    entry.endSec = end != nullptr ? static_cast<int>(end->numberOr(0)) : 0;
                    entry.headwaySec =
                        interval != nullptr ? static_cast<int>(interval->numberOr(0)) : 0;
                    line.ops().headway.push_back(entry);
                }
            }
        }
        parsedLines.push_back(std::move(line));
    }
    for (std::size_t i = 0; i < parsedLines.size(); ++i) {
        network.addLine(std::move(parsedLines[i]));
    }
    for (std::size_t i = 0; i < records.size(); ++i) {
        const TransferRecord& record = records[i];
        network.setTransferTime(record.station, record.fromLine, record.toLine, record.seconds);
    }
    // [L5] 本函数小结：换乘记录先于线路解析（需要站点表，但线路编号可先校验），
    // 线路先攒在 parsedLines，确认全部合法后才真正写入 network；
    // 因此失败时 network 不会出现“只加了一半线路”的状态。
    return true;
}

// [L3] manifestFromJson：解析 manifest.json 到 CityMeta。
// 参数：text JSON；meta 可空输出（nullptr 时只验证能解析）；error 可选错误。
// [L4] meta 是 CityMeta*：先判空再用 -> 访问，传 nullptr 是合法的“只校验”用法。
// [L4] 每个统计字段都先找 JsonValue*，非空才 numberOr；缺失时用默认值。
bool manifestFromJson(const std::string& text, CityMeta* meta, std::string* error) {
    JsonValue root;
    if (!parseJson(text, &root, error)) {
        return false;
    }
    if (meta == nullptr) {
        return true;
    }
    const JsonValue* id = root.find("id");
    meta->id = id != nullptr ? id->stringOr("") : "";
    const JsonValue* name = root.find("name");
    meta->name = name != nullptr ? name->stringOr(meta->id) : meta->id;
    const JsonValue* stations = root.find("stationCount");
    meta->stationCount = stations != nullptr ? static_cast<int>(stations->numberOr(0)) : 0;
    const JsonValue* lines = root.find("lineCount");
    meta->lineCount = lines != nullptr ? static_cast<int>(lines->numberOr(0)) : 0;
    const JsonValue* x = root.find("nearestX");
    meta->nearestX = x != nullptr ? static_cast<int>(x->numberOr(0)) : 0;
    const JsonValue* sourceMap = root.find("sourceMap");
    meta->sourceMap = sourceMap != nullptr ? sourceMap->stringOr("") : "";
    const JsonValue* sourceLines = root.find("sourceLines");
    meta->sourceLines = sourceLines != nullptr ? sourceLines->stringOr("") : "";
    const JsonValue* thumbnail = root.find("thumbnail");
    meta->thumbnail = thumbnail != nullptr ? thumbnail->stringOr("") : "";
    const JsonValue* createdAt = root.find("createdAt");
    meta->createdAt = createdAt != nullptr ? createdAt->stringOr("") : "";
    return true;
}

// [L3] loadCity：从城市目录读取四份文件并重建 Network/CityMeta。
// 参数：directory UTF-8 目录字符串；network 输出；meta 可选输出；error 可选错误；
//       loaded 可选输出，返回本次读到的原始四份文本。
// 返回：成功 true；readCityFiles 或任一 FromJson 失败时 false。
// 算法：readCityFiles 统一处理锁与“未完成发布”的恢复，然后按
//       manifest -> map -> stations -> network 的顺序解析。
// [L4] std::filesystem::u8path：Windows 上路径内部是 wchar_t，必须按 UTF-8 解释，
//      否则中文目录名会乱码或找不到文件。
// [L4] `||` 是短路求值：一旦前一个解析失败，后面的解析不会执行。
// [L4] if (loaded) *loaded = std::move(files)：可空指针输出参数，移动避免复制大文本。
bool loadCity(const std::string& directory, Network& network, CityMeta* meta,
              std::string* error, CityFiles* loaded) {
    const std::filesystem::path root = std::filesystem::u8path(directory);
    CityFiles files;
    if (!readCityFiles(root, files, error)) return false;
    CityMeta local;
    int nearestX = 0;
    if (!manifestFromJson(files.manifest, &local, error) ||
        !mapFromJson(files.map, network.map(), error) ||
        !stationsFromJson(files.stations, network.map(), &nearestX, error) ||
        !networkFromJson(files.network, network, error)) return false;
    local.stationCount = network.map().stationCount();
    local.lineCount = static_cast<int>(network.lines().size());
    local.nearestX = nearestX > 0 ? nearestX : defaultNearestX(local.stationCount);
    if (meta != nullptr) {
        *meta = local;
    }
    if (loaded) *loaded = std::move(files);
    // [L5] 本函数小结：manifest 里的计数可能过时，这里用实际网络重新统计后回填，
    // 保证内存中的 CityMeta 与 Network 一致；原始文本可交给调用方用于后续冲突检测。
    return true;
}

// [L3] saveCity：把 Network/CityMeta 写入城市目录（原子发布）。
// 参数：directory UTF-8 目录；network 只读；meta 元数据（计数会被刷新）；
//       error 可选错误；expected 可选“磁盘快照”，用于检测外部修改；
//       written 可选输出，返回刚写入的四份文本；newOnly 要求目录不存在同名文件。
// 返回：成功 true；发布失败（含冲突）false。
// [L4] CityMeta resolved = meta：拷贝一份再改统计，不修改调用方传入的 const 引用。
// [L4] CityFiles files{...} 是按成员声明顺序的聚合初始化：
//      map、stations、network、manifest。
// [L4] publishCityFiles 内部保证顺序：先写三个数据文件，最后安装 manifest；
//      manifest 落盘即代表本次保存“提交”，崩溃恢复据此判断是否已完成。
bool saveCity(const std::string& directory, const Network& network, const CityMeta& meta,
              std::string* error, const CityFiles* expected, CityFiles* written, bool newOnly) {
    CityMeta resolved = meta;
    resolved.stationCount = network.map().stationCount();
    resolved.lineCount = static_cast<int>(network.lines().size());
    if (resolved.nearestX <= 0) {
        resolved.nearestX = defaultNearestX(resolved.stationCount);
    }
    CityFiles files{mapToJson(network.map()), stationsToJson(network.map(), resolved.nearestX),
                    networkToJson(network), manifestToJson(resolved)};
    if (!publishCityFiles(std::filesystem::u8path(directory), files, error, expected, newOnly)) return false;
    if (written) *written = std::move(files);
    // [L5] 本函数小结：序列化全部在内存完成，publishCityFiles 负责加锁、
    // 冲突检测与“manifest 最后提交”的原子发布；written 返回的文本与磁盘内容一致。
    return true;
}

// [L3] importLegacy：导入旧格式地图/线路到新的 Network。
// 参数：mapPath / linePath 为空表示跳过；network 输出；error 可选错误。
// 返回：两个加载都成功 true；任一失败 false。
// [L4] !path.empty() 先判断再调用，空路径表示调用方只想导入其中一种。
// [L4] io::loadMap 接收 network.map() 的可修改引用；io::loadLines 接收整个 Network。
bool importLegacy(const std::string& mapPath, const std::string& linePath, Network& network,
                  std::string* error) {
    if (!mapPath.empty() && !io::loadMap(mapPath, network.map(), error)) {
        return false;
    }
    if (!linePath.empty() && !io::loadLines(linePath, network, error)) {
        return false;
    }
    return true;
}

// [L5] 本文件小结：v5 城市包的“数据层”只关心 JSON 与内存对象之间的映射。
// 读路径先用 city_directory 的恢复逻辑拿到一致的四个文本，再逐个解析；
// 写路径先在内存生成四个文本，再交给 city_directory 按“数据文件 -> manifest”发布。
// 注意：这里不负责加锁，也不直接 fopen；这些都在 city_directory 与 city_file_lock 中。
}  // namespace v5
}  // namespace uc
