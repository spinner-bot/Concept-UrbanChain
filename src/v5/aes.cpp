// ============================================================================
// [L1] 文件：v5/aes.cpp
// 模块：v5 · 城市包加密
// 职责：实现 AES-256 密钥扩展、单块加密、CTR 模式加解密与 CRC-32。
// 依赖：v5/aes.h、<cstring>（memcpy）。
// 关系：被 package.cpp 调用；所有中间状态都在固定长度栈数组/定长成员里。
// 关键概念：
//   - AES 状态按列优先存放：state[column*4 + row]；
//   - 轮函数：SubBytes -> ShiftRows -> MixColumns -> AddRoundKey；
//   - AES-256 共 14 轮，最后第 14 轮不做 MixColumns；
//   - GF(2^8) 乘法用 xtime 实现（左移一位，溢出时异或 0x1b）；
//   - CTR 只对低 64 位计数器做大端加一。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] 本文件实现 aes.h 中声明的 Aes256 / aes256CtrCrypt / crc32。
#include "v5/aes.h"

// [L4] <cstring>：std::memcpy 在字节数组之间复制，避免逐字节循环。
#include <cstring>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式子命名空间。
namespace v5 {
// [L4] 匿名命名空间：S-box 与轮函数只在本 .cpp 内可见，不导出符号。
namespace {

// [L2] kSbox：AES 的 256 字节 S 盒（SubBytes 替换表）。
// 值固定来自 AES 标准，不能随意修改，否则与标准实现不兼容。
// [L4] 下标/值都是 0~255 的字节，因此用 std::uint8_t 表达。
const std::uint8_t kSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};

// [L3] xtime：GF(2^8) 中“乘以 2”（乘以 x）的运算。
// 返回：value*2 mod 不可约多项式 0x11b。
// [L4] (value << 1) 是乘 2；最高位为 1 时表示溢出，需要异或 0x1b 约简。
//      (value >> 7) 取出最高位（0 或 1），乘 0x1b 实现条件异或。
// [L4] static_cast<std::uint8_t> 把 int 结果截断回 8 位。
std::uint8_t xtime(std::uint8_t value) {
    return static_cast<std::uint8_t>((value << 1) ^ ((value >> 7) * 0x1b));
}

// [L3] multiply：GF(2^8) 乘法 a*b（用于 MixColumns 的乘 2/乘 3）。
// 算法：二进制“俄罗斯农民乘法”——逐位取 b，累计异或，a 不断 xtime。
// 复杂度：O(8)（b 最多 8 位）。
// [L4] b & 1 取最低位；b >>= 1 右移一位；异或对应多项式加法。
std::uint8_t multiply(std::uint8_t a, std::uint8_t b) {
    std::uint8_t result = 0;
    while (b != 0) {
        if ((b & 1) != 0) {
            result ^= a;
        }
        a = xtime(a);
        b >>= 1;
    }
    return result;
}

// [L3] subBytes：对 16 字节状态逐字节查 kSbox 做非线性替换。
// 参数：state 就地修改。复杂度 O(16)。
void subBytes(std::uint8_t state[16]) {
    for (int i = 0; i < 16; ++i) {
        state[i] = kSbox[state[i]];
    }
}

// [L3] shiftRows：对状态做行移位（第 r 行循环左移 r 个字节）。
// [L4] 状态按列优先存放，所以第 row 行、第 column 列的字节下标是 column*4+row；
//      先 memcpy 一份 copy，避免就地覆盖破坏后续读取。
// [L4] ((column + row) % 4) 实现循环左移（取模回绕）；% 4 因行数固定为 4。
void shiftRows(std::uint8_t state[16]) {
    std::uint8_t copy[16];
    std::memcpy(copy, state, 16);
    for (int row = 1; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            state[column * 4 + row] = copy[((column + row) % 4) * 4 + row];
        }
    }
}

// [L3] mixColumns：对每一列做 GF(2^8) 上的矩阵乘法。
// [L4] 每列 4 个字节 a0..a3；输出是固定矩阵（2 3 1 1 / 1 2 3 1 / ...）的乘积：
//      c0 = 2*a0 ^ 3*a1 ^ a2 ^ a3，其余行依次循环移位。
// [L4] 乘法全部在 uint8_t 上取低 8 位，最终 static_cast 截断。
void mixColumns(std::uint8_t state[16]) {
    for (int column = 0; column < 4; ++column) {
        std::uint8_t* c = state + column * 4;
        const std::uint8_t a0 = c[0];
        const std::uint8_t a1 = c[1];
        const std::uint8_t a2 = c[2];
        const std::uint8_t a3 = c[3];
        c[0] = static_cast<std::uint8_t>(multiply(a0, 2) ^ multiply(a1, 3) ^ a2 ^ a3);
        c[1] = static_cast<std::uint8_t>(a0 ^ multiply(a1, 2) ^ multiply(a2, 3) ^ a3);
        c[2] = static_cast<std::uint8_t>(a0 ^ a1 ^ multiply(a2, 2) ^ multiply(a3, 3));
        c[3] = static_cast<std::uint8_t>(multiply(a0, 3) ^ a1 ^ a2 ^ multiply(a3, 2));
    }
}

// [L3] addRoundKey：把 16 字节轮密钥异或进状态。
// [L4] 异或是对称的：加密与解密步骤对称，但 CTR 只用加密方向。
void addRoundKey(std::uint8_t state[16], const std::uint8_t* key) {
    for (int i = 0; i < 16; ++i) {
        state[i] ^= key[i];
    }
}

}  // namespace

