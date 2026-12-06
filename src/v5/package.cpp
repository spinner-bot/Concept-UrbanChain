// ============================================================================
// [L1] 文件：v5/package.cpp
// 模块：v5 · cuc5 单文件包
// 职责：实现 cuc5 容器的打包/解包：
//       1) 把四段 JSON 组装成一个负载；
//       2) 可选 MSZIP 压缩；
//       3) AES-256-CTR 加密；
//       4) 计算 CRC-32 并写出带文件头的容器；
//       5) 读取时校验头、CRC，解密、解压、解析并回填 Network/CityMeta。
// 依赖：v5/package.h、v5/export_file.h、v5/aes.h、v5/json.h、
//       标准库 <cstdint>/<cstring>/<filesystem>/<fstream>/<random>/<string>/<vector>，
//       Windows 下 <windows.h>/<compressapi.h>（MSZIP）。
// 关系：上层保存/加载城市；城市数据的文本转换由 city_io 完成。
// 关键概念：
//   - 文件头多字节整数统一小端；
//   - 加密只保护负载，文件头（含 CRC、大小、IV）是明文；
//   - CRC 校验的是密文，解密前即可发现损坏；
//   - 级别 B：内置固定密钥，只做“防误读/防随手改”，不是强加密。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] 本文件实现 package.h 的接口。
#include "v5/package.h"
// [L4] export_file.h：最终写盘用 writeExportFile，它负责原子替换与符号链接处理。
#include "v5/export_file.h"

// [L4] <cstdint>：固定宽度整数，保证文件头字段宽度确定。
#include <cstdint>
// [L4] <cstring>：memcmp/memcpy，比较魔数、复制 IV。
#include <cstring>
// [L4] <filesystem>：std::filesystem::u8path，正确处理 UTF-8 路径。
#include <filesystem>
// [L4] <fstream>：std::ifstream 读取整文件、判断文件是否可打开。
#include <fstream>
// [L4] <random>：std::random_device 生成随机 IV；不是密码学安全随机源。
#include <random>
// [L4] <string>：路径、错误文本。
#include <string>
// [L4] <vector>：字节缓冲区；std::vector<std::uint8_t> 自动管理内存（RAII）。
#include <vector>

// [L4] aes.h：AES-256-CTR 加解密与 CRC-32。
#include "v5/aes.h"
// [L4] json.h：组装/解析 cuc5 负载使用的 JsonValue。
#include "v5/json.h"

// [L4] #ifdef _WIN32：MSZIP 压缩依赖 Windows Compression API，其它平台走降级实现。
#ifdef _WIN32
// [L4] WIN32_LEAN_AND_MEAN：裁剪 <windows.h>，减少不需要的定义与编译时间。
#define WIN32_LEAN_AND_MEAN
// [L4] #pragma warning(push, 0)：临时关闭系统头（compressapi.h）的警告。
#pragma warning(push, 0)
// [L4] <windows.h>：Windows 基础 API 与类型（BOOL/SIZE_T 等）。
#include <windows.h>
// [L4] <compressapi.h>：Compress/Decompress 及 MSZIP 算法常量。
#include <compressapi.h>
// [L4] #pragma warning(pop)：恢复之前的警告等级。
#pragma warning(pop)
// [L4] #endif：结束平台条件编译。
#endif

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式子命名空间。
namespace v5 {
// [L4] 匿名命名空间：文件头常量、字节序工具、压缩/读文件助手仅本 .cpp 可见。
namespace {

// [L4] kMagic：4 字节魔数 'C','U','C','5'；读完前 4 字节即可识别 cuc5。
constexpr char kMagic[4] = {'C', 'U', 'C', '5'};
// [L4] kVersion=1：文件格式版本；读取时不匹配直接拒绝，避免误读旧/新格式。
constexpr std::uint16_t kVersion = 1;
// [L4] kFlagCompressed=1：flags 的最低位表示负载是否经过 MSZIP 压缩。
constexpr std::uint16_t kFlagCompressed = 1;

// 内置密钥（级别 B）：恰好 32 字节。未来可替换为密码派生密钥（级别 C）。
// [L4] kPackageKey：级别 B 的内置 AES-256 密钥，恰好 32 字节。
//      注意：密钥硬编码在二进制里，任何人拿到程序都能解密；只用于课程演示。
//      未来级别 C 可改为用户密码派生密钥。
constexpr std::uint8_t kPackageKey[32] = {
    'C', 'U', 'C', '5', '-', 'C', 'i', 't',
    'y', '-', 'P', 'a', 'c', 'k', 'a', 'g',
    'e', '-', 'K', 'e', 'y', '-', '2', '0',
    '2', '6', '-', '1', '1', '-', '3', '0',
};

// [L3] putU16：把 16 位整数按小端序追加到字节缓冲。
// [L4] value & 0xff 取低字节先写；value >> 8 取高字节后写，即“低位在前”。
void putU16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
}

// [L3] putU32：把 32 位整数按小端序追加（4 字节，低字节在前）。
// [L4] 循环 i=0..3，每次 (value >> (i*8)) & 0xff 取第 i 个字节。
//      static_cast<std::uint8_t> 截断成 8 位再 push。
void putU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xff));
    }
}

