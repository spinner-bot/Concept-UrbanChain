#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "v5/city_file_lock.h"
#include "v5/city_session.h"

namespace uc::v5 {

struct DraftInfo {
    std::string key;
    std::string cityId;
    std::string name;
    long long updatedAt = 0;
    bool readable = false;
    int stationCount = 0;
    int lineCount = 0;
};

class RecoveryDrafts {
public:
    explicit RecoveryDrafts(std::filesystem::path root) : root_(std::move(root)) {}
    static std::filesystem::path configuredDirectory();
    bool enabled() const { return !root_.empty(); }
    std::string capture(const CitySession& session);
    void release();
    void discardActive();
    std::vector<DraftInfo> list();
    void discard(const std::string& key);
    std::string restore(const std::string& key, const std::string& library, const std::string& suffix);

private:
    std::filesystem::path root_;
    std::filesystem::path active_;
    std::unique_ptr<CityFileLock> lease_;
    void reserve();
    std::filesystem::path claim(const std::string& key, CityFileLock& lease) const;
    void retire(const std::filesystem::path& slot);
};

}  // namespace uc::v5
