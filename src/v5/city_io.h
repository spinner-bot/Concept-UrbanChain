// ============================================================================
// [L1] 文件：v5/city_io.h
// 模块：v5 · 城市包读写（对外接口）
// 职责：声明 v5 城市目录的 JSON 编解码、城市目录加载/保存、旧格式导入接口。
//       v5 城市由四个文件组成：
//         - manifest.json  城市元数据（format = cuc5）；
//         - map.cuc5m      背景要素；
//         - stations.cuc5s 站点、补充边与 nearestX；
//         - network.cuc5n  线路、运营参数与换乘。
// 依赖：core/network.h（Map / Line / Network）、core/city_meta.h（CityMeta）、
//       v5/json.h（JsonValue）。实现见 city_io.cpp。
// 关键概念：
//   - 所有 “*ToJson” 只把内存对象编码成文本/JsonValue，不接触文件系统；
//   - 所有 “*FromJson” 只解析文本，失败时通过 std::string* error 回传原因；
//   - 真正把四份文本读/写到磁盘、并按“数据文件 -> manifest”顺序原子发布，
//     由 city_directory.h 的 readCityFiles / publishCityFiles 完成。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstdint> 提供 std::uint32_t；颜色用固定 32 位无符号整数表示。
#include <cstdint>
// [L4] <string> 提供 std::string；JSON 文本与错误信息都以 UTF-8 字节序列存放。
#include <string>

// [L4] CityMeta：manifest.json 的内存表示，由 city_io.cpp 序列化/反序列化。
#include "core/city_meta.h"
// [L4] Network：持有 Map 与线路；本接口读写它们的 JSON 形式。
#include "core/network.h"
// [L4] JsonValue：项目自带的轻量 JSON 值类型；本文件返回/接收它。
#include "v5/json.h"

