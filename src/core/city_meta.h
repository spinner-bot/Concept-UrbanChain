// ============================================================================
// [L1] 文件：core/city_meta.h
// 模块：core · 业务数据模型
// 职责：定义城市级元数据 CityMeta，供 Editor、城市目录和 manifest 共用。
// 关系：Editor 持有 CityMeta；v5/city_io 把它序列化到 manifest.json；
//       城市库列表也读取这里的统计字段。
// 关键概念：
//   - id/name 是城市的稳定标识与展示名；
//   - stationCount/lineCount/nearestX 是快速统计，避免每次打开城市都重新扫描；
//   - sourceMap/sourceLines 记录旧格式来源，便于追溯；
//   - thumbnail/createdAt 预留给缩略图与创建时间。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string；元数据里的文本字段使用。
#include <string>

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] CityMeta：城市级元数据（manifest 的内存表示）。
// 成员说明：
//   id/name         城市标识与展示名；
//   sourceMap/sourceLines 旧格式导入时的源文件路径（为空表示非导入）；
//   thumbnail       缩略图路径（当前可为空）；
//   createdAt       创建时间字符串；
//   stationCount    站点数量统计；
//   lineCount       线路数量统计；
//   nearestX        当前“每站连接最近 X 站”的参数。
// 所有权：CityMeta 作为值类型被 Editor / CitySession 持有；各字段独立拷贝。
// ---------------------------------------------------------------------------
// Manifest metadata shared by the live editor and the city file formats.
struct CityMeta {
    std::string id;
    std::string name;
    std::string sourceMap;
    std::string sourceLines;
    std::string thumbnail;
    std::string createdAt;
    // [L4] 默认成员初始化：未显式赋值时，这些 int 从 0 开始，
    //      避免读取未初始化内存。
    int stationCount = 0;
    int lineCount = 0;
    int nearestX = 0;
};

// [L5] 本文件小结：CityMeta 只是元数据容器，不负责校验计数是否与真实数据一致；
// stationCount/lineCount/nearestX 由编辑或保存流程刷新。

}  // namespace uc
