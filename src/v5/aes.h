#pragma once

#include <cstddef>
#include <cstdint>

namespace uc {
namespace v5 {

// 自写 AES-256 分组加密（ECB 单块），用于 CTR 模式的封装。
class Aes256 {
public:
    explicit Aes256(const std::uint8_t key[32]);

    void encryptBlock(const std::uint8_t input[16], std::uint8_t output[16]) const;

private:
    std::uint8_t roundKey_[240];
};

// AES-256-CTR 加解密（同一函数即可逆）。
void aes256CtrCrypt(const std::uint8_t key[32], const std::uint8_t iv[16],
                    const std::uint8_t* input, std::size_t size, std::uint8_t* output);

// 标准 CRC-32（多项式 0xEDB88320）。
std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

}  // namespace v5
}  // namespace uc
