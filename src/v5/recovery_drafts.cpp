// ============================================================================
// [L1] 文件：v5/recovery_drafts.cpp
// 模块：v5 · 崩溃恢复草稿（实现）
// 职责：实现恢复草稿的捕获、列举、丢弃与恢复：
//   - 每个草稿位于 <root>/draft-<32 位十六进制>/，内部 city/ 是标准四文件城市；
//   - root/draft-* 的创建、列举用 root 级锁串行化；
//   - 单个草稿用槽位锁防止两个进程同时读写；
//   - 恢复时通过 CitySession::saveNewLibraryCopy 在城市库中新建副本，不覆盖现有城市；
//   - 删除/恢复先把 city 改名为 retired，再清理，保证中断后可继续。
// 关系：依赖 city_session、city_directory、city_file_lock、core/object_id。
// 关键不变量：
//   - 草稿 key 必须是 32 位小写十六进制；
//   - 活动草稿（active_ + lease_）在进程存活期间持锁，不会被 list/restore 抢用；
//   - 所有清理只删除本程序固定命名的内容（ownerMarker/city/retired/锁文件）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 RecoveryDrafts / DraftInfo 声明。
#include "v5/recovery_drafts.h"

// [L4] <algorithm> 提供 std::sort：草稿列表按更新时间排序。
#include <algorithm>
// [L4] <chrono> 提供时间点与 duration_cast：把文件时间转换成 Unix 毫秒。
#include <chrono>
// [L4] <cstdlib> 提供 std::getenv（POSIX 环境变量读取）。
#include <cstdlib>
// [L4] <fstream> 提供 std::ofstream：创建 ownerMarker 与恢复回执。
#include <fstream>
// [L4] newObjectId：生成 32 位十六进制草稿 key。
#include "core/object_id.h"
// [L4] <stdexcept> 提供 std::runtime_error：公开接口用异常报告不可恢复错误。
#include <stdexcept>