// [L3] readU16：从字节缓冲的 offset 处读一个小端 16 位整数。
// 前提：调用方已保证 offset+1 < data.size()（读取前先校验文件头长度）。
// [L4] data[offset] 是低字节；data[offset+1] << 8 是高字节；按位或拼起来。
//      static_cast<std::uint16_t> 防止移位结果按 int 处理时符号扩展。
std::uint16_t readU16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset] |
                                      (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

// [L3] readU32：从 offset 处读小端 32 位整数。
// [L4] 逐字节 value |= byte << (i*8)，i=0 是最低字节。
// [L4] offset + static_cast<std::size_t>(i) 把 int 下标转成 size_t，避免符号/无符号混用。
std::uint32_t readU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(data[offset + static_cast<std::size_t>(i)])
                 << (i * 8);
    }
    return value;
}

#ifdef _WIN32
// [L3] compressMszip：用 Windows Compression API 做 MSZIP 压缩。
// 参数：input 输入字节；output 输出缓冲（会 resize）；error 可选错误输出。
// 返回：成功 true，失败 false。副作用：写 *output 与 *error。
// 算法：先查询所需大小（传 nullptr/0），再按该大小分配并真正压缩。
// [L4] 两句 Compress 调用是常见的 Windows API “两趟”模式：
//      第二次的 written 才是实际长度，最后 resize(written) 去掉多余容量。
// [L4] CloseCompressor 放在每个返回路径：这是 RAII 的手动等价写法，
//      保证句柄不泄漏（系统 API 没有 C++ 析构器）。
bool compressMszip(std::vector<std::uint8_t>& input,
                   std::vector<std::uint8_t>* output, std::string* error) {
    COMPRESSOR_HANDLE compressor = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &compressor)) {
        if (error != nullptr) {
            *error = "CreateCompressor failed";
        }
        return false;
    }
    SIZE_T required = 0;
    Compress(compressor, input.data(), input.size(), nullptr, 0, &required);
    if (required == 0) {
        CloseCompressor(compressor);
        if (error != nullptr) {
            *error = "MSZIP size query failed";
        }
        return false;
    }
    output->resize(required);
    SIZE_T written = 0;
    const BOOL ok = Compress(compressor, input.data(), input.size(), output->data(),
                             output->size(), &written);
    CloseCompressor(compressor);
    if (!ok) {
        if (error != nullptr) {
            *error = "MSZIP compression failed";
        }
        return false;
    }
    output->resize(written);
    return true;
}

// [L3] decompressMszip：MSZIP 解压，结构与 compressMszip 对称。
// 参数：input 压缩字节；output 解压缓冲；error 可选错误输出。
// 返回：成功 true，失败 false。
// [L4] 同样先查询 required 再分配；required==0 被视为失败（空/损坏输入）。
bool decompressMszip(std::vector<std::uint8_t>& input,
                     std::vector<std::uint8_t>* output, std::string* error) {
    DECOMPRESSOR_HANDLE decompressor = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &decompressor)) {
        if (error != nullptr) {
            *error = "CreateDecompressor failed";
        }
        return false;
    }
    SIZE_T required = 0;
    Decompress(decompressor, input.data(), input.size(), nullptr, 0, &required);
    if (required == 0) {
        CloseDecompressor(decompressor);
        if (error != nullptr) {
            *error = "MSZIP decompression size query failed";
        }
        return false;
    }
    output->resize(required);
    SIZE_T written = 0;
    const BOOL ok = Decompress(decompressor, input.data(), input.size(), output->data(),
                               output->size(), &written);
    CloseDecompressor(decompressor);
    if (!ok) {
        if (error != nullptr) {
            *error = "MSZIP decompression failed";
        }
        return false;
    }
    output->resize(written);
    return true;
}
// [L5] 压缩助手小结：只在 Windows 上可用；失败不抛异常，由调用方决定
// 是否退回“不压缩”仍有可用的包（writeCuc5File 正是这么做的）。

