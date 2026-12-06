// ============================================================================
// [L1] 文件：io/map_io.h
// 模块：io · 文件读写
// 职责：声明地图文件（CUC3M / CUC4M 文本格式）的加载与保存接口。
// 关系：被 Editor::load / Editor::save 调用；读写的数据对象是 core/map.h 的 Map。
//       本头只做声明，具体解析与写盘逻辑在 map_io.cpp。
// 关键概念：
//   - 加载是“全做或全不做”：解析失败时目标 Map 不被修改；
//   - error 是可选输出参数，传 nullptr 表示调用方不关心失败原因；
//   - 文件格式版本决定边权含义（单位成本 vs 区间总成本），详见 map_io.cpp。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次，避免重复声明。
#pragma once

// [L4] <string> 提供 std::string：路径参数、错误信息输出都用它。
#include <string>

// [L4] Map 是被读写的数据结构；这里只用到它的声明，按 const 引用/引用传递。
#include "core/map.h"

// [L4] namespace uc：项目统一命名空间，避免与其他库的符号重名。
namespace uc {
// [L4] 嵌套命名空间 io：把所有文件读写相关接口集中在这一层，
//      与 core（数据结构）、edit（编辑控制）等模块区分开。
namespace io {

// [L3] loadMap：从磁盘读取地图文件并填充 map。
// 参数：path 文件路径；map 输出参数（按引用传入，成功后整体替换）；
//       error 可选输出参数，失败时写入原因，可为 nullptr。
// 返回：成功 true；失败 false，此时 map 保持不变。
// 副作用：读文件；成功时修改 map。
// 调用方：Editor::load。
// [L4] Map& map 是“可修改引用”：函数要往调用方的对象里写数据；
//      std::string* error 是“可空输出参数”，所以实现里每次写 *error 前都要判空。
// [L5] 小结：这是地图加载的唯一入口，保证“要么完整加载，要么完全不改原对象”。
bool loadMap(const std::string& path, Map& map, std::string* error);

// [L3] saveMap：把 map 写成地图文件。
// 参数：path 目标路径；map 只读数据源（const 引用，不修改）；
//       error 可选输出参数，失败时写入原因，可为 nullptr。
// 返回：写盘成功 true；打开文件失败或写入失败时 false。
// 副作用：创建/覆盖磁盘文件；不修改内存中的 map。
// 调用方：Editor::save。
// [L4] const Map& 是“只读引用”：保存不应改变地图，编译器也会阻止实现里修改它。
//      扩展名决定写入格式版本（.cuc3m2 / .cuc3m3 / .cuc4m），见 map_io.cpp。
// [L5] 小结：保存前由 Editor 先校验，这里只负责按扩展名选择格式并写出。
bool saveMap(const std::string& path, const Map& map, std::string* error);

}  // namespace io
}  // namespace uc
