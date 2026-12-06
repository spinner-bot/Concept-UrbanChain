// ============================================================================
// [L1] 文件：tools/uc_sidecar.cpp
// 模块：集成层（sidecar · 协议适配层）
// 职责：把前端（Vue 工作台经 Tauri）发来的 JSON 请求翻译成对 CitySession /
//       Editor / 规划器 / 路由器 / v5 I/O 的 C++ 调用，再把结果序列化成 JSON
//       写回标准输出。它是前端与 C++ 核心之间唯一的长驻进程桥。
// 上游：Tauri 通过 stdin/stdout 与它通信；前端侧的请求/响应字段约定见
//       web/src/api/desktop.ts。
// 下游：core/network、nav/router、plan/facade、scene/scene_builder、
//       v5/city_session、v5/json、v5/city_io、v5/export_file、v5/package、
//       v5/recovery_drafts。
// 协议概览（JSON Lines：一行一个 JSON 对象，便于长驻进程流式读写）：
//   - 请求：{"id": 自增整数, "type": 请求类型, ...业务字段}
//   - 响应：{"id": 与请求相同的 id, "ok": true/false, ...}
//     成功时可带 scene / state / document / message / metrics / routes 等；
//     失败时带 error 字符串。前端靠 id 把响应匹配回对应请求。
//   - 请求类型：scene、document、snapshot、loadSnapshot、newCity、loadCity、
//     saveCity、saveConflictCopy、exportCommuteCsv、exportCuc5、importToLibrary、
//     importCuc5、importLegacy、planPreview、applyPreview、plan、preparePlan、
//     applyPlan、discardPlan、passengerConnectivity、stationReach、
//     measureCommutes、route、command，以及草稿相关的 listDrafts /
//     recoverDraft / discardDraft / discardActiveDraft、quit。
// 会话生命周期：
//   1) 进程启动，按命令行参数 --city / --map / --lines 载入初始文档；
//   2) 打印 {"ok":true,"ready":true} 作为握手，告诉 Tauri 可以发请求；
//   3) 循环读取 stdin 的每一行，处理一个请求，向 stdout 写一行响应；
//   4) 读到 quit 或 stdin 关闭（前端断开）时退出；下次由 Tauri 自动重启。
// 关键概念：
//   - CitySession 是唯一权威状态（城市元数据 + Editor + Network），长驻内存；
//   - 文档读写由 v5 负责，恢复草稿由 RecoveryDrafts 负责；
//   - 规划预览（previewLines）与计划提案（prepared）是短暂状态，
//     在编辑、替换文档或重新规划后立即作废，避免把过期数据应用到新文档。
// 相关文档：docs/答辩/注释规范.md · docs/答辩/软件架构说明书.html
//           · web/src/api/desktop.ts（前后端字段约定）
// ============================================================================

// [L4] <algorithm> 提供 std::transform；exportCommuteCsv 用它把扩展名转小写。
#include <algorithm>
// [L4] <chrono> 提供 steady_clock；启动时生成 sessionId，用于区分计划提案 token。
#include <chrono>
// [L4] <cmath> 提供 std::isfinite / std::floor；所有外部数字输入都要校验有限性与整数性。
#include <cmath>
// [L4] <limits> 提供 std::numeric_limits<int>::max()；防止 JSON 数字转 int 溢出。
#include <limits>
// [L4] <map> 提供 std::map；passengerConnectivity 按连通分量下标聚合并保持有序输出。
#include <map>
// [L4] <cstdio> 提供 std::snprintf；colorHex 把颜色格式化成 #RRGGBB。
#include <cstdio>
// [L4] <filesystem> 提供 std::filesystem::u8path；处理导入导出的文件路径与扩展名。
#include <filesystem>
// [L4] <iostream> 提供 std::cout / std::cin；sidecar 的 stdin/stdout 协议通道。
#include <iostream>
// [L4] <optional> 提供 std::optional；表示“可能没有”的提案、恢复警告、新增边数。
#include <optional>
// [L4] <string> 提供 std::string；JSON 字段、路径、错误信息的通用字符串类型。
#include <string>
// [L4] <utility> 提供 std::move；把大的数据结构搬进会话/响应，避免深拷贝。
#include <utility>

// [L4] core/network.h：Network 聚合 Map + Line，是 CitySession 内部持有的线网。
#include "core/network.h"
// [L4] nav/router.h：Router 提供候选路线、无路诊断与可达性查询。
#include "nav/router.h"
// [L4] plan/facade.h：runPlanning 的统一入口、PlanRequest / PlanOutcome / Metrics。
#include "plan/facade.h"
// [L4] scene/scene_builder.h：buildScene 把 Network 转成给前端 Canvas 的渲染快照。
#include "scene/scene_builder.h"
// [L4] scene/scene_json.h：sceneToJson 把 SceneSnapshot 序列化成协议 JSON 文本。
#include "scene/scene_json.h"
// [L4] v5/city_io.h：城市目录、cuc5 包、JSON 读写与 CityMeta 等 v5 数据语义。
#include "v5/city_io.h"
// [L4] v5/city_session.h：CitySession 封装 Editor、元数据与城市目录读写。
#include "v5/city_session.h"
// [L4] v5/json.h：JsonValue（本文件的通用 JSON 树）与 parseJson / jsonToString。
#include "v5/json.h"
// [L4] v5/export_file.h：writeExportFile 把 CSV 等导出内容安全写盘。
#include "v5/export_file.h"
// [L4] v5/package.h：writeCuc5File / readCuc5File，cuc5 包的读写。
#include "v5/package.h"
// [L4] v5/recovery_drafts.h：RecoveryDrafts 管理未保存编辑的崩溃恢复草稿。
#include "v5/recovery_drafts.h"

// [L4] 匿名命名空间：块内函数/类型只在本次编译单元可见（内部链接），
//      不会和别的 .cpp 里的同名符号冲突；本文件所有辅助函数都放这里。
//      注意 main 特意放在匿名命名空间之外，作为程序入口。
namespace {

// [L4] using 声明只是引入名字，不复制定义；让下面可以直接写 Index / Line / Network，
//      提高可读性，也表明这些类型来自 uc 命名空间。
using uc::Index;
using uc::Line;
using uc::Network;
using uc::v5::CityMeta;
using uc::v5::CitySession;
using uc::v5::JsonValue;

// [L3] colorHex：把 0xRRGGBB 整数转成前端使用的 "#rrggbb" 字符串。
// 参数：rgb 颜色值；只取低 24 位，忽略可能存在的透明通道高位。
// 返回：7 字符字符串（例如 "#2563eb"）。调用方：elementToJson、lineToJson。
// [L4] std::uint32_t 是固定 32 位无符号整数，颜色跨平台宽度稳定。
// [L4] rgb & 0xffffffu：位与掩码只保留低 24 位（R、G、B），把高位清零。
// [L4] snprintf 写入栈上的 char buffer[8]，8 字节刚好容纳 "#"+6 位十六进制+结束符；
//      sizeof(buffer) 让函数知道上限，避免写越界。
std::string colorHex(std::uint32_t rgb) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xffffffu);
    return buffer;
}

// [L3] parseColor：把前端传来的 "#rrggbb" 解析成 0xRRGGBB。
// 参数：text 颜色文本；out 输出参数，成功时写入解析结果。
// 返回：格式合法返回 true；否则 false，且不修改 *out。
// 调用方：elementFromJson、setElement、addLine、createLine、setLineColor。
// [L4] out 是输出参数指针：调用方传入自己的变量地址，函数通过 *out 写回结果。
//      用指针而不是引用，是为了让“可能失败、失败时不写”的语义更醒目；
//      调用方必须保证 out 非空（本函数内部没有判空，因为所有调用点都传了有效地址）。
// [L4] std::size_t i 是无符号下标类型；与 text.size() 同类型比较，避免有符号/无符号警告。
// [L4] static_cast<std::uint32_t>(digit) 显式把非负的 int 半字节转成无符号再累加。
// [L4] value = value * 16 + digit：每读一位十六进制就把已有值左移 4 位（乘 16）再拼接。
bool parseColor(const std::string& text, std::uint32_t* out) {
    // [L4] 长度必须正好 7（"#" + 6 位），否则直接拒绝，后面的 text[0] 也因此安全。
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
        } else {
            return false;
        }
        value = value * 16 + static_cast<std::uint32_t>(digit);
    }
    // [L4] 解引用 out 写回；只有在全部字符合法后才会执行到这里。
    *out = value;
    return true;
}

// [L3] field：在 JSON 对象里查找一个字段。
// 返回：找到时返回指向字段值的指针；找不到返回 nullptr。
// 调用方拿到指针后必须先判空再解引用。见 elementFromJson 中的 null 检查。
// [L4] const JsonValue* 是指向只读 JSON 值的指针；nullptr 表示“字段不存在”，
//      这是本文件统一区分“缺失”与“值为 0/空串”的方式。
const JsonValue* field(const JsonValue& value, const char* key) { return value.find(key); }

// [L3] numberField：读取数字字段，缺失或类型不符时返回 fallback。
// 参数：value 请求对象；key 字段名（const char* 是 C 风格字符串字面量，不拷贝）；
//       fallback 默认值。返回 double。调用方遍布所有请求处理分支。
// [L4] const JsonValue& 是只读引用：不复制整棵 JSON 树，也不会修改请求。
// [L4] 三目表达式 ?: 在“找到”与“没找到”两条路径间选择；found 非空才解引用。
double numberField(const JsonValue& value, const char* key, double fallback) {
    const JsonValue* found = value.find(key);
    return found != nullptr ? found->numberOr(fallback) : fallback;
}

// [L3] intField：读取整数字段，内部先按 double 读再截断。
// [L4] 显式 static_cast<int> 和 static_cast<double> 表明有意的类型转换：
//      先保证 fallback 以 double 传给 numberField，再把结果转回 int。
//      注意：这不做“是否整数”校验；需要严格校验时用 readNonNegativeInt。
int intField(const JsonValue& value, const char* key, int fallback) {
    return static_cast<int>(numberField(value, key, static_cast<double>(fallback)));
}

// [L3] stringField：读取字符串字段，缺失或类型不符时返回 fallback。
// [L4] fallback 是 const std::string&（只读引用），避免每次调用都拷贝默认值；
//      返回 std::string 是值，调用方拿到的是一份独立副本。
std::string stringField(const JsonValue& value, const char* key, const std::string& fallback) {
    const JsonValue* found = value.find(key);
    return found != nullptr ? found->stringOr(fallback) : fallback;
}

// [L3] boolField：读取布尔字段，缺失或类型不符时返回 fallback。
bool boolField(const JsonValue& value, const char* key, bool fallback) {
    const JsonValue* found = value.find(key);
    return found != nullptr ? found->boolOr(fallback) : fallback;
}

