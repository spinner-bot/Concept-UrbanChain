// ============================================================================
// [L1] 文件：v5/export_file.h
// 模块：v5 · 导出落盘
// 职责：声明 writeExportFile：以“临时文件 + 原子重命名”的方式写导出文件。
// 依赖：<string>、<string_view>。
// 关系：package.cpp 的 cuc5 打包最终调用它落盘。
// 关键概念：调用方只给内容和路径；函数负责符号链接、只读检查、
//           临时目录与 rename，避免读者看到写了一半的文件。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] #pragma once：头文件保护。
#pragma once

// [L4] <string>：路径与错误信息。
#include <string>
// [L4] <string_view>：以只读“视图”接收待写字节，避免为调用方数据再复制一份。
#include <string_view>

// [L4] namespace uc::v5：C++17 嵌套命名空间写法，等价于 namespace uc { namespace v5 {
namespace uc::v5 {

// [L3] writeExportFile：把 data 原子地写到 path。
// 参数：path 目标；data 要写的内容（只读视图）；error 可选错误输出。
// 返回：成功 true，失败 false。
// 副作用：可能跟随符号链接、创建临时目录/文件、rename 覆盖目标。
bool writeExportFile(const std::string& path, std::string_view data, std::string* error);

// [L5] 本文件小结：调用方只管给数据和路径；原子性、符号链接、只读检查都在实现里，
// 因此导出成功时目标文件要么是旧内容、要么是完整新内容。
}  // namespace uc::v5
