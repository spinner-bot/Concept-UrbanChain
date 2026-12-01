#include "v5/city_directory.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>

#include "v5/city_file_lock.h"

namespace uc::v5 {
namespace {

namespace fs = std::filesystem;
struct Component {
    const char* name;
    std::string CityFiles::*text;
};
constexpr Component components[] = {
    {"map.cuc5m", &CityFiles::map}, {"stations.cuc5s", &CityFiles::stations},
    {"network.cuc5n", &CityFiles::network}, {"manifest.json", &CityFiles::manifest}
};
constexpr char workName[] = ".uc-city-stage";
constexpr char activeName[] = ".uc-city-publishing";
constexpr char signature[] = "UrbanChain-directory-save-v1";

fs::path entry(const fs::path& dir, const char* prefix, const char* name) {
    return dir / (std::string(prefix) + name);
}

bool present(const fs::path& path) {
    return fs::exists(fs::symlink_status(path));
}

bool isTransaction(const fs::path& dir) {
    return fs::is_directory(fs::symlink_status(dir)) &&
           fs::is_directory(fs::symlink_status(dir / signature));
}

void clearWork(const fs::path& work) {
    if (!present(work)) return;
    if (!isTransaction(work)) {
        // The process can stop immediately after mkdir or after removing the signature.
        if (fs::is_directory(fs::symlink_status(work)) && fs::is_empty(work)) {
            fs::remove(work);
            return;
        }
        throw std::runtime_error("reserved city staging path is occupied: " + work.u8string());
    }
    // Remove only our fixed filenames. Never traverse an unknown directory or link.
    for (const auto& part : components) {
        for (const char* prefix : {"new-", "old-", "restore-"}) {
            const auto path = entry(work, prefix, part.name);
            if (fs::is_regular_file(fs::symlink_status(path))) fs::remove(path);
        }
    }
    fs::remove(work / signature);
    fs::remove(work);
}

fs::path writeTarget(fs::path path) {
    for (int depth = 0; fs::is_symlink(fs::symlink_status(path)); ++depth) {
        if (depth == 40) throw std::runtime_error("too many links in city file: " + path.u8string());
        path = path.parent_path() / fs::read_symlink(path);
    }
    return path;
}

void keepCopy(const fs::path& source, const fs::path& copy) {
#ifndef _WIN32
    std::error_code ec;
    fs::create_hard_link(source, copy, ec);
    if (!ec) return;
#endif
    // A Windows handle without FILE_SHARE_DELETE can also pin another hard link.
    fs::copy_file(source, copy);
}

void writeText(const fs::path& path, const std::string& text) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close();
    if (!stream) throw std::runtime_error("cannot finish writing " + path.u8string());
}

void prepare(const fs::path& root, const fs::path& work, const CityFiles& files) {
    if (!fs::create_directory(work)) throw std::runtime_error("city staging directory is occupied");
    fs::create_directory(work / signature);
#ifndef _WIN32
    fs::permissions(work, fs::perms::owner_all);
#endif
    constexpr auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    for (const auto& part : components) {
        const auto target = writeTarget(root / part.name);
        const auto status = fs::status(target);
        const auto next = entry(work, "new-", part.name);
        if (fs::exists(status)) {
            if (!fs::is_regular_file(status)) throw std::runtime_error("expected city file: " + target.u8string());
            if ((status.permissions() & writable) == fs::perms::none ||
                !std::ofstream(target, std::ios::binary | std::ios::app)) {
                throw std::runtime_error("city file is read-only: " + target.u8string());
            }
            keepCopy(target, entry(work, "old-", part.name));
        }
        writeText(next, files.*part.text);
        if (fs::exists(status)) fs::permissions(next, status.permissions());
    }
}

bool uncommitted(const fs::path& active) {
    if (!present(active)) return false;
    if (!isTransaction(active)) throw std::runtime_error("invalid city save journal: " + active.u8string());
    return present(entry(active, "new-", "manifest.json"));
}

void recover(const fs::path& root) {
    const auto work = root / workName;
    const auto active = root / activeName;
    clearWork(work);
    if (!present(active)) return;
    if (uncommitted(active)) {
        for (const auto& part : components) {
            if (present(entry(active, "new-", part.name))) continue;  // Never published.
            const auto old = entry(active, "old-", part.name);
            const auto target = writeTarget(root / part.name);
            if (present(old)) {
                // Retain the entire old snapshot even if this recovery is itself interrupted.
                const auto restoring = entry(active, "restore-", part.name);
                if (present(restoring)) fs::remove(restoring);
                keepCopy(old, restoring);
                fs::rename(restoring, target);
            } else {
                fs::remove(target);  // This component did not exist before the save.
            }
        }
    }
    fs::rename(active, work);
    clearWork(work);
}

bool readFiles(const fs::path& root, CityFiles& files) {
    const auto active = root / activeName;
    const bool journal = isTransaction(active);
    const bool previous = journal && present(entry(active, "new-", "manifest.json"));
    for (const auto& part : components) {
        const auto path = previous ? entry(active, "old-", part.name) : root / part.name;
        auto& text = files.*part.text;
        text.resize(fs::file_size(path));
        std::ifstream input(path, std::ios::binary);
        input.read(text.data(), static_cast<std::streamsize>(text.size()));
        if (!input) throw std::runtime_error("cannot read " + path.u8string());
    }
    return journal;
}

// Compare the exact bytes read by this workspace. Timestamps, sizes and
// manifest-only changes cannot identify all edits made by older applications.
bool matchesSavedFiles(const fs::path& root, const CityFiles& expected) {
    std::array<char, 32768> buffer;
    for (const auto& part : components) {
        const auto path = root / part.name;
        const auto& text = expected.*part.text;
        if (!fs::is_regular_file(path) || fs::file_size(path) != text.size()) return false;
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("cannot read " + path.u8string());
        for (size_t offset = 0; offset < text.size();) {
            const size_t count = std::min(buffer.size(), text.size() - offset);
            if (!input.read(buffer.data(), static_cast<std::streamsize>(count))) {
                throw std::runtime_error("cannot read " + path.u8string());
            }
            if (!std::equal(buffer.data(), buffer.data() + count, text.data() + offset)) return false;
            offset += count;
        }
    }
    return true;
}

bool readConsistently(const fs::path& root, CityFiles& files) {
    CityFileLock lock;
    if (!lock.acquire(root, false)) {
        // A first writer can arrive while a legacy directory is being read.
        bool journal;
        try {
            journal = readFiles(root, files);
        } catch (...) {
            if (!lock.acquire(root, false)) throw;
            return readFiles(root, files);
        }
        if (!lock.acquire(root, false)) return journal;
    }
    return readFiles(root, files);
}

}  // namespace

