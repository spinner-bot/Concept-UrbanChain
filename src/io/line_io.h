// ============================================================================
// [L1] 文件：io/line_io.h
// 模块：io · 文件读写
// 职责：声明线路文件（CUC3L 文本格式）的加载与保存接口。
// 关系：被 Editor::load / Editor::save 调用；读写的数据对象是 core/network.h 的
//       Network（线路 + 换乘记录），线路中的站点引用依赖同目录地图文件。
// 关键概念：
//   - 加载是“先解析到临时容器、校验通过后再整体替换”的全或全不做策略；
//   - 线路文件只存站点 id，加载时通过 Network 里已加载的 Map 换算成下标；
//   - error 是可选输出参数，传 nullptr 表示不关心失败原因。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string：路径与错误信息。
#include <string>

// [L4] Network 是线路数据的容器；声明里只按引用使用，不需要完整实现。
#include "core/network.h"

// [L4] namespace uc：项目统一命名空间，避免符号重名。
namespace uc {
// [L4] 嵌套命名空间 io：文件读写接口集中层，与 core/edit 等模块区分。
namespace io {

// [L3] loadLines：从磁盘读取线路文件，填充 network 的线路与换乘数据。
// 参数：path 文件路径；network 输入输出参数——其 map() 必须已经加载好，
//       本函数会在此基础上重建线路并整体替换 network；
//       error 可选输出参数，失败时写入原因，可为 nullptr。
// 返回：成功 true；任何解析/校验失败返回 false，此时 network 保持不变。
// 副作用：读文件；成功时整体替换 network（含线路与换乘）。
// 调用方：Editor::load（在地图加载之后调用）。
// [L4] Network& 是“可修改引用”；std::string* error 是可空输出参数。
//      加载过程中会先在局部 Network staged 上构建，校验通过后才移动赋值。
// [L5] 小结：线路文件依赖地图文件，必须先 loadMap 再 loadLines；
//       失败不会留下半成品线路，调用方可以安全地保留旧文档。
bool loadLines(const std::string& path, Network& network, std::string* error);

// [L3] saveLines：把 network 的线路与换乘记录写成线路文件。
// 参数：path 目标路径；network 只读数据源（const 引用）；
//       error 可选输出参数，失败时写入原因，可为 nullptr。
// 返回：写盘成功 true；打开或写入失败时 false。
// 副作用：创建/覆盖磁盘文件；不修改内存中的 network。
// 调用方：Editor::save。
// [L4] const Network& 是只读引用；保存时不修改线路数据。
// [L5] 小结：站点以 id 形式写出，保证线路文件在地图站点顺序变化后仍可读。
bool saveLines(const std::string& path, const Network& network, std::string* error);

}  // namespace io
}  // namespace uc