// [L4] #else：非 Windows 平台没有实现的压缩助手，返回错误。
#else
// [L3] compressMszip（非 Windows 降级版）：总是返回 false 并写 error。
// 结果：writeCuc5File 会跳过压缩，写出未压缩但仍加密的包。
bool compressMszip(std::vector<std::uint8_t>&, std::vector<std::uint8_t>*,
                   std::string* error) {
    if (error != nullptr) {
        *error = "compression is unavailable on this platform";
    }
    return false;
}

// [L3] decompressMszip（非 Windows 降级版）：总是返回 false 并写 error。
// 结果：读取压缩过的 cuc5 会失败并提示平台不支持。
bool decompressMszip(std::vector<std::uint8_t>&, std::vector<std::uint8_t>*,
                     std::string* error) {
    if (error != nullptr) {
        *error = "compression is unavailable on this platform";
    }
    return false;
}
// [L4] #endif：结束压缩助手的平台条件编译。
#endif

// [L3] readFile：把整个文件读进字节向量。
// 参数：path 文件路径；data 输出（会 resize）；error 可选错误输出。
// 返回：成功 true，失败 false。副作用：分配 data 并读盘。
// [L4] std::filesystem::u8path 把 UTF-8 路径转成平台路径，兼容中文/非 ASCII。
// [L4] seekg 到末尾 + tellg 求大小，再 seekg 回开头；size < 0 表示读取失败。
// [L4] reinterpret_cast<char*>(data->data())：底层是字节，但 read 要 char*。
// [L5] 注意：读取过程中不检查 read 是否完整；后续读取会因长度/CRC 校验兜底。
bool readFile(const std::string& path, std::vector<std::uint8_t>* data, std::string* error) {
    std::ifstream input(std::filesystem::u8path(path), std::ios::binary);
    if (!input) {
        if (error != nullptr) {
            *error = "cannot open " + path;
        }
        return false;
    }
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    input.seekg(0, std::ios::beg);
    if (size < 0) {
        if (error != nullptr) {
            *error = "cannot read " + path;
        }
        return false;
    }
    data->resize(static_cast<std::size_t>(size));
    if (size > 0) {
        input.read(reinterpret_cast<char*>(data->data()), size);
    }
    return true;
}

// [L3] fillRandom：用 std::random_device 填充随机字节（用于生成 IV）。
// [L4] device() & 0xff 截取低 8 位；random_device 不保证密码学安全，
//      但课程场景下足以让每次导出的 IV 不同。
void fillRandom(std::uint8_t* buffer, std::size_t size) {
    std::random_device device;
    for (std::size_t i = 0; i < size; ++i) {
        buffer[i] = static_cast<std::uint8_t>(device() & 0xff);
    }
}

// [L4] } 匿名命名空间结束：以上 helper 只在 package.cpp 内可见。
}  // namespace