// [L4] namespace uc::v5：C++17 嵌套命名空间写法。
namespace uc::v5 {
// [L4] 匿名命名空间：本文件的内部常量与辅助函数。
namespace {
// [L4] namespace 别名：std::filesystem -> fs，仅本文件有效。
namespace fs = std::filesystem;

// 草稿槽位所有权标记文件：证明该目录由本程序创建，避免误删用户目录。
constexpr char ownerMarker[] = ".urbanchain-draft-v1";

// [L3] validKey：校验草稿 key 是否为 32 位小写十六进制。
// [L4] find_first_not_of 返回第一个不在允许集合中的下标；npos 表示全部合法。
bool validKey(const std::string& key) {
    return key.size() == 32 && key.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// [L3] modifiedMillis：把文件的最后修改时间转成 Unix 毫秒。
// 参数：path 文件或目录。
// 返回：自 1970-01-01 UTC 起的毫秒数（近似，受时钟类型转换影响）。
// [L4] fs::last_write_time 返回 file_time_type（文件时钟），不是 system_clock；
//      这里用“当前 system_clock + 两个 now 的差值”把文件时间平移到系统时间轴。
// [L4] duration_cast<milliseconds> 把高精度 duration 截断到毫秒。
// [L4] using namespace std::chrono 只在函数内生效，避免污染全局命名空间。
long long modifiedMillis(const fs::path& path) {
    using namespace std::chrono;
    const auto stamp = fs::last_write_time(path);
    const auto time = system_clock::now() + (stamp - fs::file_time_type::clock::now());
    return duration_cast<milliseconds>(time.time_since_epoch()).count();
}

// [L3] removeRetired：清理一个“已弃用”的草稿槽位。
// 参数：slot 槽位目录。
// 步骤：删除 slot/retired -> 删除锁文件 -> 删除 ownerMarker -> 删除空槽位目录。
// [L4] std::error_code ignored：不抛异常的重载把错误写进 ec；
//      `if (ignored)` 即“有错误”，此时停止后续删除，避免误删不该删的东西。
// [L4] remove_all 只作用于本程序创建的 retired 目录；其余用 remove（非递归）。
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

// [L3] configuredDirectory：从环境变量 UC_DRAFT_DIRECTORY 读取草稿根目录。
// 返回：配置路径；未设置时返回空 path（即功能禁用）。
// [L4] Windows 环境变量可能是宽字符，用 _wgetenv 取 wchar_t* 再构造 path；
//      POSIX 用 std::getenv 取 char*，按 UTF-8 解释为路径。
fs::path RecoveryDrafts::configuredDirectory() {
#ifdef _WIN32
    const wchar_t* root = _wgetenv(L"UC_DRAFT_DIRECTORY");
    return root ? fs::path(root) : fs::path();
#else
    const char* root = std::getenv("UC_DRAFT_DIRECTORY");
    return root ? fs::u8path(root) : fs::path();
#endif
}

// [L3] reserve：确保有一个活动草稿槽位并持有其写锁。
// 前置：enabled() 为真；若已有 lease_ 则直接返回。
// 副作用：创建 root、选择未占用的 draft-<id>、创建 ownerMarker、获取槽位锁。
// 异常：目录/回执/锁创建失败时抛出。
// [L4] root 级锁 index 串行化“选槽位 + 创建”过程；离开函数时自动释放。
// [L4] do...while(!fs::create_directory(slot))：随机 id 碰撞时重新生成，
//      create_directory 返回 false 表示该名字已存在，继续循环。
// [L4] std::make_unique<CityFileLock>() 在堆上构造锁，再 move 给 lease_；
//      unique_ptr 独占所有权，release() 时自动析构并释放锁。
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
    do { slot = root_ / ("draft-" + newObjectId()); } while (!fs::create_directory(slot));
    std::ofstream owner(slot / ownerMarker, std::ios::binary);
    owner.close();
    if (!owner) throw std::runtime_error("cannot initialize recovery draft");
    auto lease = std::make_unique<CityFileLock>();
    lease->acquire(slot, true);
    active_ = slot;
    lease_ = std::move(lease);
}

// [L3] capture：把当前未保存的会话写成恢复草稿。
// 参数：session 只读会话。
// 返回：成功空字符串；失败返回错误文本（由调用方展示）。
// 逻辑：未启用直接返回成功；会话干净则丢弃活动草稿；否则 reserve 后保存到 active_/city。
// [L4] 返回值同时表达“状态”和“错误信息”：空串即成功，是项目里常见的轻量约定。
// [L4] session.meta() 返回 const CityMeta&；这里拷贝一份再改 nearestX，
//      不修改会话本身。
// [L5] 本函数小结：草稿保存失败不影响正常编辑，只是这一次的自动恢复点没有更新；
// 异常被转换成错误字符串返回，不向 UI 抛出。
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

// [L3] release：释放活动槽位的锁并清空 active_。
// 注意：不删除磁盘草稿；槽位仍然可被后续 restore/list 使用。
// [L4] lease_.reset() 释放 unique_ptr 持有的 CityFileLock，析构函数关闭锁句柄。
void RecoveryDrafts::release() {
    lease_.reset();
    active_.clear();
}

// [L3] retire：把槽位中的 city 目录改名为 retired。
// 目的：删除/恢复前先“弃用”，即使后续清理中断，list 也能识别并继续清理。
// [L4] rename 在同一文件系统内是原子的；目标不存在时才改名，避免覆盖。
void RecoveryDrafts::retire(const fs::path& slot) {
    if (fs::exists(slot / "city")) fs::rename(slot / "city", slot / "retired");
}

// [L3] discardActive：丢弃当前活动草稿。
// 前置：没有活动 lease_ 时直接返回。
// 步骤：拿 root 级锁 -> 记录 slot -> retire -> release -> removeRetired。
// [L4] 先 release() 释放槽位锁，再 removeRetired；否则删除时仍持有打开的锁文件。
void RecoveryDrafts::discardActive() {
    if (!lease_) return;
    CityFileLock index;
    index.acquire(root_, true);
    const auto slot = active_;
    retire(slot);
    release();
    removeRetired(slot);
}

// [L3] list：枚举草稿目录并返回摘要列表。
// 返回：按 updatedAt 降序、同时间按 key 升序的 DraftInfo 数组。
// 规则：
//   - 跳过活动草稿、名字不合法的目录、非草稿目录；
//   - 拿不到槽位锁（正被其他进程使用）的草稿跳过；
//   - 无法读取的草稿仍返回，但 readable=false；
//   - 已弃用（retired）的残留会顺手清理。
// [L4] filename.compare(0, 6, "draft-") 检查前缀；substr(6) 取出 key。
// [L4] symlink_status 不跟随链接，避免把符号链接当成草稿目录。
// [L4] acquire(slot, true, false) 第三个参数 wait=false：非阻塞，拿不到锁立即返回。
// [L4] readCityFiles(..., nullptr) 表示不关心错误文本；失败时用 && 短路不解析 manifest。
// [L4] std::sort 的比较 lambda：先比时间（新的在前），相同再比 key，保证顺序确定。
// [L5] 本函数小结：列表是“尽力而为”的：坏草稿不会阻塞其他草稿显示；
// 被其他进程锁住的草稿会被跳过，避免 UI 打开一个正在写入的快照。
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

// [L3] claim：校验并锁定一个草稿槽位。
// 参数：key 草稿标识；lease 调用方提供的锁对象（函数内 acquire）。
// 返回：槽位路径。
// 异常：key 非法、目录/ownerMarker/city 不存在、槽位是活动草稿或已被占用时抛出。
// [L4] 参数 CityFileLock& lease 是引用：函数修改的是调用方的锁对象；
//      调用方通常在局部作用域持有它，离开作用域自动释放。
// [L4] acquire(slot, true, false)：排他 + 非阻塞，拿不到即“草稿正在使用”。
fs::path RecoveryDrafts::claim(const std::string& key, CityFileLock& lease) const {
    if (!validKey(key)) throw std::runtime_error("invalid draft key");
    const auto slot = root_ / ("draft-" + key);
    if (!fs::is_directory(fs::symlink_status(slot)) ||
        !fs::is_regular_file(fs::symlink_status(slot / ownerMarker)) ||
        !fs::is_directory(fs::symlink_status(slot / "city"))) throw std::runtime_error("draft no longer available");
    if (slot == active_ || !lease.acquire(slot, true, false)) throw std::runtime_error("draft is in use");
    return slot;
}

// [L3] discard：删除指定草稿。
// 参数：key 草稿标识。
// 异常：功能未启用、key 非法、草稿不可用/被占用时抛出。
// [L4] 内层花括号限定 lease 的作用域：先释放槽位锁，再 removeRetired。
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

// [L3] restore：把草稿恢复为城市库中的新副本。
// 参数：key 草稿标识；library 城市库；suffix 城市名后缀。
// 返回：新副本的城市 id（来自恢复后的会话）。
// 异常：未启用/库为空、草稿不可用/被占用、读取失败、另存失败时抛出。
// 算法：
//   1. root 锁 + 槽位锁，保证恢复期间草稿不被其他进程修改；
//   2. 用临时 CitySession 载入 draft/city；
//   3. saveNewLibraryCopy 在城市库中新建目录；
//      recoveryKey=key 使中断后的重试能够识别“已创建过”的副本；
//   4. retire + 清理草稿。
// [L4] copy.meta().name += suffix：meta() 返回引用，直接追加后缀。
// [L4] source 只用于给新目录取名字（"<cityId>-recovered.cuc5"）。
// [L5] 本函数小结：恢复不会覆盖当前打开的城市，而是生成一个独立副本；
// 槽位锁在构造副本全程持有，避免恢复过程中草稿被自动保存覆盖。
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

// [L5] 本文件小结：草稿目录用“root 锁 + 槽位锁”两级并发控制：
// root 锁保护目录项创建/枚举，槽位锁保护单个草稿读写。
// 删除与恢复都先把 city 改名为 retired，再清理，因此任何一步中断都能在 list 时续做。
}  // namespace uc::v5
