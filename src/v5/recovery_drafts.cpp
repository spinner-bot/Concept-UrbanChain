#include "v5/recovery_drafts.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <random>
#include <stdexcept>

namespace uc::v5 {
namespace {
namespace fs = std::filesystem;
constexpr char ownerMarker[] = ".urbanchain-draft-v1";

bool validKey(const std::string& key) {
    return key.size() == 32 && key.find_first_not_of("0123456789abcdef") == std::string::npos;
}

std::string newKey() {
    std::random_device random;
    std::uniform_int_distribution<unsigned> nibble(0, 15);
    std::string key(32, '0');
    for (char& c : key) c = "0123456789abcdef"[nibble(random)];
    return key;
}

long long modifiedMillis(const fs::path& path) {
    using namespace std::chrono;
    const auto stamp = fs::last_write_time(path);
    const auto time = system_clock::now() + (stamp - fs::file_time_type::clock::now());
    return duration_cast<milliseconds>(time.time_since_epoch()).count();
}

void removeRetired(const fs::path& slot) {
    // Once "city" is retired, listing can finish cleanup after an interruption.
    std::error_code ignored;
    fs::remove_all(slot / "retired", ignored);
    if (ignored) return;
    fs::remove(slot / cityLockName, ignored);
    if (ignored) return;
    fs::remove(slot / ownerMarker, ignored);
    if (!ignored) fs::remove(slot, ignored);
}
}  // namespace

fs::path RecoveryDrafts::configuredDirectory() {
#ifdef _WIN32
    const wchar_t* root = _wgetenv(L"UC_DRAFT_DIRECTORY");
    return root ? fs::path(root) : fs::path();
#else
    const char* root = std::getenv("UC_DRAFT_DIRECTORY");
    return root ? fs::u8path(root) : fs::path();
#endif
}

void RecoveryDrafts::reserve() {
    if (lease_) return;
    if (fs::create_directories(root_)) {
#ifndef _WIN32
        fs::permissions(root_, fs::perms::owner_all);
#endif
    }
    CityFileLock index;
    index.acquire(root_, true);
    fs::path slot;
    do { slot = root_ / ("draft-" + newKey()); } while (!fs::create_directory(slot));
    std::ofstream owner(slot / ownerMarker, std::ios::binary);
    owner.close();
    if (!owner) throw std::runtime_error("cannot initialize recovery draft");
    auto lease = std::make_unique<CityFileLock>();
    lease->acquire(slot, true);
    active_ = slot;
    lease_ = std::move(lease);
}

std::string RecoveryDrafts::capture(const CitySession& session) {
    if (!enabled()) return {};
    try {
        if (!session.isDirty()) {
            discardActive();
            return {};
        }
        reserve();
        CityMeta meta = session.meta();
        meta.nearestX = session.nearestX();
        std::string error;
        if (!saveCity((active_ / "city").u8string(), session.network(), meta, &error)) return error;
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

void RecoveryDrafts::release() {
    lease_.reset();
    active_.clear();
}

void RecoveryDrafts::retire(const fs::path& slot) {
    if (fs::exists(slot / "city")) fs::rename(slot / "city", slot / "retired");
}

void RecoveryDrafts::discardActive() {
    if (!lease_) return;
    CityFileLock index;
    index.acquire(root_, true);
    const auto slot = active_;
    retire(slot);
    release();
    removeRetired(slot);
}

std::vector<DraftInfo> RecoveryDrafts::list() {
    std::vector<DraftInfo> drafts;
    if (!enabled() || !fs::exists(root_)) return drafts;
    CityFileLock index;
    index.acquire(root_, true);
    for (const auto& item : fs::directory_iterator(root_)) {
        const auto slot = item.path();
        const auto filename = slot.filename().u8string();
        if (slot == active_ || filename.compare(0, 6, "draft-") != 0 ||
            !validKey(filename.substr(6)) || !fs::is_directory(item.symlink_status())) continue;
        DraftInfo info;
        info.key = filename.substr(6);
        try {
            if (!fs::is_regular_file(fs::symlink_status(slot / ownerMarker))) continue;
            CityFileLock lease;
            if (!lease.acquire(slot, true, false)) continue;
            const auto city = slot / "city";
            if (fs::is_directory(fs::symlink_status(city))) {
                CityFiles files;
                CityMeta meta;
                info.readable = readCityFiles(city, files, nullptr) &&
                                manifestFromJson(files.manifest, &meta, nullptr);
                info.name = meta.name;
                info.cityId = meta.id;
                info.stationCount = meta.stationCount;
                info.lineCount = meta.lineCount;
                const auto manifest = city / "manifest.json";
                info.updatedAt = modifiedMillis(fs::exists(manifest) ? manifest : city);
                drafts.push_back(std::move(info));
                continue;
            }
        } catch (const std::runtime_error&) {
            // Keep a single inaccessible draft from hiding the rest of the catalog.
            info.readable = false;
            drafts.push_back(std::move(info));
            continue;
        }
        removeRetired(slot);
    }
    std::sort(drafts.begin(), drafts.end(), [](const DraftInfo& a, const DraftInfo& b) {
        return a.updatedAt != b.updatedAt ? a.updatedAt > b.updatedAt : a.key < b.key;
    });
    return drafts;
}

fs::path RecoveryDrafts::claim(const std::string& key, CityFileLock& lease) const {
    if (!validKey(key)) throw std::runtime_error("invalid draft key");
    const auto slot = root_ / ("draft-" + key);
    if (!fs::is_directory(fs::symlink_status(slot)) ||
        !fs::is_regular_file(fs::symlink_status(slot / ownerMarker)) ||
        !fs::is_directory(fs::symlink_status(slot / "city"))) throw std::runtime_error("draft no longer available");
    if (slot == active_ || !lease.acquire(slot, true, false)) throw std::runtime_error("draft is in use");
    return slot;
}

void RecoveryDrafts::discard(const std::string& key) {
    if (!enabled()) throw std::runtime_error("recovery directory unavailable");
    CityFileLock index;
    index.acquire(root_, true);
    fs::path slot;
    {
        CityFileLock lease;
        slot = claim(key, lease);
        retire(slot);
    }
    removeRetired(slot);
}

std::string RecoveryDrafts::restore(const std::string& key, const std::string& library, const std::string& suffix) {
    if (!enabled() || library.empty()) throw std::runtime_error("recovery directory or library unavailable");
    CityFileLock index;
    index.acquire(root_, true);
    fs::path slot;
    CitySession copy;
    {
        CityFileLock lease;
        slot = claim(key, lease);
        std::string error;
        if (!copy.loadDirectory((slot / "city").u8string(), &error)) throw std::runtime_error(error);
        const auto source = copy.meta().id + "-recovered.cuc5";
        copy.meta().name += suffix;
        if (!copy.saveNewLibraryCopy(library, source, &error, key)) throw std::runtime_error(error);
        retire(slot);
    }
    removeRetired(slot);
    return copy.meta().id;
}

}  // namespace uc::v5