// [L3] writeCuc5File：打包并写出 cuc5 文件。
// 参数：见 package.h。返回：成功 true，失败 false（错误见 *error）。
// 流程：
//   1) 用 Network 修正 meta 的站点/线路数量，补默认 nearestX；
//   2) 组装 JSON 负载：format/version/manifest/map/stations/network；
//   3) 尝试 MSZIP 压缩，只有压缩后更小才采用并置压缩标志；
//   4) 生成随机 IV，AES-256-CTR 加密存储字节；
//   5) 计算密文 CRC-32，拼接文件头并调用 writeExportFile 原子落盘。
// [L4] resolved 是 meta 的副本，避免修改调用方的常量对象。
// [L4] static_cast<int>(network.lines().size())：size() 是 size_t，转 int 存元信息。
// [L4] std::vector<std::uint8_t> raw(payloadText.begin(), payloadText.end())：
//      把字符串迭代器区间复制成字节向量。
// [L4] static_cast<std::vector<std::uint8_t>&&>(compressedBytes) 把左值转右值，
//      触发 vector 移动赋值，避免再复制一份压缩数据。
// [L4] 文件头字段写入顺序必须与 readCuc5File 的偏移一致：
//      magic(0) version(4) flags(6) originalSize(8) storedSize(12) crc(16) iv(20)。
// [L5] 小结：输出是一个“头 + 密文”的字节串；任何一步失败都返回 false，
// 由调用方决定是否提示用户。
bool writeCuc5File(const std::string& filePath, const Network& network, const CityMeta& meta,
                   std::string* error) {
    CityMeta resolved = meta;
    resolved.stationCount = network.map().stationCount();
    resolved.lineCount = static_cast<int>(network.lines().size());
    if (resolved.nearestX <= 0) {
        resolved.nearestX = defaultNearestX(resolved.stationCount);
    }

    JsonValue payload = JsonValue::makeObject();
    payload.set("format", JsonValue::makeString("cuc5-payload"));
    payload.set("version", JsonValue::makeNumber(1));
    payload.set("manifest", JsonValue::makeString(manifestToJson(resolved)));
    payload.set("map", JsonValue::makeString(mapToJson(network.map())));
    payload.set("stations", JsonValue::makeString(stationsToJson(
                                 network.map(), resolved.nearestX)));
    payload.set("network", JsonValue::makeString(networkToJson(network)));
    const std::string payloadText = jsonToString(payload);
    std::vector<std::uint8_t> raw(payloadText.begin(), payloadText.end());

    std::vector<std::uint8_t> stored = raw;
    bool compressed = false;
    std::vector<std::uint8_t> compressedBytes;
    std::string compressionError;
    if (compressMszip(raw, &compressedBytes, &compressionError) &&
        compressedBytes.size() < raw.size()) {
        stored = static_cast<std::vector<std::uint8_t>&&>(compressedBytes);
        compressed = true;
    }

    std::uint8_t iv[16];
    fillRandom(iv, sizeof(iv));
    std::vector<std::uint8_t> encrypted(stored.size());
    if (!stored.empty()) {
        aes256CtrCrypt(kPackageKey, iv, stored.data(), stored.size(), encrypted.data());
    }
    const std::uint32_t checksum = crc32(encrypted.data(), encrypted.size());

    std::vector<std::uint8_t> file;
    file.insert(file.end(), kMagic, kMagic + 4);
    putU16(file, kVersion);
    putU16(file, compressed ? kFlagCompressed : 0);
    putU32(file, static_cast<std::uint32_t>(raw.size()));
    putU32(file, static_cast<std::uint32_t>(encrypted.size()));
    putU32(file, checksum);
    file.insert(file.end(), iv, iv + sizeof(iv));
    file.insert(file.end(), encrypted.begin(), encrypted.end());
    const std::string_view bytes(reinterpret_cast<const char*>(file.data()), file.size());
    return writeExportFile(filePath, bytes, error);
}

