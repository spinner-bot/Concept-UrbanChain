#include "v5/aes.h"

#include <cstring>

namespace uc {
namespace v5 {
namespace {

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

std::uint8_t xtime(std::uint8_t value) {
    return static_cast<std::uint8_t>((value << 1) ^ ((value >> 7) * 0x1b));
}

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

void subBytes(std::uint8_t state[16]) {
    for (int i = 0; i < 16; ++i) {
        state[i] = kSbox[state[i]];
    }
}

void shiftRows(std::uint8_t state[16]) {
    std::uint8_t copy[16];
    std::memcpy(copy, state, 16);
    for (int row = 1; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            state[column * 4 + row] = copy[((column + row) % 4) * 4 + row];
        }
    }
}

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

void addRoundKey(std::uint8_t state[16], const std::uint8_t* key) {
    for (int i = 0; i < 16; ++i) {
        state[i] ^= key[i];
    }
}

}  // namespace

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