// [L4] namespace uc：项目统一命名空间，避免与标准库或第三方库重名。
namespace uc {
// [L4] 嵌套命名空间 v5：v5 城市包相关代码集中在这里，与旧版模块隔离。
namespace v5 {

// [L4] using 声明：把 ::uc::CityMeta 引入 v5 命名空间，
//      下面的签名可以直接写 CityMeta，不必写 ::uc::CityMeta。
using ::uc::CityMeta;
// [L4] 前向声明：本头文件只用到 CityFiles*/*，不需要包含完整定义，
//      完整结构在 v5/city_directory.h，可减少头文件互相包含。
struct CityFiles;

// [L3] defaultNearestX：计算“每站连接最近几个邻居”的默认值。
// 参数：stationCount 当前站点数。
// 返回：1 + stationCount / 10（整数除法），因此至少为 1。
// 调用方：加载城市时 manifest 没有给出有效 nearestX 时的兜底。
// 默认邻边数：1 + 站点数 / 10。
int defaultNearestX(int stationCount);

// [L3] buildNearestEdges：为地图中每个站点连接最近的 nearestX 个站点。
// 参数：map 可修改（Map& 非 const）；nearestX 每站连接的邻居数。
// 返回：新增边的数量；已存在的边不会被覆盖。
// 副作用：修改 map 的边表、邻接表与矩阵（委托 Map::connectNearestStations）。
// 为每个站点连接最近的 X 个站点（并入补充边）。
// 已存在的边不会被覆盖；返回新建边数量。
int buildNearestEdges(Map& map, int nearestX);

// [L3] 以下六个函数把内存对象编码成 JSON 文本或 JsonValue，均为纯函数、不碰磁盘。
// [L4] const Map& / const Network& 是“只读引用”：避免复制整个线网，同时禁止修改实参。
// cuc5m / cuc5s / cuc5n 的 JSON 编解码。
// mapToJson：序列化背景要素（cuc5m）。
std::string mapToJson(const Map& map);
// stationsToJson：序列化站点、补充边与 nearestX（cuc5s）。
std::string stationsToJson(const Map& map, int nearestX);
// networkToJson：序列化线路、运营参数与换乘（cuc5n）。
std::string networkToJson(const Network& network);
// [L4] 返回 JsonValue（值类型）：内部持有 new 出来的子节点，析构时递归释放。
JsonValue transfersToJson(const Network& network);
// [L4] const DynamicArray<double>&：只读引用数组，序列化为 JSON 数组。
JsonValue segmentRunTimesToJson(const DynamicArray<double>& seconds);
// [L4] const DynamicArray<HeadwayPeriod>&：只读引用发车间隔时段数组。
JsonValue headwayToJson(const DynamicArray<HeadwayPeriod>& periods);
// manifestToJson：序列化城市元数据（manifest.json）。
std::string manifestToJson(const CityMeta& meta);

// [L3] writeLabelFont：把 LabelFont 写入已有 JSON 对象的 "labelFont" 字段。
// 参数：object 目标对象（JsonValue& 引用，会被修改）；font 只读字体描述。
// 副作用：font 为空时不写任何字段，保持文件简洁。
void writeLabelFont(JsonValue& object, const LabelFont& font);
// [L3] readLabelFont：从 JSON 对象读取 "labelFont"，缺失字段沿用传入的默认值。
// 参数：object 只读对象；font 是“按值传入”的默认值（缺省 {} 为空字体）。
// 返回：合并后的 LabelFont 值；数字字段会做范围校验，越界则保留原值。
// [L4] LabelFont font = {}：默认实参，“值”语义——函数内修改不影响调用方。
LabelFont readLabelFont(const JsonValue& object, LabelFont font = {});

// [L3] 以下四个函数解析 JSON 文本，把结果写入输出参数。
// [L4] error 是“可空指针”输出参数：调用方不关心原因时可传 nullptr，
//      因此实现里每次解引用前都要先判断非空。
// mapFromJson：解析 cuc5m，背景要素追加进 map（不清空已有内容）。
// 返回：成功 true；文本非法或缺少 elements 时 false 并写 error。
bool mapFromJson(const std::string& text, Map& map, std::string* error);
// stationsFromJson：解析 cuc5s，向 map 追加站点并重建近邻边/补充边。
// [L4] int* nearestX 是可选输出参数：文件里没有 nearestX 时可能写入 0。
bool stationsFromJson(const std::string& text, Map& map, int* nearestX, std::string* error);
// networkFromJson：解析 cuc5n，向 network 追加线路与换乘记录。
bool networkFromJson(const std::string& text, Network& network, std::string* error);
// [L4] CityMeta* meta 也是可空输出参数：传 nullptr 时只校验 JSON 是否可解析。
bool manifestFromJson(const std::string& text, CityMeta* meta, std::string* error);

// [L3] 城市目录：manifest.json + map.cuc5m + stations.cuc5s + network.cuc5n。
// 城市目录：manifest.json + map.cuc5m + stations.cuc5s + network.cuc5n。
// loadCity：读取目录下的四份文件并组装成 Network/CityMeta。
// 参数：directory UTF-8 路径字符串；network 输出；meta 可选输出；error 可选错误；
//       loaded 可选输出，返回这次读到的原始四份文本（供后续增量保存做冲突检测）。
// 返回：成功 true；任一文件缺失/损坏返回 false 并写 error。
// [L4] CityFiles* loaded = nullptr：默认不返回原始文本，调用方按需索取。
bool loadCity(const std::string& directory, Network& network, CityMeta* meta,
              std::string* error, CityFiles* loaded = nullptr);
// saveCity：把 Network/CityMeta 写成城市目录。
// 参数：expected 非空时要求磁盘内容仍等于这份快照，否则视为“磁盘上已被修改”；
//       written 可选输出，返回刚写入的四份文本；newOnly 为真时目标必须为空目录。
// 副作用：按“三个数据文件先、manifest 最后”的顺序发布，manifest 落盘即提交。
// [L4] 三个指针默认 nullptr，分别对应“不做冲突检测 / 不返回写入内容”的常见用法。
bool saveCity(const std::string& directory, const Network& network, const CityMeta& meta,
              std::string* error, const CityFiles* expected = nullptr, CityFiles* written = nullptr,
              bool newOnly = false);

// [L3] 旧格式只读导入：cuc3m 系列 + cuc3l。成功后调用方负责生成 v5 数据。
// 参数：mapPath / linePath 为空表示跳过对应文件；network 输出；error 可选错误。
// 返回：读取并校验成功 true；否则 false。
// 旧格式只读导入：cuc3m 系列 + cuc3l。成功后调用方负责生成 v5 数据。
bool importLegacy(const std::string& mapPath, const std::string& linePath, Network& network,
                  std::string* error);

// [L5] 本头文件小结：这里只声明“纯数据转换 + 目录级读写”。
// 序列化函数与磁盘发布函数分离，是因为前者可在没有文件系统的情况下单测，
// 后者负责加锁、原子发布与崩溃恢复，二者职责不同。
}  // namespace v5
}  // namespace uc
