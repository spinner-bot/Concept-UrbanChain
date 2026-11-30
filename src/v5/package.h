#pragma once

#include <string>

#include "core/network.h"
#include "v5/city_io.h"

namespace uc {
namespace v5 {

// cuc5 城市包：MSZIP 压缩 + AES-256-CTR 加密的单文件容器（级别 B，内置密钥）。
// 容器内保存 manifest、cuc5m、cuc5s、cuc5n 四段 JSON。
bool writeCuc5File(const std::string& filePath, const Network& network, const CityMeta& meta,
                   std::string* error);
bool readCuc5File(const std::string& filePath, Network& network, CityMeta* meta,
                  std::string* error);

// 文件头魔数判断（不解析内容）。
bool isCuc5File(const std::string& filePath);

}  // namespace v5
}  // namespace uc