// [L3] elementFromJson：把前端的一个背景要素 JSON 解析成 BackgroundFeature。
// 请求来源：command 的 addElement / replaceElement 分支里的 "element" 对象，
//          字段与 web/src/api/desktop.ts 的 ElementMeta 对应。
// 参数：value 要素 JSON；element 输出参数，成功时写入解析结果；error 可选错误输出。
// 返回：成功 true；失败 false，并在 error 非空时写入原因。
// 语义：缺省字段采用与前端一致的默认值（type=region、geometry=polyline、
//       visible=true、locked=false 等），但 points 为空视为非法。
// [L4] element / error 都是输出参数指针；函数内部先判空，允许调用方不关心错误原因。
bool elementFromJson(const JsonValue& value, uc::BackgroundFeature* element,
                     std::string* error) {
    // [L4] 防御性判空：解引用空指针会崩溃，所以先检查。
    if (element == nullptr) {
        return false;
    }
    // [L4] 先解析到局部变量 parsed，全部成功后才整体写回 *element；
    //      这样失败时不会留下“改了一半”的对象。
    uc::BackgroundFeature parsed;
    parsed.labelFont = uc::v5::readLabelFont(value);
    parsed.id = stringField(value, "id", "");
    parsed.name = stringField(value, "name", "");
    parsed.preset = stringField(value, "preset", "");
    const std::string type = stringField(value, "type", "region");
    // [L4] parseBackgroundKind 第二个参数是输出指针；只有 type 无法识别时才退回到 preset。
    if (!uc::parseBackgroundKind(type, &parsed.kind) && !parsed.preset.empty()) {
        uc::parseBackgroundKind(parsed.preset, &parsed.kind);
    }
    const std::string geometry = stringField(value, "geometry", "polyline");
    // [L4] 协议用字符串表达几何类别；这里只有 polygon 映射为“闭合”。
    parsed.closed = geometry == "polygon";
    parsed.layer = intField(value, "layer", 0);
    parsed.level = intField(value, "level", 0);
    parsed.visible = boolField(value, "visible", true);
    parsed.locked = boolField(value, "locked", false);
    const std::string color = stringField(value, "color", "");
    if (!color.empty()) {
        std::uint32_t rgb = 0;
        // [L4] 颜色解析失败（如格式错）时不报错，只是保留 hasColor=false。
        if (parseColor(color, &rgb)) {
            parsed.hasColor = true;
            parsed.color = rgb;
        }
    }
    parsed.width = numberField(value, "width", 0.0);
    const JsonValue* points = field(value, "points");
    // [L4] 先判空指针再调用成员函数；points->isArray() 确认它是数组。
    if (points != nullptr && points->isArray()) {
        for (std::size_t i = 0; i < points->array.size(); ++i) {
            // [L4] array 存放的是 JsonValue*；*points->array[i] 解引用得到只读元素引用。
            const JsonValue& pair = *points->array[i];
            // [L4] 每个点是 [x, y] 数组；至少 2 个数字才接受，多余的忽略。
            if (pair.isArray() && pair.array.size() >= 2) {
                // [L4] Vec2{...} 是聚合初始化：按成员顺序给 x、y 赋值。
                parsed.points.push_back(uc::Vec2{pair.array[0]->numberOr(0.0),
                                                 pair.array[1]->numberOr(0.0)});
            }
        }
    }
    const JsonValue* widths = field(value, "widths");
    // [L4] 变宽折线的逐点宽度；缺失时用整条线的 width 作为默认值。
    if (widths != nullptr && widths->isArray()) {
        for (std::size_t i = 0; i < widths->array.size(); ++i) {
            parsed.widths.push_back(widths->array[i]->numberOr(parsed.width));
        }
    }
    // [L4] 没有点就无法绘制，也无法编辑顶点，因此作为硬性校验失败返回。
    if (parsed.points.empty()) {
        if (error != nullptr) {
            *error = "element has no points";
        }
        return false;
    }
    // [L4] 地点（Place）在语义上是一个点，即使前端误传 polygon 也强制不闭合。
    if (parsed.kind == uc::BackgroundKind::Place) {
        parsed.closed = false;
    }
    // [L4] static_cast<BackgroundFeature&&> 把局部变量转成右值引用，
    //      让上层通过移动赋值“搬走”points / widths 数组，避免深拷贝。
    *element = static_cast<uc::BackgroundFeature&&>(parsed);
    // [L5] 本函数小结：只负责 JSON -> BackgroundFeature 的解析与基本校验，
    // 不接触 Editor；解析失败时调用方负责把 error 写进失败响应。
    return true;
}

// [L3] elementToJson：把 BackgroundFeature 序列化成前端 ElementMeta 形状的 JSON。
// 参数：element 只读引用，不修改对象。返回：新建的 JSON 对象。
// 调用方：documentJson 遍历背景要素时逐个调用。
// 与 elementFromJson 互为逆操作；字段名必须与 web/src/api/desktop.ts 保持一致。
// [L4] 返回值 JsonValue 按值返回；现代编译器会做返回值优化（RVO），不产生多余拷贝。
JsonValue elementToJson(const uc::BackgroundFeature& element) {
    JsonValue value = JsonValue::makeObject();
    value.set("id", JsonValue::makeString(element.id));
    value.set("name", JsonValue::makeString(element.name));
    value.set("preset", JsonValue::makeString(element.preset));
    value.set("type", JsonValue::makeString(uc::backgroundKindName(element.kind)));
    // [L4] geometry 是从内部状态反推出来的“展示类别”，优先级：点 > 多边形 > 变宽折线 > 普通折线。
    //      const char* 指向字符串字面量，只读，不需要释放。
    const char* geometry = "polyline";
    if (element.kind == uc::BackgroundKind::Place || element.points.size() == 1) {
        geometry = "point";
    } else if (element.closed) {
        geometry = "polygon";
    } else if (!element.widths.empty()) {
        geometry = "variable-width-polyline";
    }
    value.set("geometry", JsonValue::makeString(geometry));
    value.set("layer", JsonValue::makeNumber(element.layer));
    value.set("level", JsonValue::makeNumber(element.level));
    value.set("visible", JsonValue::makeBool(element.visible));
    value.set("locked", JsonValue::makeBool(element.locked));
    // [L4] points.size() 返回 std::size_t，而 JSON 数字是 double，需显式转换。
    value.set("pointCount", JsonValue::makeNumber(static_cast<double>(element.points.size())));
    uc::v5::writeLabelFont(value, element.labelFont);
    // [L4] 只有 hasColor 为真时才输出 color，前端据此区分“未设色”和“黑色”。
    if (element.hasColor) {
        value.set("color", JsonValue::makeString(colorHex(element.color)));
    }
    if (element.width > 0.0) {
        value.set("width", JsonValue::makeNumber(element.width));
    }
    JsonValue points = JsonValue::makeArray();
    for (std::size_t i = 0; i < element.points.size(); ++i) {
        JsonValue pair = JsonValue::makeArray();
        pair.push(JsonValue::makeNumber(element.points[i].x));
        pair.push(JsonValue::makeNumber(element.points[i].y));
        points.push(pair);
    }
    value.set("points", points);
    // [L5] 本函数只做序列化，不做校验；points 原样输出（可能为空，但写入前已被 elementFromJson 拒绝）。
    return value;
}

// [L3] passengerConnectivity：统计“乘客可换乘连通分量”，供前端展示线网可达性。
// 请求来源：type=passengerConnectivity；响应字段连通性结构见 desktop.ts 的
//           PassengerConnectivity（groups 与 unserved）。
// 参数：network 当前线网，只读。返回：{groups:[{stations,lines}], unserved:[id]}。
// 语义：把能够互相换乘的站点归为一组，并记录每组涉及的线路；
//       不属于任何可用线路的站点进入 unserved。
// [L2] Group：仅在本函数内部使用的聚合结构（struct 默认 public）。
//       stations 存站点 ID 字符串数组，lines 存线路下标数组；
//       由 groups 容器拥有，函数结束自动释放。
// [L4] 成员带默认初始化 = JsonValue::makeArray()，避免未初始化就使用。
JsonValue passengerConnectivity(const Network& network) {
    struct Group {
        JsonValue stations = JsonValue::makeArray();
        JsonValue lines = JsonValue::makeArray();
    };
    // [L4] 模板实例化：passengerComponents 返回 DynamicArray<Index>；
    //      auto 让编译器推导具体类型，这里不需要手写长类型名。
    const auto components = uc::passengerComponents(network);
    // [L4] std::map<Index, Group> 按分量下标有序保存分组，输出稳定、便于测试比对。
    std::map<Index, Group> groups;
    JsonValue unserved = JsonValue::makeArray();
    for (Index i = 0; i < network.map().stationCount(); ++i) {
        // [L4] 三目表达式返回引用：要么是 unserved，要么是某个 Group 的 stations；
        //      auto& 绑定到该引用，后续 push 会直接修改容器里的对象（不会拷贝）。
        // [L4] groups[components[i]] 用 operator[]，键不存在时会默认构造一个 Group。
        auto& members = components[i] == uc::kInvalidIndex ? unserved : groups[components[i]].stations;
        members.push(JsonValue::makeString(network.map().station(i).id));
    }
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        // [L4] const auto& 只读引用，避免复制每条线路。
        const auto& line = network.lines()[i];
        if (line.stationCount() >= 2) {
            // [L4] front() 取首站；groups.at() 在下标不存在时抛异常。正常数据下
            //      上一轮已为该分量建组；若首站未服务则这里会抛异常（现有实现的行为）。
            groups.at(components[line.stations().front()]).lines.push(JsonValue::makeNumber(i));
        }
    }
    JsonValue rows = JsonValue::makeArray();
    // [L4] auto& entry 遍历 map 的键值对；entry.second 是 Group。
    for (auto& entry : groups) {
        JsonValue row = JsonValue::makeObject();
        // [L4] std::move 把 Group 里的 JsonValue 数组“搬进”响应行，避免深拷贝；
        //      entry 之后不会再被使用。
        row.set("stations", std::move(entry.second.stations));
        row.set("lines", std::move(entry.second.lines));
        rows.push(std::move(row));
    }
    JsonValue report = JsonValue::makeObject();
    report.set("groups", std::move(rows));
    report.set("unserved", std::move(unserved));
    // [L5] 本函数小结：只读取线网，不修改任何状态；输出顺序由 std::map 保证稳定。
    return report;
}

// [L3] stationToJson：把地图里第 index 个站点序列化成前端 StationMeta。
// 参数：network 提供地图；index 是 Map 内的站点数组下标（不是站点 ID）。
// 返回：站点 JSON；creationId 只有在非空时才输出（与前端可选字段一致）。
// 调用方：documentJson 按站遍历。
JsonValue stationToJson(const Network& network, Index index) {
    // [L4] const Station& 只读引用，避免复制站点结构体。
    const uc::Station& station = network.map().station(index);
    JsonValue value = JsonValue::makeObject();
    value.set("index", JsonValue::makeNumber(index));
    value.set("id", JsonValue::makeString(station.id));
    // [L4] creationId 是“创建时生成、之后不变”的稳定标识，前端用它配合 index
    //      判断站点是否被替换；为空时省略该字段。
    if (!station.creationId.empty()) value.set("creationId", JsonValue::makeString(station.creationId));
    value.set("name", JsonValue::makeString(station.name));
    value.set("x", JsonValue::makeNumber(station.position.x));
    value.set("y", JsonValue::makeNumber(station.position.y));
    uc::v5::writeLabelFont(value, station.labelFont);
    return value;
}

// [L3] lineToJson：把第 index 条线路序列化成前端 LineMeta。
// 参数：network 提供线路与地图；index 是线路数组下标。
// 返回：包含 stops / segmentRunSec / dwellSec / headway 的 JSON。
// 调用方：documentJson 按线路遍历。
JsonValue lineToJson(const Network& network, int index) {
    // [L4] int 下标转 std::size_t 再索引，显式 static_cast 消除有符号/无符号警告；
    //      调用方保证 index 非负且在范围内。
    const Line& line = network.lines()[static_cast<std::size_t>(index)];
    JsonValue value = JsonValue::makeObject();
    value.set("index", JsonValue::makeNumber(index));
    value.set("id", JsonValue::makeNumber(line.id()));
    value.set("name", JsonValue::makeString(line.name()));
    value.set("color", JsonValue::makeString(colorHex(line.color())));
    JsonValue stops = JsonValue::makeArray();
    for (std::size_t i = 0; i < line.stations().size(); ++i) {
        const Index station = line.stations()[i];
        JsonValue stop = JsonValue::makeObject();
        // [L4] 注意区分：index 是线路内部第 i 站的“地图下标”，i 才是停靠顺序。
        stop.set("index", JsonValue::makeNumber(station));
        // [L4] const auto&：站记录只读引用，不复制。
        const auto& record = network.map().station(station);
        stop.set("id", JsonValue::makeString(record.id));
        if (!record.creationId.empty()) stop.set("creationId", JsonValue::makeString(record.creationId));
        stop.set("name", JsonValue::makeString(record.name));
        stops.push(stop);
    }
    value.set("stops", stops);
    // [L4] 运营字段由 v5 的辅助函数统一序列化，保证与保存到磁盘的格式一致。
    value.set("segmentRunSec", uc::v5::segmentRunTimesToJson(line.ops().segmentRunSec));
    value.set("dwellSec", JsonValue::makeNumber(line.ops().dwellSec));
    value.set("headway", uc::v5::headwayToJson(line.ops().headway));
    // [L4] headwaySec 是“首段发车间隔”的便捷字段，供旧界面快速展示；
    //      空 headway 时不输出，避免访问 [0] 越界。
    if (!line.ops().headway.empty()) {
        value.set("headwaySec", JsonValue::makeNumber(line.ops().headway[0].headwaySec));
    }
    return value;
}

// [L3] planningRequest：从请求 JSON 收集规划参数，缺失字段使用默认值。
// 参数：request 请求对象；defaultSpeed 速度档位名（planPreview 用 "fast"，
//       plan/preparePlan 用 "balanced"）。返回：PlanRequest 值对象。
// 调用方：planPreview、plan、preparePlan。
uc::plan::PlanRequest planningRequest(const JsonValue& request, const char* defaultSpeed) {
    uc::plan::PlanRequest planRequest;
    planRequest.maxLines = intField(request, "maxLines", 12);
    planRequest.clusters = intField(request, "clusters", 1);
    planRequest.seed = intField(request, "seed", 1);
    // [L4] defaultSpeed 是 const char*，stringField 的 fallback 参数是 const std::string&，
    //      这里会隐式构造一个临时 std::string；它只在本语句内有效。
    planRequest.speed = stringField(request, "speed", defaultSpeed);
    planRequest.minLineStations = intField(request, "minLineStations", 2);
    planRequest.localSearch = boolField(request, "localSearch", true);
    planRequest.corridorCandidates = boolField(request, "corridorCandidates", true);
    planRequest.minCoverage = numberField(request, "minCoverage", 0.8);
    // [L5] 本函数只做“读取默认值”，不做合法性校验；规划器内部会再次检查范围。
    return planRequest;
}