// [L3] Aes256 构造函数：执行 AES-256 密钥扩展。
// 参数：key 32 字节主密钥（只读）。副作用：填满 roundKey_[0..239]。
// 算法：前 32 字节直接拷贝；之后每 4 字节生成一个字，
//       generated % 32 == 0 时做 RotWord+SubWord+Rcon，% 32 == 16 时只做 SubWord，
//       再与 generated-32 位置的旧字异或。
// [L4] 240 字节 = 60 个 32 位字；密钥 8 个字，共扩展 52 个新字。
// [L4] temp[0..3] 先取上一轮的最后一个字；轮常量 rcon 在第一个分支异或到首字节，
//      之后 rcon = xtime(rcon) 逐轮更新。
Aes256::Aes256(const std::uint8_t key[32]) {
    std::memcpy(roundKey_, key, 32);
    int generated = 32;
    std::uint8_t rcon = 1;
    std::uint8_t temp[4];
    while (generated < 240) {
        std::memcpy(temp, roundKey_ + generated - 4, 4);
        if (generated % 32 == 0) {
            const std::uint8_t first = temp[0];
            temp[0] = kSbox[temp[1]];
            temp[1] = kSbox[temp[2]];
            temp[2] = kSbox[temp[3]];
            temp[3] = kSbox[first];
            temp[0] ^= rcon;
            rcon = xtime(rcon);
        } else if (generated % 32 == 16) {
            for (int i = 0; i < 4; ++i) {
                temp[i] = kSbox[temp[i]];
            }
        }
        for (int i = 0; i < 4; ++i) {
            roundKey_[generated] =
                static_cast<std::uint8_t>(roundKey_[generated - 32] ^ temp[i]);
            ++generated;
        }
    }
}

// [L5] 密钥扩展小结：只依赖固定 S 盒与 xtime，不分配堆内存；
// 扩展结果缓存到 roundKey_，后续每个分组加密只需按偏移取轮密钥。

// [L3] encryptBlock：AES-256 单分组加密。
// 流程：初始 AddRoundKey -> 13 轮完整轮函数 -> 第 14 轮（无 MixColumns）。
// [L4] roundKey_ + round*16 是“指针算术”：第 round 个轮密钥的起始地址。
// [L4] 循环 round=1..13，最后单独做 14 轮，因为 AES 最后一轮不调用 MixColumns。
// [L4] 状态先 memcpy 输入到本地数组，避免直接读写调用方缓冲；
//      加密完成后 memcpy 回 output。
void Aes256::encryptBlock(const std::uint8_t input[16], std::uint8_t output[16]) const {
    std::uint8_t state[16];
    std::memcpy(state, input, 16);
    addRoundKey(state, roundKey_);
    for (int round = 1; round < 14; ++round) {
        subBytes(state);
        shiftRows(state);
        mixColumns(state);
        addRoundKey(state, roundKey_ + round * 16);
    }
    subBytes(state);
    shiftRows(state);
    addRoundKey(state, roundKey_ + 14 * 16);
    std::memcpy(output, state, 16);
}

// [L5] encryptBlock 小结：纯函数式变换（除局部状态外不写外部），
// 同样输入与轮密钥必得同样输出，是 CTR 密钥流可重现的基础。

// [L3] aes256CtrCrypt：CTR 模式加解密。
// 流程：构造 Aes256 -> 复制 iv 到 counter -> 对每个 16 字节块
//       加密 counter 得密钥流，与输入 XOR，然后计数器加一。
// 参数：见 aes.h。返回：无。
// [L4] block = min(16, size-offset)：最后一块可能不足 16 字节，只 XOR 有效字节。
// [L4] 计数器加一从下标 15 向 8 借位（大端），只递增低 64 位；
//      ++counter[i] 溢出为 0 时继续向高位进位，非零即停止。
// [L4] 同一 key+iv 下重复使用会重用密钥流，CTR 安全性要求 iv 不重复。
void aes256CtrCrypt(const std::uint8_t key[32], const std::uint8_t iv[16],
                    const std::uint8_t* input, std::size_t size, std::uint8_t* output) {
    const Aes256 aes(key);
    std::uint8_t counter[16];
    std::memcpy(counter, iv, 16);
    std::uint8_t keystream[16];
    std::size_t offset = 0;
    while (offset < size) {
        aes.encryptBlock(counter, keystream);
        const std::size_t block = size - offset < 16 ? size - offset : 16;
        for (std::size_t i = 0; i < block; ++i) {
            output[offset + i] = static_cast<std::uint8_t>(input[offset + i] ^ keystream[i]);
        }
        offset += block;
        for (int i = 15; i >= 8; --i) {
            if (++counter[i] != 0) {
                break;
            }
        }
    }
}

// [L5] aes256CtrCrypt 小结：加密与解密完全相同；输入输出等长，不引入填充。
// 注意：CTR 本身不提供完整性/认证，cuc5 的 CRC 只能查随机损坏。

// [L3] crc32：标准反射 CRC-32。
// 流程：初值 0xffffffff -> 每字节先异或进 crc，再逐位处理 8 次 -> 末尾取反。
// [L4] (crc & 1u) 判断最低位；为 1 时右移并异或反射多项式 0xEDB88320，
//      否则只右移；这是查表法的逐位等价实现。
// [L4] 0xffffffffu / 0xedb88320u 的 u 后缀保证按无符号 32 位运算，
//      避免有符号右移或溢出未定义行为。
// [L5] 返回值是标准 CRC-32（与 zlib 一致），用于 package.cpp 的密文损坏检测。
std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 1u) != 0) {
                crc = (crc >> 1) ^ 0xedb88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

}  // namespace v5
}  // namespace uc
