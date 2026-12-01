#include "v5/package.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "v5/aes.h"
#include "v5/json.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#pragma warning(push, 0)
#include <windows.h>
#include <compressapi.h>
#pragma warning(pop)
#endif

namespace uc {
namespace v5 {
namespace {

constexpr char kMagic[4] = {'C', 'U', 'C', '5'};
constexpr std::uint16_t kVersion = 1;
constexpr std::uint16_t kFlagCompressed = 1;

// 内置密钥（级别 B）：恰好 32 字节。未来可替换为密码派生密钥（级别 C）。
constexpr std::uint8_t kPackageKey[32] = {
    'C', 'U', 'C', '5', '-', 'C', 'i', 't',
    'y', '-', 'P', 'a', 'c', 'k', 'a', 'g',
    'e', '-', 'K', 'e', 'y', '-', '2', '0',
    '2', '6', '-', '1', '1', '-', '3', '0',
};

void putU16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
}

void putU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xff));
    }
}

std::uint16_t readU16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset] |
                                      (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

std::uint32_t readU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(data[offset + static_cast<std::size_t>(i)])
                 << (i * 8);
    }
    return value;
}

#ifdef _WIN32
bool compressMszip(const std::vector<std::uint8_t>& input,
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

bool decompressMszip(const std::vector<std::uint8_t>& input,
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
#else
bool compressMszip(const std::vector<std::uint8_t>&, std::vector<std::uint8_t>*,
                   std::string* error) {
    if (error != nullptr) {
        *error = "compression is unavailable on this platform";
    }
    return false;
}

bool decompressMszip(const std::vector<std::uint8_t>&, std::vector<std::uint8_t>*,
                     std::string* error) {
    if (error != nullptr) {
        *error = "compression is unavailable on this platform";
    }
    return false;
}
#endif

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

bool writeFile(const std::string& path, const std::vector<std::uint8_t>& data,
               std::string* error) {
    namespace fs = std::filesystem;
    const auto fail = [&](const std::string& reason) {
        if (error != nullptr) *error = "cannot export " + path + ": " + reason;
        return false;
    };
    fs::path target = fs::u8path(path);
    std::error_code ec;
    fs::file_status status = fs::symlink_status(target, ec);
    // Follow the user's link, as opening the destination directly used to do.
    for (int depth = 0; fs::is_symlink(status); ++depth) {
        if (depth >= 40) return fail("too many symbolic links");
        const auto next = fs::read_symlink(target, ec);
        if (ec) return fail(ec.message());
        target = target.parent_path() / next;
        status = fs::symlink_status(target, ec);
    }
    if (ec && ec != std::errc::no_such_file_or_directory) return fail(ec.message());
    const bool replacing = fs::exists(status);
    if (replacing) {
        if (!fs::is_regular_file(status)) return fail("destination is not a file");
        const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
        if ((status.permissions() & writable) == fs::perms::none) return fail("destination is read-only");
    }

    // Reserving a directory is exclusive even when several processes export simultaneously.
    std::random_device random;
    fs::path staging;
    for (unsigned attempt = 0; ; ++attempt) {
        staging = target.parent_path() /
                  (".uc-export-" + std::to_string(random()) + "-" + std::to_string(attempt));
        if (fs::create_directory(staging, ec)) break;
        if (ec && ec != std::errc::file_exists) return fail(ec.message());
    }
    const auto temporary = staging / "payload";
    const auto publish = [&]() {
#ifndef _WIN32
        fs::permissions(staging, fs::perms::owner_all, ec);
        if (ec) return fail(ec.message());
#endif
        std::ofstream output(temporary, std::ios::binary);
        if (!output) return fail("cannot open temporary file");
        output.write(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::streamsize>(data.size()));
        output.close();
        if (!output) return fail("cannot finish writing temporary file");
        if (replacing) {
            fs::permissions(temporary, status.permissions(), ec);
            if (ec) return fail(ec.message());
        }
        // Both paths share the destination filesystem. No reader observes a partial package.
        fs::rename(temporary, target, ec);
        if (ec) return fail(ec.message());
        return true;
    };
    const bool written = publish();
    fs::remove(temporary, ec);
    fs::remove(staging, ec);
    return written;
}

void fillRandom(std::uint8_t* buffer, std::size_t size) {
    std::random_device device;
    for (std::size_t i = 0; i < size; ++i) {
        buffer[i] = static_cast<std::uint8_t>(device() & 0xff);
    }
}

}  // namespace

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
    const std::vector<std::uint8_t> raw(payloadText.begin(), payloadText.end());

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
    return writeFile(filePath, file, error);
}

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
