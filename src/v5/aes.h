// ============================================================================
// [L1] 文件：v5/aes.h
// 模块：v5 · 城市包加密
// 职责：声明自写的 AES-256 单块加密类 Aes256、AES-256-CTR 加解密函数，
//       以及 CRC-32 校验函数。
// 依赖：<cstddef>、<cstdint>。无第三方密码库。
// 关系：package.cpp 用 aes256CtrCrypt 加密/解密 cuc5 负载，用 crc32 校验密文；
//       aes.cpp 提供全部实现。
// 关键概念：
//   - 分组长度固定 16 字节，AES-256 密钥 32 字节、共 14 轮；
//   - CTR 模式把分组密码变成流密码，加解密是同一操作（XOR 密钥流）；
//   - CRC-32 只用于检测损坏（非加密），不能替代认证。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] #pragma once：头文件保护，防止重复定义。
#pragma once

// [L4] <cstddef> 提供 std::size_t：输入/输出缓冲区长度用它表示。
#include <cstddef>
// [L4] <cstdint> 提供 std::uint8_t / std::uint32_t：固定宽度整数，
//      保证按键/字节/校验值跨平台宽度一致。
#include <cstdint>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式子命名空间。
namespace v5 {

// 自写 AES-256 分组加密（ECB 单块），用于 CTR 模式的封装。
// [L2] Aes256：AES-256 分组加密（只做单块 ECB 变换，供 CTR 模式生成密钥流）。
// 成员变量表：
//   roundKey_  240 字节 = 15 个 16 字节轮密钥（AES-256 共 14 轮 + 初始轮）。
// 所有权：roundKey_ 是内嵌定长数组，随对象一起存活，不涉及堆分配。
// 不变量：构造完成后 roundKey_ 就是该密钥的完整轮密钥表；之后只读。
// 生命周期：在 aes256CtrCrypt 中栈上构造一次，用完即销毁。
// 注意：单独使用单块 ECB 是不安全的；本类只作为 CTR 的底层原语。
class Aes256 {
public:
    // [L3] 构造函数：由 32 字节密钥扩展出 240 字节轮密钥。
    // 参数：key 指向恰好 32 字节的密钥；本类只读取，不接管所有权。
    // 返回：无。副作用：填充 roundKey_。复杂度 O(1)（固定 240 字节）。
    // 调用方：aes256CtrCrypt 内部构造。
    explicit Aes256(const std::uint8_t key[32]);

    // [L3] encryptBlock：加密一个 16 字节分组。
    // 参数：input 16 字节明文；output 16 字节密文缓冲（调用方保证可写且不重叠）。
    // 返回：无。副作用：写 output。const 成员函数：不修改轮密钥。
    // 复杂度 O(1)。不处理跨块，只做 AES 单块变换。
    // [L4] 数组形参 const std::uint8_t input[16] 实际退化为指针，
    //      16 只是文档提示，编译器不会检查长度；调用方必须保证足够字节。
    void encryptBlock(const std::uint8_t input[16], std::uint8_t output[16]) const;

private:
    // [L4] std::uint8_t 是 8 位无符号整数，正好表示一个字节；
    //      240 = 15 * 16，AES-256 的轮密钥总数。
    std::uint8_t roundKey_[240];
};

// [L3] aes256CtrCrypt：AES-256-CTR 加解密（加密与解密是同一个函数）。
// 参数：key 32 字节密钥；iv 16 字节初始计数器；input 输入缓冲区；
//       size 字节数；output 输出缓冲区（与 input 不可重叠，长度 >= size）。
// 返回：无。副作用：写 output。复杂度 O(size)。
// [L4] CTR 原理：把 counter 当明文加密得到密钥流，再与输入逐字节 XOR；
//      XOR 两次还原，因此加密和解密共用同一实现。
// AES-256-CTR 加解密（同一函数即可逆）。
void aes256CtrCrypt(const std::uint8_t key[32], const std::uint8_t iv[16],
                    const std::uint8_t* input, std::size_t size, std::uint8_t* output);

// [L3] crc32：计算标准 CRC-32（反射多项式 0xEDB88320）。
// 参数：data 数据指针；size 字节数。返回：32 位校验值。
// 用途：package.cpp 用它校验 cuc5 密文是否损坏。
// [L4] 注意 CRC 不是密码学认证，攻击者可以同时改数据和 CRC；只能发现随机损坏。
// 标准 CRC-32（多项式 0xEDB88320）。
std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

// [L5] 本文件小结：AES/CRC 只暴露三个原语——密钥对象、CTR 加解密、CRC 校验；
// 不提供认证加密，调用方（package.cpp）负责文件格式、IV 随机化与校验时机。
}  // namespace v5
}  // namespace uc