// [L3] planningMetrics：把一次规划的结果指标序列化成前端 PlanMetrics。
// 参数：outcome 规划结果，只读。返回：指标 JSON。
// 字段名与 web/src/api/desktop.ts 的 PlanMetrics 一一对应。
JsonValue planningMetrics(const uc::plan::PlanOutcome& outcome) {
    JsonValue metrics = JsonValue::makeObject();
    // [L4] size() 是无符号 std::size_t，转 double 以匹配 JSON 数字。
    metrics.set("lines", JsonValue::makeNumber(static_cast<double>(outcome.lines.size())));
    metrics.set("coveredStations",
                JsonValue::makeNumber(outcome.metrics.coveredStations));
    metrics.set("r1", JsonValue::makeNumber(outcome.metrics.r1));
    metrics.set("r2", JsonValue::makeNumber(outcome.metrics.r2));
    metrics.set("r3", JsonValue::makeNumber(outcome.metrics.r3));
    metrics.set("r4", JsonValue::makeNumber(outcome.metrics.r4));
    metrics.set("r5", JsonValue::makeNumber(outcome.metrics.r5));
    metrics.set("r6", JsonValue::makeNumber(outcome.metrics.r6));
    metrics.set("elapsedMs", JsonValue::makeNumber(static_cast<double>(outcome.elapsedMs)));
    metrics.set("steps", JsonValue::makeNumber(outcome.steps));
    metrics.set("localMoves", JsonValue::makeNumber(outcome.localMoves));
    metrics.set("score", JsonValue::makeNumber(outcome.score));
    return metrics;
}

// [L3] comparisonMetrics：把“现有线网 vs 规划线网”的对照指标序列化。
// 参数：metrics 规划器给出的统计结果。返回：ComparedNetwork JSON。
// [L4] travelSec 只有在存在可达站点对时才给数值，否则输出 JSON null；
//      三目运算符两个分支类型都是 JsonValue，因此可以统一返回。
JsonValue comparisonMetrics(const uc::plan::Metrics& metrics) {
    JsonValue value = JsonValue::makeObject();
    value.set("lineCount", JsonValue::makeNumber(metrics.lineCount));
    value.set("coveredStations", JsonValue::makeNumber(metrics.coveredStations));
    value.set("buildCost", JsonValue::makeNumber(metrics.r2));
    value.set("unreachablePairs", JsonValue::makeNumber(metrics.unreachablePairs));
    value.set("travelSec", metrics.reachablePairs > 0 ? JsonValue::makeNumber(metrics.r3)
                                                      : JsonValue::null());
    return value;
}

// ---------------------------------------------------------------------------
// [L2] PreparedPlan：preparePlan 生成、等待用户确认后才应用的计划提案。
// 成员：
//   token  一次性提案 ID，形如 "<sessionId>-<序号>"；前端回传同一个 token
//          才能 applyPlan，防止把旧提案应用到已经变化的文档上。
//   lines  提案生成的线路数组；由本结构拥有，applyPlan 时移动进 Editor。
// 生命周期：仅在 main 的 std::optional<PreparedPlan> prepared 中保存；
//           编辑 / 替换文档 / 重新规划 / 应用或丢弃后立即 reset，变成空。
// 所有权：preparePlan 用 PreparedPlan{token, std::move(outcome.lines)} 构造。
// ---------------------------------------------------------------------------
struct PreparedPlan {
    std::string token;
    uc::DynamicArray<Line> lines;
};

// [L3] documentJson：把当前城市完整序列化成前端 CityDocument。
// 参数：session 只读；包含背景要素、站点、线路、换乘时间。
// 返回：{elements, stations, lines, defaultTransferSec, transfers}。
// 调用方：Responder::ok（includeDocument 为真时）、route、plan 等。
// [L4] const CitySession& 只读引用；本函数不修改会话。
JsonValue documentJson(const CitySession& session) {
    const Network& network = session.network();
    JsonValue doc = JsonValue::makeObject();
    JsonValue elements = JsonValue::makeArray();
    for (std::size_t i = 0; i < network.map().backgroundFeatures().size(); ++i) {
        JsonValue item = elementToJson(network.map().backgroundFeatures()[i]);
        // [L4] 下标 i 是 std::size_t，转 double 写进 JSON；前端拿它做数组定位。
        item.set("index", JsonValue::makeNumber(static_cast<double>(i)));
        elements.push(item);
    }
    doc.set("elements", elements);

    JsonValue stations = JsonValue::makeArray();
    // [L4] Index 是 core 里的 int 别名；stationCount() 返回 int，循环无需转换。
    for (Index i = 0; i < network.map().stationCount(); ++i) {
        stations.push(stationToJson(network, i));
    }
    doc.set("stations", stations);

    JsonValue lines = JsonValue::makeArray();
    for (std::size_t i = 0; i < network.lines().size(); ++i) {
        // [L4] lineToJson 形参是 int，这里把 std::size_t 显式转回 int。
        lines.push(lineToJson(network, static_cast<int>(i)));
    }
    doc.set("lines", lines);
    doc.set("defaultTransferSec", JsonValue::makeNumber(uc::kDefaultTransferSeconds));
    doc.set("transfers", uc::v5::transfersToJson(network));
    // [L5] 本函数小结：一次输出完整可编辑文档，但不包含渲染快照（scene 单独提供）。
    return doc;
}

// [L3] metaJson：把 CityMeta 序列化成前端 CityMeta。
// 参数：meta 只读引用。返回：元数据 JSON。
// 调用方：stateJson，以及快照/状态响应。
JsonValue metaJson(const CityMeta& meta) {
    JsonValue value = JsonValue::makeObject();
    value.set("id", JsonValue::makeString(meta.id));
    value.set("name", JsonValue::makeString(meta.name));
    value.set("stationCount", JsonValue::makeNumber(meta.stationCount));
    value.set("lineCount", JsonValue::makeNumber(meta.lineCount));
    value.set("nearestX", JsonValue::makeNumber(meta.nearestX));
    value.set("sourceMap", JsonValue::makeString(meta.sourceMap));
    value.set("sourceLines", JsonValue::makeString(meta.sourceLines));
    value.set("thumbnail", JsonValue::makeString(meta.thumbnail));
    value.set("createdAt", JsonValue::makeString(meta.createdAt));
    return value;
}

// [L3] snapshotJson：生成可传输、可恢复的内存快照。
// 参数：session 只读。返回：manifest / map / stations / network 四个字段，
//       每个字段的值本身又是一段 JSON 文本字符串（与磁盘文件格式一致）。
// 调用方：type=snapshot 请求；loadSnapshot 用这些字符串反向恢复。
// [L4] 这里刻意把各部分序列化成 string 再包进对象，而不是嵌套对象：
//      这样快照能原样复用 v5 的磁盘读写函数，减少一套格式定义。
JsonValue snapshotJson(const CitySession& session) {
    JsonValue snap = JsonValue::makeObject();
    snap.set("manifest", JsonValue::makeString(uc::v5::manifestToJson(session.meta())));
    snap.set("map", JsonValue::makeString(uc::v5::mapToJson(session.network().map())));
    snap.set("stations", JsonValue::makeString(uc::v5::stationsToJson(
                               session.network().map(), session.nearestX())));
    snap.set("network", JsonValue::makeString(uc::v5::networkToJson(session.network())));
    return snap;
}

// [L3] stateJson：生成前端 WorkspaceState，描述“当前工作区是什么样的”。
// 参数：session 只读。返回：元数据、nearestX、脏标记、撤销/重做可用性、
//       站点/线路/边/要素数量。
// 调用方：几乎每个成功或失败响应都会带上 state，让界面同步按钮状态。
JsonValue stateJson(const CitySession& session) {
    const Network& network = session.network();
    JsonValue state = JsonValue::makeObject();
    state.set("meta", metaJson(session.meta()));
    state.set("nearestX", JsonValue::makeNumber(session.nearestX()));
    state.set("dirty", JsonValue::makeBool(session.isDirty()));
    // [L4] editor() 返回 Editor&；canUndo/canRedo 是 const 成员函数，只查询不改状态。
    state.set("canUndo", JsonValue::makeBool(session.editor().canUndo()));
    state.set("canRedo", JsonValue::makeBool(session.editor().canRedo()));
    state.set("stationCount", JsonValue::makeNumber(network.map().stationCount()));
    state.set("lineCount", JsonValue::makeNumber(static_cast<double>(network.lines().size())));
    state.set("edgeCount", JsonValue::makeNumber(static_cast<double>(network.map().edges().size())));
    state.set(
        "elementCount",
        JsonValue::makeNumber(static_cast<double>(network.map().backgroundFeatures().size())));
    // [L5] 本函数小结：只读快照，不触发任何计算；前端据此判断“保存/撤销”按钮是否可点。
    return state;
}

// [L3] networkSceneJson：把线网构建成渲染快照并转成 JSON 对象。
// 参数：network 只读。返回：SceneSnapshot 对应的 JSON 对象；解析失败返回空对象。
// 调用方：sceneJson、planPreview（预览线网）。
// [L4] 这里先 sceneToJson 得到文本，再用 parseJson 转回 JsonValue，
//      属于“序列化 -> 反序列化”的往返：复用 scene 模块已有的 JSON 生成逻辑，
//      代价是一次额外解析，但避免 sidecar 再复制一套场景字段映射。
JsonValue networkSceneJson(const Network& network) {
    const uc::scene::SceneSnapshot snapshot = uc::scene::buildScene(network);
    uc::v5::JsonValue parsed;
    std::string error;
    const std::string text = uc::scene::sceneToJson(snapshot);
    if (!uc::v5::parseJson(text, &parsed, &error)) {
        return uc::v5::JsonValue::makeObject();
    }
    // [L4] static_cast<JsonValue&&> 把局部 parsed 转成右值，触发移动构造返回，
    //      避免复制整棵场景 JSON 树。
    // [L5] 本函数小结：渲染快照的唯一来源是 scene 模块；解析失败时返回空对象，
    // 前端会得到空场景而不是进程崩溃。
    return uc::v5::JsonValue(static_cast<uc::v5::JsonValue&&>(parsed));
}

// [L3] sceneJson：取会话当前线网的渲染快照。等价于 networkSceneJson(session.network())。
JsonValue sceneJson(const CitySession& session) {
    return networkSceneJson(session.network());
}

// [L3] noRouteCode：把内部“无路原因”枚举翻译成前端协议字符串。
// 参数：reason 枚举值。返回：常量字符串；未知原因返回 "unknown"。
// 调用方：measureCommutes、route 的无路诊断。
// [L4] const char* 返回的是字符串字面量，生命周期贯穿整个程序，调用方不需要释放。
// [L4] using Reason = ... 是类型别名，让 switch 更短；case 必须覆盖所有枚举值，
//      default 兜底防止将来新增枚举时漏掉。
const char* noRouteCode(uc::NoRouteReason reason) {
    using Reason = uc::NoRouteReason;
    switch (reason) {
        case Reason::SameStation: return "sameStation";
        case Reason::BothUnserved: return "bothUnserved";
        case Reason::OriginUnserved: return "originUnserved";
        case Reason::DestinationUnserved: return "destinationUnserved";
        case Reason::Disconnected: return "disconnected";
        case Reason::OriginClosed: return "originClosed";
        case Reason::NoTimedJourney: return "noTimedJourney";
        default: return "unknown";
    }
}

