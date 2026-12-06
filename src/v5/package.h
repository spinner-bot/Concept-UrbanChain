// ============================================================================
// [L1] 文件：v5/package.h
// 模块：v5 · cuc5 单文件包
// 职责：声明 cuc5 城市包的写入/读取/魔数判断接口。
// 依赖：<string>、core/network.h、v5/city_io.h。
// 关系：package.cpp 实现；调用 city_io 的 manifest/map/network 文本转换，
//       再经 export_file 原子写盘；加密与校验由 aes.cpp 提供。
// 关键概念：
//   - cuc5 是“MSZIP 压缩 + AES-256-CTR 加密”的单文件容器（级别 B，内置密钥）；
//   - 容器内是一个 JSON 负载，含 manifest/map/stations/network 四段 JSON 字符串；
//   - 文件头保存版本、标志、原始大小、存储大小、CRC、IV。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] #pragma once：头文件保护，避免重复声明。
#pragma once

// [L4] <string>：文件路径与错误信息使用 std::string。
#include <string>

// [L4] core/network.h：读写城市包时直接操作 Network（地图 + 线路）。
#include "core/network.h"
// [L4] v5/city_io.h：提供 CityMeta 以及 manifest/map/network 的 JSON 转换函数。
#include "v5/city_io.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式子命名空间。
namespace v5 {

// [L2] cuc5 容器结构（概念说明，非类型）：
//   字节布局：magic(4) | version(2) | flags(2) | originalSize(4) |
//             storedSize(4) | crc32(4) | iv(16) | encryptedPayload...
//   多字节整数一律小端序；CRC 覆盖加密后的负载；IV 每次随机生成。
//   级别 B 表示使用内置密钥；这只能防“随手打开”，不是强安全模型。
// cuc5 城市包：MSZIP 压缩 + AES-256-CTR 加密的单文件容器（级别 B，内置密钥）。
// 容器内保存 manifest、cuc5m、cuc5s、cuc5n 四段 JSON。
// [L3] writeCuc5File：把 Network + CityMeta 写成 cuc5 文件。
// 参数：filePath 输出路径；network 城市数据；meta 元信息（内部会修正数量字段）；
//       error 错误输出指针，可传 nullptr。
// 返回：成功 true，失败 false 且 *error 写入原因。
// 副作用：写文件。调用方：导出/保存流程。
bool writeCuc5File(const std::string& filePath, const Network& network, const CityMeta& meta,
                   std::string* error);
// [L3] readCuc5File：读取 cuc5 文件并填充 Network / CityMeta。
// 参数：filePath 输入；network 输出（会先被覆盖）；meta 可为 nullptr（不需要元信息）；
//       error 错误输出指针，可传 nullptr。
// 返回：成功 true，失败 false 且 *error 写入原因。
bool readCuc5File(const std::string& filePath, Network& network, CityMeta* meta,
                  std::string* error);

// [L3] isCuc5File：只读文件前 4 字节判断魔数 'CUC5'，不解析内容。
// 返回：是 cuc5 返回 true；打不开或不是则 false。不写 error。
// 文件头魔数判断（不解析内容）。
bool isCuc5File(const std::string& filePath);

// [L5] 本文件小结：cuc5 读写把“业务对象 -> JSON -> 压缩 -> 加密 -> 文件”串成一条链；
// 读取方向严格反向，任一步失败都要通过返回值/error 上报，不能静默使用半成品。
}  // namespace v5
}  // namespace uc
