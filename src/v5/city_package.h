#pragma once

#include <string>

#include "core/network.h"

namespace uc {
namespace v5 {

struct CityPackageOptions {
    std::string id;
    std::string name;
    std::string sourceMap;
    std::string sourceLines;
};

// 导出 v5 城市包目录：manifest.json + map.cuc5m + stations.cuc5s + network.cuc5n。
// 第一版为未压缩目录，后续再封装为加密 cuc5。
bool writeCityPackage(const std::string& directory, const Map& map, const Network& network,
                      const CityPackageOptions& options, std::string* error);

}  // namespace v5
}  // namespace uc
