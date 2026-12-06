// ============================================================================
// [L1] 文件：v5/city_package.h
// 模块：v5 · 城市包目录格式
// 职责：声明“未压缩目录版”城市包的导出接口与选项结构。
// 依赖：<string>、core/network.h。
// 关系：city_package.cpp 实现；输出 manifest.json + map.cuc5m +
//       stations.cuc5s + network.cuc5n 四个文件。
//       这是 cuc5 单文件包之前的“第一版”目录格式。
// 关键概念：目录版是明文、未加密的，便于调试与查看；cuc5 单文件才是加密容器。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] #pragma once：头文件保护，避免重复声明。
#pragma once

// [L4] <string>：路径、城市 id/名称、来源说明。
#include <string>

// [L4] core/network.h：导出时需要 Map（背景要素/站点）与 Network（线路）。
#include "core/network.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式子命名空间。
namespace v5 {

// [L2] CityPackageOptions：城市包导出的元信息输入。
// 成员变量表：
//   id           城市标识；为空时 writeCityPackage 用目录名兜底；
//   name         展示名；为空时用 id 兜底；
//   sourceMap    来源地图说明（写进 manifest，便于溯源）；
//   sourceLines  来源线路说明。
// 所有权：全是 std::string 值成员，随结构体一起拷贝；调用方只读传入。
// 生命周期：只在一次 writeCityPackage 调用期间使用，不保存到别处。
struct CityPackageOptions {
    std::string id;
    std::string name;
    std::string sourceMap;
    std::string sourceLines;
};

// [L3] writeCityPackage：把 Map + Network 导出为目录版城市包。
// 参数：directory 输出目录；map 地图；network 线路；options 元信息；
//       error 可选错误输出。
// 返回：成功 true，失败 false。
// 副作用：创建目录并写 4 个文件。调用方：导出/调试流程。
// 导出 v5 城市包目录：manifest.json + map.cuc5m + stations.cuc5s + network.cuc5n。
// 第一版为未压缩目录，后续再封装为加密 cuc5。
bool writeCityPackage(const std::string& directory, const Map& map, const Network& network,
                      const CityPackageOptions& options, std::string* error);

// [L5] 本文件小结：目录版是调试/交换用的明文格式；需要防随手查看时改用 cuc5 单文件包。
}  // namespace v5
}  // namespace uc