// [L3] measureCommutes：批量测量多组通勤（出发站 -> 目的站，指定出发时刻）。
// 请求来源：type=measureCommutes，字段 journeys 是数组，每行含
//           fromId / toId / departSec / fromCreationId / toCreationId。
// 参数：network 只读线网；journeys 请求里的数组（可能为空指针）；
//       results 输出参数，逐行追加测量结果。
// 返回：全部输入合法且处理完成返回 true；任何一行非法整体返回 false。
// 副作用：向 results push 结果；不修改线网。
// [L4] journeys 是 JsonValue*（可能为 nullptr），先判空再解引用；
//      results 是 JsonValue&（引用），调用方保证对象有效，函数直接写入。
// Every row sees the same in-memory network and the same fastest candidate as route.
bool measureCommutes(const Network& network, const JsonValue* journeys, JsonValue& results) {
    if (!journeys || !journeys->isArray()) return false;
    // [L4] const auto&：map 是 network 内部地图的只读别名，不复制。
    const auto& map = network.map();
    uc::Router router;
    for (std::size_t i = 0; i < journeys->array.size(); ++i) {
        const auto& row = *journeys->array[i];
        const auto fromId = stringField(row, "fromId", "");
        const auto toId = stringField(row, "toId", "");
        const double time = numberField(row, "departSec", -1.0);
        // [L4] 统一校验：出发/到达站不能为空；时间必须是 [0, 86400) 内的整数秒。
        //      isfinite 排除 NaN/Inf；floor(time) != time 拒绝小数秒；
        //      86400 是一天的秒数，出发时间必须落在一天之内。
        if (fromId.empty() || toId.empty() || !std::isfinite(time) || time < 0 ||
            time >= 86400 || std::floor(time) != time) return false;

        const Index from = map.findStation(fromId);
        const Index to = map.findStation(toId);
        JsonValue result = JsonValue::makeObject();
        // [L4] creationId 校验：站点下标可能因编辑而指向另一个新建站点，
        //      所以除了 id 还要核对创建标识，避免把结果算到“冒名顶替”的站上。
        if (from == uc::kInvalidIndex || to == uc::kInvalidIndex ||
            map.station(from).creationId != stringField(row, "fromCreationId", "") ||
            map.station(to).creationId != stringField(row, "toCreationId", "")) {
            result.set("status", JsonValue::makeString("stationMissing"));
        } else {
            // [L4] 只取 1 条最快候选；候选为空时用 diagnoseNoRoute 解释原因。
            const auto candidates = router.findCandidates(network, from, to, time, 1);
            if (candidates.empty()) {
                result.set("status", JsonValue::makeString(noRouteCode(
                    router.diagnoseNoRoute(network, from, to, time).reason)));
            } else {
                const auto& best = candidates[0];
                result.set("status", JsonValue::makeString("available"));
                result.set("totalSec", JsonValue::makeNumber(best.totalSec));
                // [L4] 等待时间 = 总时间 - 乘车时间 - 步行时间；用 max(0.0, ...) 防止
                //      浮点误差导致出现微小负数。
                result.set("waitSec", JsonValue::makeNumber(std::max(0.0, best.totalSec - best.rideSec - best.walkSec)));
                result.set("walkSec", JsonValue::makeNumber(best.walkSec));
                result.set("transfers", JsonValue::makeNumber(best.journey.transfers));
                JsonValue lines = JsonValue::makeArray();
                for (std::size_t leg = 0; leg < best.journey.legs.size(); ++leg) {
                    // [L4] network.line(下标) 返回 Line*（可能为空）；
                    //      这里直接用 ->name() 解引用，依赖合法候选保证该线路存在。
                    lines.push(JsonValue::makeString(network.line(best.journey.legs[leg].line)->name()));
                }
                result.set("lines", std::move(lines));
            }
        }
        results.push(std::move(result));
    }
    // [L5] 本函数小结：把“逐条通勤测量”做成一次批量请求，像表格一样逐行返回
    // available / stationMissing / 各种无路原因；任一行格式错误就整体拒绝，
    // 前端据此提示用户修正输入表。
    return true;
}

// ---------------------------------------------------------------------------
// [L2] Responder：一次请求的响应构造器，保证成功/失败响应格式统一。
// 成员：
//   id_       请求 id，原样写回响应，前端据此匹配请求（见 desktop.ts 的 request）。
//   session_  当前会话的只读引用；响应里的 scene/state/document 都从它生成。
// 所有权：id_ 是值；session_ 是引用（不拥有会话），会话生命周期长于本对象。
// 生命周期：main 每处理一行请求就在栈上创建一个 Responder，处理完即销毁。
// 用法：成功调用 ok()，失败调用 fail()；两者都立即向 stdout 写一行 JSON。
// ---------------------------------------------------------------------------
class Responder {
public:
    // [L3] 构造函数：绑定请求 id 与会话。
    // [L4] 成员初始化列表初始化 const 引用成员 session_（引用成员必须这样初始化）。
    Responder(int id, const CitySession& session) : id_(id), session_(session) {}

    // [L3] ok：输出成功响应。
    // 参数：message 可选的提示文本；includeDocument 是否附带完整文档；
    //       includeScene 是否附带渲染快照（默认 true）；recoveryWarning 草稿恢复提示；
    //       addedEdges 本次操作新增的边数（setNearestX 用）。
    // 返回：无。副作用：向 std::cout 写一行 JSON（以换行结尾并 flush）。
    // [L4] 后三个参数用 std::optional：调用方可以完全不传，内部用 if(...) 判断“有没有值”。
    //      *recoveryWarning / *addedEdges 解引用 optional，取到里面的实际值。
    // [L4] std::endl 除了写 '\n' 还会 flush 缓冲区，保证前端尽快读到完整一行；
    //      JSON Lines 协议依赖“一行一个响应”，不能只写 '\n' 却不刷新。
    void ok(const std::string& message, bool includeDocument, bool includeScene = true,
            const std::optional<std::string>& recoveryWarning = std::nullopt,
            std::optional<int> addedEdges = std::nullopt) {
        JsonValue root = JsonValue::makeObject();
        root.set("id", JsonValue::makeNumber(id_));
        root.set("ok", JsonValue::makeBool(true));
        if (!message.empty()) {
            root.set("message", JsonValue::makeString(message));
        }
        if (recoveryWarning) root.set("recoveryWarning", JsonValue::makeString(*recoveryWarning));
        if (addedEdges) root.set("addedEdges", JsonValue::makeNumber(*addedEdges));
        // [L4] includeScene 为假时省略 scene，减少导出类请求的响应体积。
        if (includeScene) root.set("scene", sceneJson(session_));
        root.set("state", stateJson(session_));
        if (includeDocument) {
            root.set("document", documentJson(session_));
        }
        std::cout << uc::v5::jsonToString(root) << std::endl;
    }

    // [L3] fail：输出失败响应。
    // 参数：message 错误原因（写入 error 字段）。返回：无。
    // 副作用：写 stdout；失败响应也带 state，让前端刷新工作区状态。
    void fail(const std::string& message) {
        JsonValue root = JsonValue::makeObject();
        root.set("id", JsonValue::makeNumber(id_));
        root.set("ok", JsonValue::makeBool(false));
        root.set("error", JsonValue::makeString(message));
        root.set("state", stateJson(session_));
        std::cout << uc::v5::jsonToString(root) << std::endl;
    }

private:
    int id_;
    // [L4] const CitySession&：只读引用成员，本类不拥有会话，也不允许通过它改会话。
    const CitySession& session_;
    // [L5] 本类小结：把“写响应”集中在一处，避免每个请求分支各自拼 JSON 导致字段遗漏；
    // 响应字段与 desktop.ts 的 SidecarResponse 对齐。
};

// [L3] readNonNegativeInt：严格读取一个“非负整数”字段。
// 参数：row 请求对象；key 字段名；result 输出参数（引用），成功时写入。
// 返回：是有限、非负、不超 int 上限且无小数部分的数字才返回 true。
// 调用方：checkLineSource、setNearestX、setTransferPair、setServicePeriods、stationReach。
// [L4] value 是 JsonValue*（可能为空）；`value ? value->numberOr(-1) : -1` 用哨兵 -1
//      表示“缺失”，随后统一进入下面的合法性判断。
// [L4] std::numeric_limits<int>::max() 防止 double 转 int 时溢出（未定义行为）。
// [L4] result 是 int& 输出参数：调用方直接传自己的变量，函数成功时通过引用写回。
bool readNonNegativeInt(const JsonValue& row, const char* key, int& result) {
    const JsonValue* value = row.find(key);
    const double n = value ? value->numberOr(-1) : -1;
    // [L4] n != std::floor(n)：floor 向下取整，若与自身不等说明带小数。
    if (!std::isfinite(n) || n < 0 || n > std::numeric_limits<int>::max() || n != std::floor(n)) {
        return false;
    }
    result = static_cast<int>(n);
    return true;
}

// [L3] checkLineSource：编辑线路前确认“前端看到的线路”与当前内存一致（乐观并发控制）。
// 参数：network 当前线网；command 请求；index 输出：线路下标；error 输出：失败原因。
// 返回：line 字段合法，且 expectedLine 的名字、停站时间、区间时间、站序
//       都与当前线路一致，返回 true。
// 语义：前端编辑时带上打开编辑器时的线路快照 expectedLine；
//       若编辑器期间线路被别处改过，就拒绝本次修改并提示重新加载。
// 调用方：resolveLineStops、setLineTimes。
// [L4] index / error 都是引用输出参数；error 用于把具体哪一项变化告诉前端。
bool checkLineSource(const Network& network, const JsonValue& command, int& index, std::string& error) {
    // [L4] 线路下标必须是非负整数且小于当前线路数；size() 是 size_t，转 int 比较。
    if (!readNonNegativeInt(command, "line", index) ||
        index >= static_cast<int>(network.lines().size())) {
        error = "invalid line";
        return false;
    }
    const Line& line = network.lines()[static_cast<std::size_t>(index)];
    const JsonValue* expectedLine = command.find("expectedLine");
    // [L4] 先判空、判对象类型，再逐字段对比；任何一个不一致都视为“编辑期间线路已变化”。
    if (!expectedLine || !expectedLine->isObject() ||
        stringField(*expectedLine, "name", "") != line.name() ||
        numberField(*expectedLine, "dwellSec", -1) != line.ops().dwellSec) {
        error = "line changed since editor opened";
        return false;
    }
    const JsonValue* oldRuns = expectedLine->find("segmentRunSec");
    if (!oldRuns || !oldRuns->isArray() || oldRuns->array.size() != line.ops().segmentRunSec.size()) {
        error = "line running times changed";
        return false;
    }
    // [L4] 逐段核对区间运行时间；数组长度已在上面的条件里确认一致。
    for (std::size_t i = 0; i < oldRuns->array.size(); ++i) {
        if (oldRuns->array[i]->numberOr(-1) != line.ops().segmentRunSec[i]) {
            error = "line running times changed";
            return false;
        }
    }
    const JsonValue* stops = expectedLine->find("stops");
    if (!stops || !stops->isArray() || stops->array.size() != line.stations().size()) {
        error = "line stops changed";
        return false;
    }
    for (std::size_t i = 0; i < stops->array.size(); ++i) {
        const auto& station = network.map().station(line.stations()[i]);
        const JsonValue& expected = *stops->array[i];
        // [L4] 同时比较 id 和 creationId，能识别“同名但被删除重建”的站点。
        if (stringField(expected, "id", "") != station.id ||
            stringField(expected, "creationId", "") != station.creationId) {
            error = "line stops changed";
            return false;
        }
    }
    // [L5] 本函数小结：作为“乐观锁”的前置检查，只读不写；通过后才允许后续编辑。
    return true;
}

// [L3] resolveLineStops：解析 applyLineStops / previewLineStops 请求里的新站序。
// 参数：network 只读；request 请求；line 输出线路下标；stops 输出站点下标数组；
//       error 输出错误原因。
// 返回：expectedLine 校验通过、stops 是至少 2 个有效且不重复的站点时返回 true。
// 调用方：applyCommand 的 applyLineStops 分支、main 的 previewLineStops 分支。
// [L4] stops 是 DynamicArray<Index>& 输出参数；调用方先清空或传入空数组，
//      本函数只 push_back，不负责清空既有内容。
bool resolveLineStops(const Network& network, const JsonValue& request, int& line,
                      uc::DynamicArray<Index>& stops, std::string& error) {
    if (!checkLineSource(network, request, line, error)) return false;
    const auto* refs = request.find("stops");
    if (!refs || !refs->isArray() || refs->array.size() < 2) {
        error = "line needs at least two stations";
        return false;
    }
    // [L4] HashMap<Key, Value, Hash>：这里只把站点当键、值固定 true，
    //      用作“集合”来查重；IntHash 负责把整数下标散列到桶里。
    uc::HashMap<Index, bool, uc::IntHash> seen;
    for (std::size_t i = 0; i < refs->array.size(); ++i) {
        const auto& ref = *refs->array[i];
        const Index station = network.map().findStation(stringField(ref, "id", ""));
        // [L4] 站点必须能找到，且 creationId 与请求一致，防止编辑期间站点被替换。
        if (station == uc::kInvalidIndex ||
            network.map().station(station).creationId != stringField(ref, "creationId", "")) {
            error = "a station in the new stop order has changed";
            return false;
        }
        // [L4] insert 返回 false 表示键已存在，即站序重复；线路必须是简单路径。
        if (!seen.insert(station, true)) {
            error = "line repeats a station";
            return false;
        }
        stops.push_back(station);
    }
    // [L5] 本函数小结：把前端的 [{id, creationId}] 翻译成当前地图的站点下标，
    // 并完成“至少两站、站点存在、不重复”的校验，不修改线网。
    return true;
}

