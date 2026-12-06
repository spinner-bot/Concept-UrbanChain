// ============================================================================
// [L1] 文件：core/object_id.h
// 模块：core · 业务数据模型
// 职责：生成 32 位十六进制字符串形式的对象 ID（128 位随机值）。
// 关系：编辑层为新增站点、线路、背景要素生成稳定 ID；文件与引用使用这些 ID。
// 关键概念：
//   - 16 个十六进制字符 × 2 = 128 位随机空间，碰撞概率极低；
//   - 生成器不保证绝对唯一，但项目规模下可视为唯一；
//   - 这是“外部 ID”，不是数组下标；删除/重建对象时由调用方决定是否复用。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <random> 提供 std::random_device 与 std::uniform_int_distribution。
#include <random>
// [L4] <string> 提供 std::string。
#include <string>

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L3] newObjectId：生成一个新的 32 字符十六进制 ID。
// 返回：形如 "3f9a…" 的 32 字符小写十六进制字符串。
// [L4] std::random_device 通常读取系统熵源；不同平台实现可能不同。
// [L4] uniform_int_distribution<unsigned>(0, 15) 表示 [0, 15] 的均匀整数，
//      正好对应一个十六进制位。
// [L4] std::string key(32, '0') 先构造 32 个 '0'，再逐字符替换。
// [L4] inline 允许定义放在头文件，多个 .cpp 包含时不会重复定义。
// [L5] 本函数只负责“生成”，不检查是否与已有 ID 冲突；
// 调用方（编辑层）在项目规模下默认碰撞可忽略，必要时可再查重。
// ---------------------------------------------------------------------------
inline std::string newObjectId() {
    std::random_device random;
    std::uniform_int_distribution<unsigned> nibble(0, 15);
    std::string key(32, '0');
    // [L4] char& 是引用：循环体里修改 c 就是修改 key 中的字符。
    for (char& c : key) c = "0123456789abcdef"[nibble(random)];
    return key;
}

}  // namespace uc