bool readCityFiles(const fs::path& root, CityFiles& files, std::string* error) {
    try {
        if (readConsistently(root, files)) {
            // A writable reopen repairs the public files for legacy readers as well.
            // Keep the complete snapshot available when this user has read-only access.
            try {
                CityFileLock repairLock;
                repairLock.acquire(root, true);
                if (isTransaction(root / activeName)) recover(root);
            } catch (const std::exception&) {}
        }
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

bool publishCityFiles(const fs::path& root, const CityFiles& files, std::string* error,
                      const CityFiles* expected, bool newOnly) {
    try {
        if (expected) {
            if (!fs::is_directory(root)) throw std::runtime_error(cityChangedOnDisk);
        } else {
            fs::create_directories(root);
        }
        CityFileLock lock;
        lock.acquire(root, true);
        recover(root);
        if (expected && !matchesSavedFiles(root, *expected)) throw std::runtime_error(cityChangedOnDisk);
        if (newOnly) {
            for (const auto& part : components) {
                if (present(root / part.name)) throw std::runtime_error(cityChangedOnDisk);
            }
        }
        const auto work = root / workName;
        const auto active = root / activeName;
        try {
            prepare(root, work, files);
            fs::rename(work, active);
            for (const auto& part : components) {
                fs::rename(entry(active, "new-", part.name), writeTarget(root / part.name));
            }
        } catch (const std::exception& failure) {
            try {
                recover(root);
            } catch (const std::exception& recovery) {
                throw std::runtime_error(std::string(failure.what()) + " (recovery: " + recovery.what() + ")");
            }
            throw;
        }
        // The manifest has been installed. Cleanup can safely be resumed by the next save.
        try { recover(root); } catch (const fs::filesystem_error&) {}
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

}  // namespace uc::v5