// [L3] setLineTimes：处理 op=setLineTimes，批量设置线路的区间运行时间和停站时间。
// 参数：session 可写会话；command 命令对象；error 输出错误原因。
// 返回：校验和 Editor 应用都成功返回 true。
// 调用方：applyCommand 的 setLineTimes 分支。
// [L4] seconds(runs->array.size()) 用的是 DynamicArray 的“容量”构造函数（内部 reserve），
//      只预留空间、不改变逻辑长度；随后 push_back 逐个追加，size 才增长。
// [L4] std::move(seconds) 把数组移交给 Editor，避免复制整个时间表。
bool setLineTimes(CitySession& session, const JsonValue& command, std::string& error) {
    int index = -1;
    if (!checkLineSource(session.network(), command, index, error)) return false;
    const JsonValue* runs = command.find("segmentRunSec");
    if (!runs || !runs->isArray()) {
        error = "expected section running times";
        return false;
    }
    uc::DynamicArray<double> seconds(runs->array.size());
    for (std::size_t i = 0; i < runs->array.size(); ++i) {
        // [L4] 缺失或非数字的项用 -1 占位，交给 Editor 的统一校验拒绝。
        seconds.push_back(runs->array[i]->numberOr(-1));
    }
    return session.editor().setLineTimes(index, numberField(command, "dwellSec", -1),
                                         std::move(seconds), &error);
}

