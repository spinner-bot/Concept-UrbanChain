#pragma once

#include <cstdint>
#include <string>

#include "core/network.h"
#include "v5/json.h"

namespace uc {
namespace v5 {

// v5 城市元数据：manifest.json 的运行时视图。
struct CityMeta {
    std::string id;
    std::string name;
    std::string sourceMap;
    std::string sourceLines;
    std::string thumbnail;
    std::string createdAt;
    int stationCount = 0;
    int lineCount = 0;
    int nearestX = 0;
};

// 默认邻边数：1 + 站点数 / 10。
int defaultNearestX(int stationCount);

// 为每个站点连接最近的 X 个站点（并入补充边）。
// 已存在的边不会被覆盖；返回新建边数量。
int buildNearestEdges(Map& map, int nearestX);

// cuc5m / cuc5s / cuc5n 的 JSON 编解码。
std::string mapToJson(const Map& map);
std::string stationsToJson(const Map& map, int nearestX);
std::string networkToJson(const Network& network);
JsonValue transfersToJson(const Network& network);
JsonValue headwayToJson(const DynamicArray<HeadwayPeriod>& periods);
std::string manifestToJson(const CityMeta& meta);

void writeLabelFont(JsonValue& object, const LabelFont& font);
LabelFont readLabelFont(const JsonValue& object, LabelFont font = {});

bool mapFromJson(const std::string& text, Map& map, std::string* error);
bool stationsFromJson(const std::string& text, Map& map, int* nearestX, std::string* error);
bool networkFromJson(const std::string& text, Network& network, std::string* error);
bool manifestFromJson(const std::string& text, CityMeta* meta, std::string* error);

// 城市目录：manifest.json + map.cuc5m + stations.cuc5s + network.cuc5n。
bool loadCity(const std::string& directory, Network& network, CityMeta* meta,
              std::string* error);
bool saveCity(const std::string& directory, const Network& network, const CityMeta& meta,
              std::string* error);

// 旧格式只读导入：cuc3m 系列 + cuc3l。成功后调用方负责生成 v5 数据。
bool importLegacy(const std::string& mapPath, const std::string& linePath, Network& network,
                  std::string* error);

}  // namespace v5
}  // namespace uc