// [L3] readCuc5File：读取并解析 cuc5 文件。
// 参数：filePath；network 输出；meta 可为 nullptr；error 可选。
// 返回：成功 true，失败 false。
// 流程：
//   1) 读整个文件；检查长度与魔数；
//   2) 校验版本；
//   3) 读 flags/originalSize/storedSize/checksum，并做尺寸合理性检查；
//   4) 校验密文 CRC；
//   5) 解密；按 flags 决定是否解压；
//   6) 校验解压后大小，解析 JSON，取四段；
//   7) 分别从四段 JSON 回填 CityMeta/Map/Network。
// [L4] headerSize = 4+2+2+4+4+4+16 = 36，是所有文件头字段的总长度。
// [L4] storedSize > file.size() - headerSize：防止声明的密文长度超出实际文件。
// [L4] originalSize > 256MB：限制解压后大小，避免压缩炸弹耗尽内存。
// [L4] storedSize > originalSize*2 + 4096：上限保护，防止异常头导致超大分配；
//      static_cast<uint64_t> 防止 32 位乘法溢出。
// [L4] iv = file.data()+20，payload = file.data()+headerSize；指针算术定位。
// [L4] CRC 在解密前对密文计算，能先发现传输/存储损坏。
// [L4] (flags & kFlagCompressed) != 0：按位与取出压缩标志位。
// [L4] 解压后 raw.size() 必须等于头里的 originalSize，防止头被篡改导致误解析。
// [L5] 小结：所有失败路径都设置 *error 并返回 false；成功时 network 被完整覆盖，
// meta 非空时写入修正后的元信息。
bool readCuc5File(const std::string& filePath, Network& network, CityMeta* meta,
                  std::string* error) {
    std::vector<std::uint8_t> file;
    if (!readFile(filePath, &file, error)) {
        return false;
    }
    constexpr std::size_t headerSize = 4 + 2 + 2 + 4 + 4 + 4 + 16;
    if (file.size() < headerSize || std::memcmp(file.data(), kMagic, 4) != 0) {
        if (error != nullptr) {
            *error = "not a cuc5 package";
        }
        return false;
    }
    const std::uint16_t version = readU16(file, 4);
    if (version != kVersion) {
        if (error != nullptr) {
            *error = "unsupported cuc5 version";
        }
        return false;
    }
    const std::uint16_t flags = readU16(file, 6);
    const std::uint32_t originalSize = readU32(file, 8);
    const std::uint32_t storedSize = readU32(file, 12);
    const std::uint32_t expectedChecksum = readU32(file, 16);
    if (storedSize > file.size() - headerSize ||
        originalSize > 256u * 1024u * 1024u ||
        static_cast<std::uint64_t>(storedSize) >
            static_cast<std::uint64_t>(originalSize) * 2u + 4096u) {
        if (error != nullptr) {
            *error = "corrupted cuc5 header";
        }
        return false;
    }
    const std::uint8_t* iv = file.data() + 20;
    const std::uint8_t* payload = file.data() + headerSize;
    if (crc32(payload, storedSize) != expectedChecksum) {
        if (error != nullptr) {
            *error = "cuc5 checksum mismatch";
        }
        return false;
    }

    std::vector<std::uint8_t> decrypted(storedSize);
    if (storedSize > 0) {
        aes256CtrCrypt(kPackageKey, iv, payload, storedSize, decrypted.data());
    }
    std::vector<std::uint8_t> raw;
    if ((flags & kFlagCompressed) != 0) {
        if (!decompressMszip(decrypted, &raw, error)) {
            return false;
        }
    } else {
        raw = static_cast<std::vector<std::uint8_t>&&>(decrypted);
    }
    if (raw.size() != originalSize) {
        if (error != nullptr) {
            *error = "cuc5 payload size mismatch";
        }
        return false;
    }

    JsonValue root;
    std::string parseError;
    if (!parseJson(std::string(raw.begin(), raw.end()), &root, &parseError)) {
        if (error != nullptr) {
            *error = "invalid cuc5 payload: " + parseError;
        }
        return false;
    }
    const JsonValue* manifestField = root.find("manifest");
    const JsonValue* mapField = root.find("map");
    const JsonValue* stationsField = root.find("stations");
    const JsonValue* networkField = root.find("network");
    if (manifestField == nullptr || mapField == nullptr ||
        stationsField == nullptr || networkField == nullptr) {
        if (error != nullptr) {
            *error = "cuc5 payload is missing sections";
        }
        return false;
    }

    CityMeta local;
    if (!manifestFromJson(manifestField->stringOr(""), &local, error)) {
        return false;
    }
    if (!mapFromJson(mapField->stringOr(""), network.map(), error)) {
        return false;
    }
    int nearestX = 0;
    if (!stationsFromJson(stationsField->stringOr(""), network.map(), &nearestX, error)) {
        return false;
    }
    if (!networkFromJson(networkField->stringOr(""), network, error)) {
        return false;
    }
    local.stationCount = network.map().stationCount();
    local.lineCount = static_cast<int>(network.lines().size());
    local.nearestX = nearestX > 0 ? nearestX : defaultNearestX(local.stationCount);
    if (meta != nullptr) {
        *meta = local;
    }
    return true;
}

// [L3] isCuc5File：只读文件开头 4 字节与 kMagic 比较。
// 返回：是 cuc5 返回 true，否则 false；不写 error（用于“可能不是”的探测）。
// [L4] input.read(magic,4) 后 gcount()==4 才算读满，防止短文件误判。
// [L4] std::memcmp(magic, kMagic, 4) == 0 判断 4 字节魔数完全相同。
bool isCuc5File(const std::string& filePath) {
    std::ifstream input(std::filesystem::u8path(filePath), std::ios::binary);
    if (!input) {
        return false;
    }
    char magic[4] = {};
    input.read(magic, 4);
    return input.gcount() == 4 && std::memcmp(magic, kMagic, 4) == 0;
}

}  // namespace v5
}  // namespace uc