// [L3] applyCommand：type=command 的总分派器，把前端编辑命令翻译成 Editor 调用。
// 请求形态：{"type":"command","command":{"op":"<命令名>", ...字段}}。
// 参数：session 可写会话；command 内层命令对象；message 输出成功提示（可空）；
//       addedEdges 输出新增边数（仅 setNearestX 使用，其余保持空）；
//       commandError 输出失败原因。
// 返回：命令执行成功 true；未知命令或 Editor 拒绝 false。
// 副作用：成功时已经修改 Editor / Network（并进入撤销栈）。
// [L4] stringField(command, "op", stringField(command, "name", ""))：
//      优先读 op，读不到再退回 name；desktop.ts 的 sendCommand 明确用 op
//      承载命令名，避免业务字段 name 覆盖命令名。
// [L4] Editor& editor = session.editor()：返回引用，后续 editor.xxx 直接改会话内对象。
bool applyCommand(CitySession& session, const JsonValue& command, std::string* message,
                  std::optional<int>& addedEdges, std::string& commandError) {
    const std::string name = stringField(command, "op", stringField(command, "name", ""));
    uc::Editor& editor = session.editor();

    // [L4] 撤销/重做是“无参数命令”；Editor 返回 false 表示栈为空，转换成前端可读错误。
    if (name == "undo") {
        if (editor.undo()) return true;
        commandError = "no edit to undo";
        return false;
    }
    if (name == "redo") {
        if (editor.redo()) return true;
        commandError = "no edit to redo";
        return false;
    }
    // [L4] op=addStation：新建站点并按 nearestX 自动连边；返回新站点下标。
    //      kInvalidIndex 表示 Editor 拒绝（例如坐标非法）。
    if (name == "addStation") {
        const Index index = session.addStation(stringField(command, "name", ""),
                                               numberField(command, "x", 0.0),
                                               numberField(command, "y", 0.0), &commandError);
        if (index == uc::kInvalidIndex) {
            return false;
        }
        // [L4] message 是输出参数指针；调用方（main）保证传入有效地址。
        *message = "station added";
        return true;
    }
    // [L4] 以下站点命令都委托 Editor，并以 &commandError 收集失败原因。
    //      -1 是“字段缺失”的哨兵值，Editor 会拒绝负下标。
    if (name == "moveStation") {
        return editor.moveStation(intField(command, "index", -1), numberField(command, "x", 0.0),
                                  numberField(command, "y", 0.0), &commandError);
    }
    if (name == "renameStation") {
        return editor.renameStation(intField(command, "index", -1),
                                    stringField(command, "value", ""), &commandError);
    }
    if (name == "removeStation") {
        return editor.removeStation(intField(command, "index", -1), &commandError);
    }
    // [L4] op=setLabelFont：按 kind 区分改站点还是背景要素的字体；
    //      先做下标边界检查，再调用 Editor，避免把非法下标传下去。
    if (name == "setLabelFont") {
        const int index = intField(command, "index", -1);
        const std::string kind = stringField(command, "kind", "");
        const auto& map = session.network().map();
        if (kind == "station" && index >= 0 && index < map.stationCount()) {
            return editor.setStationLabelFont(
                index, uc::v5::readLabelFont(command, map.station(index).labelFont),
                &commandError);
        }
        if (kind == "background" && index >= 0 &&
            static_cast<std::size_t>(index) < map.backgroundFeatures().size()) {
            return editor.setBackgroundLabelFont(
                index, uc::v5::readLabelFont(command, map.backgroundFeatures()[index].labelFont),
                &commandError);
        }
        commandError = "invalid label target";
        return false;
    }
    // [L4] op=setNearestX：按“每个站点连接最近 count 个站”重建所有近邻边。
    //      addedEdges 是输出参数（std::optional<int>），main 会把它写进响应。
    if (name == "setNearestX") {
        int count = 1;
        if (!readNonNegativeInt(command, "value", count) || count < 1) {
            commandError = "nearest count must be a positive integer";
            return false;
        }
        addedEdges = session.rebuildNearestEdges(count);
        *message = "nearest edges rebuilt";
        return true;
    }
    // [L4] 边的增删只影响地图连通性，不直接改线路站序；
    //      unitCost 是建设成本，-1.0 表示长度参数交给 Editor 默认处理。
    if (name == "addEdge") {
        return editor.addEdge(intField(command, "from", -1), intField(command, "to", -1),
                              numberField(command, "unitCost", 1.0), -1.0, &commandError);
    }
    if (name == "removeEdge") {
        return editor.removeEdge(intField(command, "from", -1), intField(command, "to", -1),
                                 &commandError);
    }
    // [L4] op=addElement：解析 element 对象后加入背景层；Editor 返回新要素下标，负数表示失败。
    if (name == "addElement") {
        const JsonValue* elementJson = command.find("element");
        if (elementJson == nullptr) {
            commandError = "missing element";
            return false;
        }
        uc::BackgroundFeature element;
        if (!elementFromJson(*elementJson, &element, &commandError)) {
            return false;
        }
        const int index = editor.addBackground(static_cast<uc::BackgroundFeature&&>(element),
                                               &commandError);
        if (index < 0) {
            return false;
        }
        *message = "element added";
        return true;
    }
    // [L4] op=replaceElement：用完整 element 覆盖指定下标的背景要素。
    //      element 以右值方式移动进 Editor，避免复制 points。
    if (name == "replaceElement") {
        const JsonValue* elementJson = command.find("element");
        if (elementJson == nullptr) {
            commandError = "missing element";
            return false;
        }
        uc::BackgroundFeature element;
        if (!elementFromJson(*elementJson, &element, &commandError)) {
            return false;
        }
        return editor.replaceBackground(intField(command, "index", -1),
                                        static_cast<uc::BackgroundFeature&&>(element),
                                        &commandError);
    }
    // [L4] op=duplicateElement：复制一个已有要素，按 dx/dy 平移，追加到末尾。
    //      copy 是值（拷贝构造），随后修改坐标不影响原要素。
    if (name == "duplicateElement") {
        const int index = intField(command, "index", -1);
        if (index < 0 ||
            index >= static_cast<int>(session.network().map().backgroundFeatures().size())) {
            commandError = "invalid background index";
            return false;
        }
        // [L4] 按值拷贝：copy 是原要素的独立副本，改坐标不会影响会话里的原对象。
        uc::BackgroundFeature copy =
            session.network().map().backgroundFeatures()[static_cast<std::size_t>(index)];
        // [L4] 清空 id，让 Editor 在插入时重新分配唯一 ID。
        copy.id.clear();
        const double dx = numberField(command, "dx", 2.0);
        const double dy = numberField(command, "dy", 2.0);
        for (std::size_t i = 0; i < copy.points.size(); ++i) {
            copy.points[i].x += dx;
            copy.points[i].y += dy;
        }
        if (!copy.name.empty()) {
            copy.name += " copy";
        }
        // [L4] 返回新要素下标；>=0 表示成功，布尔表达式作为返回值。
        return editor.addBackground(static_cast<uc::BackgroundFeature&&>(copy), &commandError) >= 0;
    }
    // [L4] 背景顶点的增删改：element 是要素下标，vertex/after 是顶点下标。
    if (name == "removeElement") {
        return editor.removeBackground(intField(command, "index", -1), &commandError);
    }
    if (name == "moveVertex") {
        return editor.moveBackgroundVertex(
            intField(command, "element", -1), intField(command, "vertex", -1),
            numberField(command, "x", 0.0), numberField(command, "y", 0.0), &commandError);
    }
    if (name == "insertVertex") {
        return editor.insertBackgroundVertex(
            intField(command, "element", -1), intField(command, "after", -1),
            numberField(command, "x", 0.0), numberField(command, "y", 0.0), &commandError);
    }
    if (name == "removeVertex") {
        return editor.removeBackgroundVertex(intField(command, "element", -1),
                                             intField(command, "vertex", -1), &commandError);
    }
    // [L4] op=setElement：只改传入的字段，未传字段保持原值（部分更新语义）。
    if (name == "setElement") {
        const int index = intField(command, "index", -1);
        if (index < 0 ||
            index >= static_cast<int>(session.network().map().backgroundFeatures().size())) {
            commandError = "invalid background index";
            return false;
        }
        uc::BackgroundFeature element =
            session.network().map().backgroundFeatures()[static_cast<std::size_t>(index)];
        const JsonValue* value = command.find("name");
        if (value != nullptr) {
            element.name = value->stringOr("");
        }
        value = command.find("preset");
        if (value != nullptr) {
            element.preset = value->stringOr("");
        }
        value = command.find("layer");
        if (value != nullptr) {
            element.layer = static_cast<int>(value->numberOr(element.layer));
        }
        value = command.find("level");
        if (value != nullptr) {
            element.level = static_cast<int>(value->numberOr(element.level));
        }
        value = command.find("visible");
        if (value != nullptr) {
            element.visible = value->boolOr(element.visible);
        }
        value = command.find("locked");
        if (value != nullptr) {
            element.locked = value->boolOr(element.locked);
        }
        // [L4] 颜色解析失败时保留原来的 hasColor/color，不把用户输入当成清空颜色。
        value = command.find("color");
        if (value != nullptr) {
            std::uint32_t rgb = 0;
            if (parseColor(value->stringOr(""), &rgb)) {
                element.hasColor = true;
                element.color = rgb;
            }
        }
        value = command.find("width");
        if (value != nullptr) {
            element.width = value->numberOr(element.width);
        }
        return editor.replaceBackground(index, static_cast<uc::BackgroundFeature&&>(element),
                                        &commandError);
    }
    // [L4] op=addLine：只建一条空线路；默认颜色 #2563eb，解析失败则沿用默认色。
    if (name == "addLine") {
        std::uint32_t color = 0x2563eb;
        parseColor(stringField(command, "color", ""), &color);
        const int line = editor.addLine(stringField(command, "name", "Line"), color,
                                        &commandError);
        return line >= 0;
    }
    // [L4] op=createLine：一次性建线路并给定站序；stops 是站点下标的数字数组。
    //      numberOr(-1) 把非法项转成 -1，由 Editor 校验并拒绝。
    if (name == "createLine") {
        std::uint32_t color = 0xd97706;
        parseColor(stringField(command, "color", ""), &color);
        const JsonValue* stops = command.find("stops");
        uc::DynamicArray<Index> indices;
        if (stops != nullptr && stops->isArray()) {
            for (std::size_t i = 0; i < stops->array.size(); ++i) {
                // [L4] JSON 数字是 double，static_cast<Index>（int）显式截断成站点下标。
                indices.push_back(static_cast<Index>(stops->array[i]->numberOr(-1)));
            }
        }
        const int line = editor.addLineWithStops(stringField(command, "name", ""), color,
                                                 indices, &commandError);
        return line >= 0;
    }
    if (name == "removeLine") {
        return editor.removeLine(intField(command, "line", -1), &commandError);
    }
    // [L4] op=applyLineStops：带 expectedLine 乐观校验的站序更新；
    //      && 短路：校验失败就不再调用 Editor。
    if (name == "applyLineStops") {
        int index = -1;
        uc::DynamicArray<Index> stops;
        return resolveLineStops(session.network(), command, index, stops, commandError) &&
               editor.setLineStations(index, stops, &commandError);
    }
    // [L4] op=setLineStops：不带 expectedLine 的直接站序设置，仍由 Editor 做合法性校验。
    if (name == "setLineStops") {
        const JsonValue* stops = command.find("stops");
        if (stops == nullptr || !stops->isArray()) {
            commandError = "missing stops";
            return false;
        }
        uc::DynamicArray<Index> indices;
        for (std::size_t i = 0; i < stops->array.size(); ++i) {
            indices.push_back(static_cast<Index>(stops->array[i]->numberOr(-1)));
        }
        return editor.setLineStations(intField(command, "line", -1), indices, &commandError);
    }
    // [L4] 单步站序编辑：末尾追加/删除，均为单步可撤销操作。
    if (name == "appendStop") {
        return editor.appendStop(intField(command, "line", -1),
                                 intField(command, "station", -1), &commandError);
    }
    if (name == "removeLastStop") {
        return editor.removeLastStop(intField(command, "line", -1), &commandError);
    }
    // [L4] op=renameLine：先复制整条线路，改名后以右值替换回 Editor，
    //      保证一次操作只产生一条撤销记录。
    if (name == "renameLine") {
        const int line = intField(command, "line", -1);
        if (line < 0 || line >= static_cast<int>(session.network().lines().size())) {
            commandError = "invalid line";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        updated.setName(stringField(command, "value", updated.name()));
        return editor.replaceLine(line, static_cast<Line&&>(updated), &commandError);
    }
    // [L4] op=setLineColor：颜色解析失败时沿用原色，不把线路改成默认色。
    if (name == "setLineColor") {
        const int line = intField(command, "line", -1);
        if (line < 0 || line >= static_cast<int>(session.network().lines().size())) {
            commandError = "invalid line";
            return false;
        }
        // [L4] 按值复制线路，修改副本后整体替换；避免直接改 Network 内部对象绕过撤销栈。
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        std::uint32_t color = updated.color();
        parseColor(stringField(command, "value", ""), &color);
        updated.setColor(color);
        return editor.replaceLine(line, static_cast<Line&&>(updated), &commandError);
    }
    // [L4] op=setTransferPair：在指定站点设置两条线路之间的换乘时间，支持正反两个方向。
    //      network.line(i) 返回 Line*；用 !network.line(from) 同时完成“下标有效 + 非空”判断。
    if (name == "setTransferPair") {
        const Network& network = session.network();
        const Index station = network.map().findStation(stringField(command, "station", ""));
        int from = -1, to = -1;
        if (station == uc::kInvalidIndex || !readNonNegativeInt(command, "fromLine", from) ||
            !readNonNegativeInt(command, "toLine", to) || from == to ||
            !network.line(from) || !network.line(to) ||
            !network.line(from)->containsStation(station) || !network.line(to)->containsStation(station)) {
            commandError = "both distinct lines must stop at the selected station";
            return false;
        }
        uc::DynamicArray<uc::TransferRecord> changes;
        // [L4] for (const bool forward : {true, false}) 是范围 for 遍历初始化列表，
        //      依次处理正向和反向换乘；每次循环 forward 是只读的 bool 副本。
        for (const bool forward : {true, false}) {
            const auto* field = command.find(forward ? "forwardSeconds" : "reverseSeconds");
            if (!field) continue;
            const double seconds = field->numberOr(-1);
            if (!std::isfinite(seconds) || seconds < 0) {
                commandError = "transfer time must be a non-negative number";
                return false;
            }
            // [L4] 聚合初始化 TransferRecord{station, fromLine, toLine, seconds}；
            //      正向 from->to，反向 to->from。
            changes.push_back({station, forward ? from : to, forward ? to : from, seconds});
        }
        if (changes.empty()) {
            commandError = "specify a transfer time";
            return false;
        }
        return editor.setTransferTimes(changes, &commandError);
    }
    // [L4] op=setServicePeriods：用请求里的 headway 数组整体替换线路的分时段发车间隔。
    //      先复制线路，再清空并重建 headway，最后整体替换，保证原子性。
    if (name == "setServicePeriods") {
        const int line = intField(command, "line", -1);
        const JsonValue* rows = command.find("headway");
        if (line < 0 || line >= static_cast<int>(session.network().lines().size()) ||
            rows == nullptr || !rows->isArray() || rows->array.empty()) {
            commandError = "expected a line and non-empty service periods";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        updated.ops().headway.clear();
        for (std::size_t i = 0; i < rows->array.size(); ++i) {
            const JsonValue* row = rows->array[i];
            // [L4] HeadwayPeriod period{} 的值初始化：所有成员先置 0，再逐个覆盖。
            uc::HeadwayPeriod period{};
            if (!readNonNegativeInt(*row, "start", period.startSec) || !readNonNegativeInt(*row, "end", period.endSec) ||
                !readNonNegativeInt(*row, "headway", period.headwaySec)) {
                commandError = "service periods require non-negative integer seconds";
                return false;
            }
            updated.ops().headway.push_back(period);
        }
        return editor.replaceLine(line, std::move(updated), &commandError);
    }
    // [L4] op=setLineTimes 单独抽成 setLineTimes 函数，便于复用 checkLineSource 逻辑。
    if (name == "setLineTimes") return setLineTimes(session, command, commandError);
    // [L4] op=setLineOps：部分更新运营参数（停站、首段发车间隔、区间时间）。
    if (name == "setLineOps") {
        const int line = intField(command, "line", -1);
        if (line < 0 || line >= static_cast<int>(session.network().lines().size())) {
            commandError = "invalid line";
            return false;
        }
        Line updated = session.network().lines()[static_cast<std::size_t>(line)];
        const JsonValue* value = command.find("dwellSec");
        // [L4] 每个字段都是“有就改、没有就保持原值”的部分更新。
        if (value != nullptr) {
            updated.ops().dwellSec = value->numberOr(updated.ops().dwellSec);
        }
        value = command.find("headwaySec");
        if (value != nullptr) {
            const int headway = static_cast<int>(value->numberOr(300));
            updated.ops().headway.clear();
            // [L4] 单个 headwaySec 展开成覆盖全天 [0, 86400] 的一个时段。
            updated.ops().headway.push_back(uc::HeadwayPeriod{0, 86400, headway});
        }
        value = command.find("segmentRunSec");
        if (value != nullptr) {
            // [L4] 区间数 = 站数 - 1，循环条件 i + 1 < stationCount() 精确生成这么多段；
            //      每段都从 segmentRunSec 取数，不是数字时用 120.0 兜底。
            updated.ops().segmentRunSec.clear();
            for (int i = 0; i + 1 < updated.stationCount(); ++i) {
                updated.ops().segmentRunSec.push_back(value->numberOr(120.0));
            }
        }
        return editor.replaceLine(line, static_cast<Line&&>(updated), &commandError);
    }
    // [L4] op=clearLines：清空所有线路，传入一个空的 DynamicArray<Line> 临时对象。
    if (name == "clearLines") {
        return editor.setLines(uc::DynamicArray<Line>(), &commandError);
    }
    // [L5] 本函数小结：applyCommand 是编辑操作的“协议分发中心”。
    // 它本身不做业务校验，只负责取出字段、调用 Editor / CitySession，
    // 并把失败原因写进 commandError；main 据此构造 ok/fail 响应。
    commandError = "unknown command: " + name;
    return false;
}

// [L4] 匿名命名空间到此结束；main 在外面，才能作为程序的正式入口被链接器找到。
}  // namespace

// [L3] main：sidecar 进程入口，负责启动参数、初始文档、握手与 JSON Lines 主循环。
// 参数：argc / argv 是命令行参数（argv 是 char* 数组，C 风格字符串）。
// 返回：正常退出 0；启动时载入文档失败返回 1。
// 调用方：Tauri 以子进程方式启动本程序。
// 协议：stdin 每行一个请求 JSON，stdout 每行一个响应 JSON；stderr 未使用。
// [L4] char** argv：指向“字符串指针数组”的指针；argv[i] 是第 i 个参数字符串。
int main(int argc, char** argv) {
    // [L4] CitySession 是长驻的权威状态，构造后在整个进程生命周期内存在。
    CitySession session;
    // [L4] RecoveryDrafts 用 RAII 管理恢复草稿目录；configuredDirectory() 由 v5 决定位置。
    uc::v5::RecoveryDrafts drafts(uc::v5::RecoveryDrafts::configuredDirectory());
    // [L4] 规划预览的线路暂存在这里；applyPreview 时才写入 Editor。
    uc::DynamicArray<Line> previewLines;
    bool hasPreview = false;
    // [L4] std::optional<PreparedPlan>：可能为空，表示“当前没有待确认的计划提案”。
    std::optional<PreparedPlan> prepared;
    // [L4] steady_clock 单调递增，不受系统时间调整影响；time_since_epoch().count()
    //      取一个数值作为本次进程的 sessionId，和递增序号一起组成提案 token。
    const auto sessionId = std::chrono::steady_clock::now().time_since_epoch().count();
    unsigned long long proposalCount = 0;
    std::string cityPath;
    std::string legacyMap;
    std::string legacyLines;
    // [L4] 手工解析命令行：识别 --city / --map / --lines，后跟一个参数值。
    //      argv[++i] 先自增再取值，跳过参数名，直接把值赋给对应变量。
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--city" && i + 1 < argc) {
            cityPath = argv[++i];
        } else if (arg == "--map" && i + 1 < argc) {
            legacyMap = argv[++i];
        } else if (arg == "--lines" && i + 1 < argc) {
            legacyLines = argv[++i];
        }
    }

    std::string error;
    // [L4] 启动阶段只处理两种初始来源：v5 城市目录，或旧版 map/lines 文件。
    if (!cityPath.empty()) {
        if (!session.loadDirectory(cityPath, &error)) {
            // [L4] 启动失败也遵守协议：先输出一行失败 JSON，再以非 0 退出码结束。
            JsonValue root = JsonValue::makeObject();
            root.set("ok", JsonValue::makeBool(false));
            root.set("error", JsonValue::makeString("load city failed: " + error));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            return 1;
        }
    } else if (!legacyMap.empty() || !legacyLines.empty()) {
        if (!session.importLegacy(legacyMap, legacyLines, &error)) {
            JsonValue root = JsonValue::makeObject();
            root.set("ok", JsonValue::makeBool(false));
            root.set("error", JsonValue::makeString("legacy import failed: " + error));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            return 1;
        }
    }

    // [L4] 握手行：告诉前端进程已就绪，可以开始发送请求；这里直接写字符串字面量。
    std::cout << "{\"ok\":true,\"ready\":true}" << std::endl;

    // [L4] documentReady：是否已经打开一个文档。若启用了恢复草稿且启动时没给文档，
    //      则必须先 load/new/import，才能编辑或保存，防止“无文档会话”误操作。
    bool documentReady = !drafts.enabled() || !cityPath.empty() || !legacyMap.empty() || !legacyLines.empty();
    // [L4] Lambda 表达式 [&] 以引用方式捕获上面的 drafts / documentReady；
    //      任何载入/新建/导入成功后调用它：释放旧草稿并标记文档已就绪。
    const auto replacedDocument = [&] { drafts.release(); documentReady = true; };
    std::string line;
    // [L4] 主循环：std::getline 逐行读取 stdin，返回 false 表示 EOF（前端断开）。
    //      每轮处理一个请求；这是 JSON Lines 协议的核心。
    while (std::getline(std::cin, line)) {
        // [L4] 空行直接跳过，不产生响应，避免前端日志里的空白行触发错误。
        if (line.empty()) {
            continue;
        }
        JsonValue request;
        // [L4] parseJson 解析失败时无法确定 id，只能返回不带 id 的失败响应。
        if (!uc::v5::parseJson(line, &request, &error)) {
            JsonValue root = JsonValue::makeObject();
            root.set("ok", JsonValue::makeBool(false));
            root.set("error", JsonValue::makeString("invalid json: " + error));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        // [L4] 请求 id 缺省为 0；正常请求由前端自增生成（desktop.ts 的 requestCounter）。
        const int id = intField(request, "id", 0);
        const std::string type = stringField(request, "type", "");
        // [L4] Responder 绑定本次请求的 id 和当前会话；后续成功/失败都通过它统一输出。
        Responder responder(id, session);

        // 编辑、替换文档或重算后，旧候选中的站点索引与运营数据可能过期。
        // [L4] replacesOrEdits 汇总会改变文档/线网的请求类型，统一触发预览作废。
        const bool replacesOrEdits = type == "command" || type == "loadCity" ||
            type == "loadSnapshot" || type == "newCity" || type == "importCuc5" ||
            type == "importLegacy" || type == "plan";
        if (replacesOrEdits) {
            hasPreview = false;
        }
        // [L4] prepared.reset() 清空 optional，使旧提案 token 失效；applyPreview 也会作废提案。
        if (replacesOrEdits || type == "applyPreview" || type == "preparePlan") {
            prepared.reset();
        }

        // [L4] quit 是唯一主动结束循环的请求；收到后不回复，直接退出进程。
        if (type == "quit") {
            break;
        }
        // [L4] 草稿相关请求独立处理：它们可能涉及磁盘 I/O（会抛异常），
        //      因此用 try/catch 包住，异常时改走 responder.fail，不让整个进程崩溃。
        if (type == "listDrafts" || type == "recoverDraft" ||
            type == "discardDraft" || type == "discardActiveDraft") {
            try {
                JsonValue result = JsonValue::makeObject();
                result.set("id", JsonValue::makeNumber(id));
                result.set("ok", JsonValue::makeBool(true));
                const auto key = stringField(request, "key", "");
                if (type == "listDrafts") {
                    JsonValue items = JsonValue::makeArray();
                    // [L4] const auto& 只读引用遍历草稿列表；draft 是 RecoveryDraft 结构。
                    for (const auto& draft : drafts.list()) {
                        JsonValue item = JsonValue::makeObject();
                        item.set("key", JsonValue::makeString(draft.key));
                        item.set("name", JsonValue::makeString(draft.name));
                        item.set("cityId", JsonValue::makeString(draft.cityId));
                        // [L4] updatedAt 是整数时间戳，转 double 以匹配 JSON 数字。
                        item.set("updatedAt", JsonValue::makeNumber(static_cast<double>(draft.updatedAt)));
                        item.set("readable", JsonValue::makeBool(draft.readable));
                        item.set("stationCount", JsonValue::makeNumber(draft.stationCount));
                        item.set("lineCount", JsonValue::makeNumber(draft.lineCount));
                        items.push(std::move(item));
                    }
                    result.set("drafts", std::move(items));
                } else if (type == "recoverDraft") {
                    // [L4] restore 返回恢复后的城市 id；library / suffix 控制保存位置与命名。
                    result.set("cityId", JsonValue::makeString(drafts.restore(key,
                        stringField(request, "library", ""), stringField(request, "suffix", " (Recovered)"))));
                } else if (type == "discardDraft") {
                    drafts.discard(key);
                } else {
                    drafts.discardActive();
                }
                std::cout << uc::v5::jsonToString(result) << std::endl;
            } catch (const std::exception& e) {
                // [L4] const std::exception& 捕获标准异常基类；what() 返回 C 字符串原因。
                responder.fail(e.what());
            }
            continue;
        }
        // A restarted desktop core must open a document before it can edit or save.
        // [L4] 白名单：只有“打开/新建/导入”类请求可以在无文档时执行，其余一律拒绝。
        //      这实现了 desktop.ts 里对 "workspace session ended" 的兼容处理。
        if (!documentReady && type != "loadCity" && type != "newCity" && type != "loadSnapshot" &&
            type != "importToLibrary" && type != "importCuc5" && type != "importLegacy") {
            responder.fail("workspace session ended");
            continue;
        }
        // [L4] type=previewLineStops：只计算“改站序后各区间运行时间预览”，不修改文档。
        if (type == "previewLineStops") {
            const auto& network = session.network();
            int index = -1;
            uc::DynamicArray<Index> stops;
            if (!resolveLineStops(network, request, index, stops, error)) {
                responder.fail(error);
                continue;
            }
            const Line& source = network.lines()[static_cast<std::size_t>(index)];
            // [L4] 复用 core 的 sectionTimesForStops：按旧站序时间推导新站序的区间时间。
            const auto times = uc::sectionTimesForStops(source.stations(), source.ops().segmentRunSec, stops);
            JsonValue sections = JsonValue::makeArray();
            for (std::size_t i = 0; i < times.size(); ++i) {
                JsonValue row = JsonValue::makeObject();
                row.set("seconds", JsonValue::makeNumber(times[i].seconds));
                // [L4] retained 为 true 表示该秒数继承自旧线路，前端可高亮提示。
                row.set("retained", JsonValue::makeBool(times[i].retained));
                // [L4] connected 判断新站序相邻两站在地图上是否有边；没有边则线路非法。
                row.set("connected", JsonValue::makeBool(network.map().hasEdge(stops[i], stops[i + 1])));
                sections.push(std::move(row));
            }
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("sections", std::move(sections));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        // [L4] scene / document 都复用 Responder::ok：前者附带 scene，后者附带 document。
        if (type == "scene") {
            responder.ok("", true);
            continue;
        }
        if (type == "document") {
            responder.ok("", true);
            continue;
        }
        // [L4] snapshot 只返回可恢复快照，不返回完整文档/场景，响应更小。
        if (type == "snapshot") {
            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("snapshot", snapshotJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        // [L4] loadSnapshot：从快照的四个字符串字段恢复出一个新的 Network，
        //      全部解析成功后才 adopt 进会话，避免留下半成品状态。
        if (type == "loadSnapshot") {
            const JsonValue* snapshot = request.find("snapshot");
            if (snapshot == nullptr || !snapshot->isObject()) {
                responder.fail("missing snapshot");
                continue;
            }
            const JsonValue* manifestField = snapshot->find("manifest");
            const JsonValue* mapField = snapshot->find("map");
            const JsonValue* stationsField = snapshot->find("stations");
            const JsonValue* networkField = snapshot->find("network");
            if (manifestField == nullptr || mapField == nullptr ||
                stationsField == nullptr || networkField == nullptr) {
                responder.fail("incomplete snapshot");
                continue;
            }
            // [L4] 先解析到局部变量，四个文件都成功再交给会话；
            //      || 短路：任一步失败立即进入失败分支。
            CityMeta snapshotMeta;
            Network snapshotNetwork;
            int snapshotNearestX = 0;
            if (!uc::v5::manifestFromJson(manifestField->stringOr(""), &snapshotMeta, &error) ||
                !uc::v5::mapFromJson(mapField->stringOr(""), snapshotNetwork.map(), &error) ||
                !uc::v5::stationsFromJson(stationsField->stringOr(""), snapshotNetwork.map(),
                                          &snapshotNearestX, &error) ||
                !uc::v5::networkFromJson(networkField->stringOr(""), snapshotNetwork, &error)) {
                responder.fail(error);
                continue;
            }
            // [L4] static_cast<Network&&> 把局部网络转成右值，adopt 内部可移动接管，
            //      之后 snapshotNetwork 不再使用。
            session.adopt(static_cast<Network&&>(snapshotNetwork), snapshotMeta,
                          snapshotNearestX);
            replacedDocument();
            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("state", stateJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        // [L4] newCity：创建一个空城市；成功后释放旧草稿并标记文档就绪。
        if (type == "newCity") {
            session.newCity(stringField(request, "id", "city"),
                            stringField(request, "name", ""));
            replacedDocument();
            responder.ok("new city", true);
            continue;
        }
        // [L4] loadCity：从 v5 城市目录载入；失败只影响本次请求，会话保持不变。
        if (type == "loadCity") {
            const std::string path = stringField(request, "path", "");
            if (!session.loadDirectory(path, &error)) {
                responder.fail(error);
                continue;
            }
            replacedDocument();
            responder.ok("city loaded", true);
            continue;
        }
        // [L4] saveCity：newOnly 为 true 时拒绝覆盖已有目录；成功后 capture 一次恢复草稿。
        if (type == "saveCity") {
            const std::string path = stringField(request, "path", "");
            if (!session.saveDirectory(path, &error, boolField(request, "newOnly", false))) {
                responder.fail(error);
                continue;
            }
            responder.ok("city saved", true, true, drafts.capture(session));
            continue;
        }
        // [L4] saveConflictCopy：保存为带后缀的冲突副本，不动原目录。
        if (type == "saveConflictCopy") {
            const auto library = stringField(request, "library", "");
            if (!session.saveConflictCopy(library, stringField(request, "suffix", " (Copy)"), &error)) {
                responder.fail(error);
                continue;
            }
            responder.ok("city copy saved", true, true, drafts.capture(session));
            continue;
        }
        // [L4] exportCommuteCsv：把前端生成好的 CSV 文本安全写盘。
        //      这里只接受 .csv 扩展名，并统一转小写后比较，避免 ".CSV" 被放行/误拒。
        if (type == "exportCommuteCsv") {
            const auto path = stringField(request, "path", "");
            // [L4] u8path 处理 UTF-8 路径（中文目录），extension() 取扩展名，u8string 转回字符串。
            auto extension = std::filesystem::u8path(path).extension().u8string();
            // [L4] std::transform 对字符串逐字符原地转换；lambda 是无捕获函数对象，
            //      unsigned char 参数保证大写字母判断不受符号位影响。
            std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
                return static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
            });
            const auto* csv = request.find("csv");
            if (extension != ".csv" || !csv || !csv->isString() || csv->string.empty()) {
                responder.fail("expected CSV report and .csv destination");
                continue;
            }
            if (!uc::v5::writeExportFile(path, csv->string, &error)) {
                responder.fail(error);
                continue;
            }
            // [L4] 导出不改变文档，includeDocument / includeScene 都传 false，减小响应。
            responder.ok("commute report exported", false, false);
            continue;
        }
        // [L4] exportCuc5：把当前网络与元数据打包成 .cuc5 文件。
        if (type == "exportCuc5") {
            const std::string path = stringField(request, "path", "");
            if (!uc::v5::writeCuc5File(path, session.network(), session.meta(), &error)) {
                responder.fail(error);
                continue;
            }
            responder.ok("cuc5 exported", true);
            continue;
        }
        // [L4] importToLibrary：把外部包/旧版文件导入城市库，但不替换当前会话；
        //      先在临时 CitySession 中导入并保存，全部成功后才移动到当前会话。
        if (type == "importToLibrary") {
            const std::string path = stringField(request, "path", "");
            const std::string library = stringField(request, "library", "");
            const std::string format = stringField(request, "format", "");
            if (path.empty() || library.empty() || (format != "package" && format != "legacy")) {
                responder.fail("expected a source path, city library and package or legacy format");
                continue;
            }
            CitySession imported;
            if (format == "package") {
                CityMeta meta;
                Network network;
                if (!uc::v5::readCuc5File(path, network, &meta, &error)) {
                    responder.fail(error);
                    continue;
                }
                // [L4] std::move(network) 把临时网络移交给 imported，避免复制。
                imported.adopt(std::move(network), meta, meta.nearestX);
            } else if (!imported.importLegacy(path, stringField(request, "lines", ""), &error)) {
                responder.fail(error);
                continue;
            }
            // [L4] 只有保存进城市库成功后才替换当前会话，失败时当前文档不受影响。
            if (!imported.saveNewLibraryCopy(library, path, &error)) {
                responder.fail(error);
                continue;
            }
            // [L4] CitySession 的移动赋值：把临时会话的状态整体搬到长驻 session。
            session = std::move(imported);
            hasPreview = false;
            prepared.reset();
            replacedDocument();
            responder.ok("city imported", true);
            continue;
        }
        // [L4] importCuc5：直接打开 .cuc5 包替换当前会话；可额外保存到 outDir。
        if (type == "importCuc5") {
            const std::string path = stringField(request, "path", "");
            Network network;
            CityMeta meta;
            if (!uc::v5::readCuc5File(path, network, &meta, &error)) {
                responder.fail(error);
                continue;
            }
            const int nearestX = meta.nearestX;
            const std::string outDir = stringField(request, "outDir", "");
            // [L4] 如果给了输出目录，用目录名作为城市 id/name 的后备值。
            if (!outDir.empty()) {
                const std::string directoryName =
                    std::filesystem::u8path(outDir).filename().u8string();
                if (!directoryName.empty()) {
                    meta.id = directoryName;
                    if (meta.name.empty() || meta.name == meta.id) {
                        meta.name = directoryName;
                    }
                }
            }
            // [L4] 先 adopt 替换会话；若随后保存失败，会话已是导入后的内容（有提示错误）。
            session.adopt(static_cast<Network&&>(network), meta, nearestX);
            if (!outDir.empty() && !session.saveDirectory(outDir, &error)) {
                responder.fail(error);
                continue;
            }
            replacedDocument();
            responder.ok("cuc5 imported", true);
            continue;
        }
        // [L4] importLegacy：导入旧版 map/lines 文本文件；outDir 非空时同时保存为城市目录。
        if (type == "importLegacy") {
            if (!session.importLegacy(stringField(request, "map", ""),
                                      stringField(request, "lines", ""), &error)) {
                responder.fail(error);
                continue;
            }
            const std::string outDir = stringField(request, "outDir", "");
            if (!outDir.empty()) {
                const std::string directoryName =
                    std::filesystem::u8path(outDir).filename().u8string();
                session.meta().id = directoryName;
                session.meta().name =
                    stringField(request, "name", directoryName);
                if (!session.saveDirectory(outDir, &error)) {
                    responder.fail(error);
                    continue;
                }
            }
            replacedDocument();
            responder.ok("legacy imported", true);
            continue;
        }
        // [L4] planPreview：快速规划，只生成预览线网；文档本身暂不修改。
        //      使用 "fast" 速度档，用户可先看效果再决定是否 applyPreview。
        if (type == "planPreview") {
            const auto planRequest = planningRequest(request, "fast");

            uc::plan::PlanOutcome outcome;
            if (!uc::plan::runPlanning(session.network().map(), planRequest, &outcome,
                                       &error)) {
                responder.fail(error);
                continue;
            }
            // [L4] 预览线路按值保存一份；hasPreview 标记“可以 applyPreview”。
            previewLines = outcome.lines;
            hasPreview = true;
            // [L4] 复制当前网络用于渲染预览：清空线路后只加入预览线路，
            //      站点/边/背景保持不变，所以预览场景的站点下标与当前文档一致。
            Network previewNetwork = session.network();
            previewNetwork.clearLines();
            for (std::size_t i = 0; i < previewLines.size(); ++i) {
                previewNetwork.addLine(previewLines[i]);
            }
            JsonValue metrics = planningMetrics(outcome);

            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("message", JsonValue::makeString("preview ready"));
            root.set("preview", JsonValue::makeBool(true));
            root.set("metrics", metrics);
            // [L4] scene 用预览线网渲染，document/state 仍是当前真实文档。
            root.set("scene", networkSceneJson(previewNetwork));
            root.set("state", stateJson(session));
            root.set("document", documentJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        // [L4] applyPreview：把预览线路写入 Editor（可撤销），然后作废预览标记。
        if (type == "applyPreview") {
            if (!hasPreview) {
                responder.fail("no preview to apply");
                continue;
            }
            if (!session.editor().setLines(previewLines, &error)) {
                responder.fail(error);
                continue;
            }
            hasPreview = false;
            responder.ok("preview applied", true, true, drafts.capture(session));
            continue;
        }
        // [L4] applyPlan / discardPlan：使用 preparePlan 返回的 proposalId 校验提案是否仍然有效；
        //      token 不匹配说明文档已变或提案已被消费，直接拒绝，防止应用过期计划。
        if (type == "applyPlan" || type == "discardPlan") {
            if (!prepared || prepared->token != stringField(request, "proposalId", "")) {
                responder.fail("stale plan proposal");
                continue;
            }
            if (type == "applyPlan" &&
                !session.editor().setLines(std::move(prepared->lines), &error)) {
                prepared.reset();
                responder.fail(error);
                continue;
            }
            const bool applied = type == "applyPlan";
            if (applied) hasPreview = false;
            prepared.reset();
            if (applied) responder.ok("plan applied", true, true, drafts.capture(session));
            else responder.ok("plan discarded", false, false);
            continue;
        }
        // [L4] plan：直接生成并应用规划（一步完成）；
        //      preparePlan：先生成提案和对照指标，等前端 applyPlan 再应用。
        //      两者都用 "balanced" 速度档。
        if (type == "plan" || type == "preparePlan") {
            const auto planRequest = planningRequest(request, "balanced");

            uc::plan::PlanOutcome outcome;
            const bool compare = type == "preparePlan";
            // [L4] 第四个参数是“现有线路”指针：preparePlan 需要它做对照，
            //      plan 传 nullptr 表示不做比较。
            if (!uc::plan::runPlanning(session.network().map(), planRequest, &outcome,
                                       &error, compare ? &session.network().lines() : nullptr)) {
                responder.fail(error);
                continue;
            }
            if (compare) {
                // [L4] 无线路或指标不可行时不生成提案，避免前端拿到无意义的对照。
                if (outcome.lines.empty() || !outcome.metrics.feasible) {
                    responder.fail("no feasible plan proposal");
                    continue;
                }
                // [L4] token = sessionId + 递增序号，保证同一进程内唯一，重启后也不会撞旧 token。
                const std::string token = std::to_string(sessionId) + "-" +
                                          std::to_string(++proposalCount);
                JsonValue comparison = JsonValue::makeObject();
                comparison.set("existing", comparisonMetrics(outcome.comparison->existing));
                comparison.set("proposed", comparisonMetrics(outcome.comparison->proposed));
                JsonValue root = JsonValue::makeObject();
                root.set("id", JsonValue::makeNumber(id));
                root.set("ok", JsonValue::makeBool(true));
                root.set("proposalId", JsonValue::makeString(token));
                root.set("comparison", std::move(comparison));
                root.set("metrics", planningMetrics(outcome));
                // [L4] 把提案线路移动进 prepared optional，等待 applyPlan；这里不修改 Editor。
                prepared = PreparedPlan{token, std::move(outcome.lines)};
                std::cout << uc::v5::jsonToString(root) << std::endl;
                continue;
            }
            JsonValue metrics = planningMetrics(outcome);
            // [L4] plan 分支直接应用：把 outcome.lines 移动进 Editor，生成一条可撤销记录。
            if (!session.editor().setLines(static_cast<uc::DynamicArray<Line>&&>(outcome.lines),
                                           &error)) {
                responder.fail(error);
                continue;
            }


            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            root.set("message", JsonValue::makeString("plan complete"));
            root.set("recoveryWarning", JsonValue::makeString(drafts.capture(session)));
            root.set("metrics", metrics);
            root.set("scene", sceneJson(session));
            root.set("state", stateJson(session));
            root.set("document", documentJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        // [L4] passengerConnectivity：只读统计，不修改会话；字段见 desktop.ts 的 PassengerConnectivity。
        if (type == "passengerConnectivity") {
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("connectivity", passengerConnectivity(session.network()));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        // [L4] stationReach：从某站某时刻出发，计算所有可达站点及耗时。
        if (type == "stationReach") {
            const auto& network = session.network();
            const auto& map = network.map();
            int depart = -1;
            const auto originId = stringField(request, "originId", "");
            // [L4] 出发时间必须是非负整数秒且小于一天（86400）；originId 不能为空。
            if (originId.empty() || !readNonNegativeInt(request, "departSec", depart) || depart >= 86400) {
                responder.fail("invalid origin or departure time");
                continue;
            }
            const auto origin = map.findStation(originId);
            // [L4] status 是 const char*，初值 stationMissing；后续按服务状态改写。
            const char* status = "stationMissing";
            JsonValue rows = JsonValue::makeArray();
            // [L4] 站点存在且 creationId 一致时才继续，避免把结果算到被替换的站上。
            if (origin != uc::kInvalidIndex &&
                map.station(origin).creationId == stringField(request, "originCreationId", "")) {
                const uc::Router router;
                const auto service = router.originService(network, origin, depart);
                // [L4] 嵌套三目：未服务 -> originUnserved；服务中但已收班 -> originClosed；
                //      正常运营 -> available。
                status = !service.served ? "originUnserved" : service.open ? "available" : "originClosed";
                if (service.open) {
                    // [L4] journeys 的下标与站点下标一一对应；found 为 false 表示不可达。
                    const auto journeys = router.findFastestCandidatesFrom(network, origin, depart);
                    for (std::size_t i = 0; i < journeys.size(); ++i) {
                        const auto& journey = journeys[i];
                        // [L4] size_t 下标转 Index（int）后与 origin 比较；跳过自身与不可达站。
                        if (static_cast<Index>(i) == origin || !journey.found) continue;
                        JsonValue row = JsonValue::makeObject();
                        row.set("id", JsonValue::makeString(map.station(static_cast<Index>(i)).id));
                        // [L4] 到达时刻减去出发时刻得到“门到门”耗时。
                        row.set("seconds", JsonValue::makeNumber(journey.arriveTime - depart));
                        row.set("transfers", JsonValue::makeNumber(journey.transfers));
                        rows.push(std::move(row));
                    }
                }
            }
            JsonValue reach = JsonValue::makeObject();
            reach.set("status", JsonValue::makeString(status));
            reach.set("stations", std::move(rows));
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("reach", std::move(reach));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        // [L4] measureCommutes：批量通勤测量，真正逻辑在 measureCommutes 里。
        if (type == "measureCommutes") {
            JsonValue results = JsonValue::makeArray();
            if (!measureCommutes(session.network(), request.find("journeys"), results)) {
                responder.fail("invalid commute journeys or departure time");
                continue;
            }
            JsonValue reply = JsonValue::makeObject();
            reply.set("id", JsonValue::makeNumber(id));
            reply.set("ok", JsonValue::makeBool(true));
            reply.set("measurements", std::move(results));
            std::cout << uc::v5::jsonToString(reply) << std::endl;
            continue;
        }
        // [L4] route：按站点下标查询最多 5 条候选路线；无候选时返回诊断码。
        if (type == "route") {
            const int from = intField(request, "from", -1);
            const int to = intField(request, "to", -1);
            const Network& network = session.network();
            if (from < 0 || to < 0 || from >= network.map().stationCount() ||
                to >= network.map().stationCount()) {
                responder.fail("invalid origin or destination");
                continue;
            }
            // [L4] 默认出发时间 8:00（8 * 3600 秒）；前端通常显式传 departSec。
            const double departSec = numberField(request, "departSec", 8.0 * 3600.0);
            uc::Router router;
            // [L4] findCandidates 返回按总耗时排序的候选数组，最多 5 条。
            const uc::DynamicArray<uc::RouteCandidate> candidates =
                router.findCandidates(network, from, to, departSec, 5);
            JsonValue routes = JsonValue::makeArray();
            for (std::size_t i = 0; i < candidates.size(); ++i) {
                const uc::RouteCandidate& candidate = candidates[i];
                JsonValue route = JsonValue::makeObject();
                route.set("departTime", JsonValue::makeNumber(candidate.journey.departTime));
                route.set("arriveTime", JsonValue::makeNumber(candidate.journey.arriveTime));
                route.set("totalSec", JsonValue::makeNumber(candidate.totalSec));
                route.set("rideSec", JsonValue::makeNumber(candidate.rideSec));
                route.set("walkSec", JsonValue::makeNumber(candidate.walkSec));
                route.set("distance", JsonValue::makeNumber(candidate.distance));
                route.set("transfers",
                          JsonValue::makeNumber(static_cast<double>(candidate.journey.transfers)));
                JsonValue legs = JsonValue::makeArray();
                // [L4] 每一 leg 是一段“同一条线路上的乘车”；字段与 desktop.ts 的 RouteLeg 对齐。
                for (std::size_t l = 0; l < candidate.journey.legs.size(); ++l) {
                    const uc::JourneyLeg& leg = candidate.journey.legs[l];
                    JsonValue item = JsonValue::makeObject();
                    item.set("line", JsonValue::makeNumber(static_cast<double>(leg.line)));
                    item.set("fromStation", JsonValue::makeNumber(static_cast<double>(leg.fromStation)));
                    item.set("toStation", JsonValue::makeNumber(static_cast<double>(leg.toStation)));
                    item.set("boardTime", JsonValue::makeNumber(leg.boardTime));
                    item.set("alightTime", JsonValue::makeNumber(leg.alightTime));
                    item.set("distance", JsonValue::makeNumber(leg.distance));
                    legs.push(item);
                }
                route.set("legs", legs);
                routes.push(route);
            }
            JsonValue root = JsonValue::makeObject();
            root.set("id", JsonValue::makeNumber(id));
            root.set("ok", JsonValue::makeBool(true));
            // [L4] 没有候选时给出结构化诊断：原因码 + 可选的下一个运营时段起点。
            if (candidates.empty()) {
                const auto result = router.diagnoseNoRoute(network, from, to, departSec);
                JsonValue diagnosis = JsonValue::makeObject();
                diagnosis.set("code", JsonValue::makeString(noRouteCode(result.reason)));
                if (result.nextOriginPeriodSec >= 0) {
                    diagnosis.set("nextOriginPeriodSec", JsonValue::makeNumber(result.nextOriginPeriodSec));
                }
                root.set("diagnosis", std::move(diagnosis));
            }
            root.set("routes", routes);
            root.set("state", stateJson(session));
            root.set("document", documentJson(session));
            std::cout << uc::v5::jsonToString(root) << std::endl;
            continue;
        }
        // [L4] command：通用编辑入口；内层 command 对象由 applyCommand 分派。
        if (type == "command") {
            const JsonValue* command = request.find("command");
            if (command == nullptr) {
                responder.fail("missing command");
                continue;
            }
            std::string message;
            // [L4] addedEdges 是 std::optional<int>：默认空，只有 setNearestX 会赋值。
            std::optional<int> addedEdges;
            std::string commandError;
            if (!applyCommand(session, *command, &message, addedEdges, commandError)) {
                // [L4] commandError 为空时用统一文案兜底，避免向前端发送空 error。
                responder.fail(commandError.empty() ? "command failed" : commandError);
                continue;
            }
            // [L4] 成功响应带 message / document / scene / state，并 capture 一次恢复草稿。
            responder.ok(message, true, true, drafts.capture(session), addedEdges);
            continue;
        }
        // [L5] 兜底：未知 type 也必须回一行带 id 的失败响应，保证前端每个请求都有结果。
        responder.fail("unknown request type: " + type);
    }
    // [L5] 主循环结束（收到 quit 或 stdin EOF）后正常退出；不额外输出结束标记。
    // 整个 main 的约定是：每个请求恰好一行输出；进程退出不代表工作丢失，
    // 因为编辑在内存中，保存失败/崩溃时的恢复由 RecoveryDrafts 兜底。
    return 0;
}
