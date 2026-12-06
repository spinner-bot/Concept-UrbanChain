// ============================================================================
// [L1] 文件：v5/city_directory.cpp
// 模块：v5 · 城市目录的原子读写（实现）
// 职责：实现城市目录的一致性读取与原子发布：
//   - 用固定文件名（map.cuc5m / stations.cuc5s / network.cuc5n / manifest.json）
//     表示一个城市；
//   - 保存时先把新内容写进暂存目录 .uc-city-stage，再整体改名为
//     事务目录 .uc-city-publishing，最后逐个 rename 到正式文件；
//   - manifest 最后一个安装，它出现即代表本次保存“已提交”；
//   - 进程中途崩溃后，下次读/写会据事务目录里的 new-/old- 备份自动回滚或清理；
//   - 用 city_file_lock 做跨进程排他/共享锁，避免两个进程同时发布。
// 关系：被 city_io 的 loadCity / saveCity 调用；依赖 city_file_lock、std::filesystem。
// 关键不变量：
//   - 事务目录带签名子目录（signature），用于区分“我们的暂存”与“被占用的路径”；
//   - 只有固定文件名会被删除/改名，绝不递归清理未知目录或符号链接；
//   - 发布顺序固定：map -> stations -> network -> manifest（提交点）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 CityFiles 与两个接口声明。
#include "v5/city_directory.h"

// [L4] <algorithm> 提供 std::min 与 std::equal：分块读文件并逐字节比较。
#include <algorithm>
// [L4] <array> 提供 std::array<char, N>：固定大小栈上缓冲区。
#include <array>
// [L4] <fstream> 提供 std::ofstream / std::ifstream：二进制读写文件。
#include <fstream>
// [L4] <stdexcept> 提供 std::runtime_error：把 IO/事务错误转成异常，
//      在公开接口的 catch 中统一转换成 error 字符串。
#include <stdexcept>

// [L4] CityFileLock：跨进程文件锁，保护目录读写的并发。
#include "v5/city_file_lock.h"

// [L4] namespace uc::v5：C++17 嵌套命名空间写法。
namespace uc::v5 {
// [L4] 匿名命名空间：本文件私有的辅助函数与常量，内部链接，不污染外部。
namespace {

// [L4] namespace 别名：把冗长的 std::filesystem 缩写为 fs，仅在本文件生效。
namespace fs = std::filesystem;

// [L2] Component：描述“一份城市文件”的静态信息。
// 成员：
//   name  固定文件名（C 字符串，编译期常量）；
//   text  “指向 CityFiles 成员的指针”（pointer-to-member），
//         用来在不写四遍分支的情况下访问 map/stations/network/manifest。
// 生命周期：仅作为只读表使用，存在于静态存储区。
struct Component {
    const char* name;
    std::string CityFiles::*text;
};
// [L4] constexpr Component components[] 是聚合数组：四个元素按发布顺序排列。
// [L4] &CityFiles::map 是“成员指针”，不是普通指针；它表示“某个 CityFiles 对象的
//      map 成员”，使用时写作 files.*part.text。这样循环可以统一处理四份文件。
constexpr Component components[] = {
    {"map.cuc5m", &CityFiles::map}, {"stations.cuc5s", &CityFiles::stations},
    {"network.cuc5n", &CityFiles::network}, {"manifest.json", &CityFiles::manifest}
};
// 暂存目录：新内容先完整写到这里。
constexpr char workName[] = ".uc-city-stage";
// 发布事务目录：暂存目录整体改名而来，表示“正在发布/待恢复”。
constexpr char activeName[] = ".uc-city-publishing";
// 事务签名子目录：证明该目录由本程序创建，避免误删用户同名目录。
constexpr char signature[] = "UrbanChain-directory-save-v1";

// [L3] entry：拼接“目录 + 前缀 + 文件名”，用于 new-/old-/restore- 文件。
// [L4] fs::path 的 operator/ 负责平台相关的分隔符；返回值是新的 path。
fs::path entry(const fs::path& dir, const char* prefix, const char* name) {
    return dir / (std::string(prefix) + name);
}

// [L3] present：判断路径是否存在（不跟随符号链接本身）。
// [L4] fs::symlink_status 不解析链接：损坏的符号链接也会被视为“存在”，
//      因此不会被误认为安全可覆盖的路径。
bool present(const fs::path& path) {
    return fs::exists(fs::symlink_status(path));
}

// [L3] isTransaction：判断目录是否是本程序的事务目录。
// 条件：目录本身是目录，且内部有签名子目录。
// [L4] 两次 symlink_status 都不跟随链接，防止被伪造的链接目录欺骗。
bool isTransaction(const fs::path& dir) {
    return fs::is_directory(fs::symlink_status(dir)) &&
           fs::is_directory(fs::symlink_status(dir / signature));
}

// [L3] clearWork：安全清理一个暂存/事务目录。
// 规则：
//   - 目录不存在：直接返回；
//   - 不是事务目录：只允许删除“空目录”（进程可能在 mkdir 后立即退出），
//     否则抛异常，绝不递归删除未知内容；
//   - 是事务目录：只删固定文件名（new-/old-/restore-）与签名，再删目录本身。
// [L4] 只遍历 components 与固定前缀，不进入用户/未知子目录，避免误删数据。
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
            // [L4] is_regular_file(symlink_status)：只删除普通文件；
            //      符号链接/目录一律不碰，避免把链接指向的外部文件删掉。
            if (fs::is_regular_file(fs::symlink_status(path))) fs::remove(path);
        }
    }
    fs::remove(work / signature);
    fs::remove(work);
}

// [L3] writeTarget：解析路径上的符号链接，返回真正要写入的目标路径。
// 参数：path 可能是链接；返回最多跟随 40 层后的非链接路径。
// 异常：链接层数 >= 40（可能是循环链接）时抛 runtime_error。
// [L4] fs::read_symlink 读取链接指向的内容；parent_path()/ 重新拼成绝对/相对路径。
// [L4] depth 防止恶意或循环链接导致无限循环。
fs::path writeTarget(fs::path path) {
    for (int depth = 0; fs::is_symlink(fs::symlink_status(path)); ++depth) {
        if (depth == 40) throw std::runtime_error("too many links in city file: " + path.u8string());
        path = path.parent_path() / fs::read_symlink(path);
    }
    return path;
}

// [L3] keepCopy：把 source 复制成 copy，尽量用硬链接（O(1) 且省空间）。
// 参数：source 原文件；copy 备份文件。
// [L4] #ifndef _WIN32：硬链接只在非 Windows 上尝试；失败（跨分区/权限）再复制。
// [L4] std::error_code 版本不抛异常；`if (!ec) return;` 表示硬链接成功。
// [L4] Windows 上没有硬链接回退，直接 copy_file；注释说明句柄可能占用另一硬链接。
void keepCopy(const fs::path& source, const fs::path& copy) {
#ifndef _WIN32
    std::error_code ec;
    fs::create_hard_link(source, copy, ec);
    if (!ec) return;
#endif
    // A Windows handle without FILE_SHARE_DELETE can also pin another hard link.
    fs::copy_file(source, copy);
}

// [L3] writeText：把整段文本以二进制方式覆盖写入 path。
// 异常：写入/关闭失败时抛 runtime_error。
// [L4] std::ios::binary 防止 Windows 做 CRLF 转换，保证字节完全一致；
//      trunc 表示先清空目标文件。
// [L4] static_cast<std::streamsize>(text.size())：size() 是无符号 size_t，
//      write 期望有符号 streamsize，显式转换避免警告（文本大小远小于上限）。
// [L4] close() 后再检查 stream 状态，才能发现“数据仍在缓冲区、关闭时写失败”。
void writeText(const fs::path& path, const std::string& text) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close();
    if (!stream) throw std::runtime_error("cannot finish writing " + path.u8string());
}

// [L3] prepare：在暂存目录 work 中生成四份新文件，并备份即将被替换的旧文件。
// 参数：root 正式目录；work 暂存目录；files 新内容。
// 副作用：创建 work 与签名目录；work/new-* 为新内容；work/old-* 为旧内容副本。
// 失败：路径被占用、目标不是普通文件、目标只读时抛异常。
// [L4] create_directory(work) 必须成功（返回 true），否则说明有残留/被占用。
// [L4] 非 Windows 把暂存目录权限收紧为 owner_all，避免其他用户窥看/篡改。
// [L4] writable 掩码用来测试目标文件是否可写；再用 append 模式打开做真实探测。
// [L4] files.*part.text 通过成员指针取四份文本之一，等价于 files.map 等。
// [L4] fs::permissions(next, status.permissions()) 让新文件继承原文件权限位。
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
            // [L4] ofstream 临时对象在条件中转换为 bool：能打开（可写）则探测成功；
            //      整条语句结束后临时流立即析构并关闭，不会留下句柄。
            if ((status.permissions() & writable) == fs::perms::none ||
                !std::ofstream(target, std::ios::binary | std::ios::app)) {
                throw std::runtime_error("city file is read-only: " + target.u8string());
            }
            keepCopy(target, entry(work, "old-", part.name));
        }
        writeText(next, files.*part.text);
        if (fs::exists(status)) fs::permissions(next, status.permissions());
    }
    // [L5] prepare 结束时：暂存目录里已有一份完整的新快照与旧快照；
    // 任何一步失败都会抛出，由 publishCityFiles 的 catch 触发恢复/回滚。
}

// [L3] uncommitted：判断事务目录 active 是否处于“已开始发布但尚未提交”状态。
// 返回：new-manifest.json 仍存在表示 manifest 还没安装，即未提交；否则已提交。
// 异常：active 存在但不是合法事务目录时抛异常（可能是损坏或被伪造）。
// [L4] 这里用“manifest 是否已从事务目录移走”作为提交标志，与发布顺序对应。
bool uncommitted(const fs::path& active) {
    if (!present(active)) return false;
    if (!isTransaction(active)) throw std::runtime_error("invalid city save journal: " + active.u8string());
    return present(entry(active, "new-", "manifest.json"));
}

// [L3] recover：根据事务目录状态回滚或清理，保证正式目录回到一致状态。
// 参数：root 城市目录。
// 算法（uncommitted 为真时）：
//   对每份文件：
//     - 若 active/new-<name> 仍存在：说明它还没发布，跳过；
//     - 若存在 old-<name>：先复制成 restore-<name>（即使本次恢复再次中断，
//       旧快照仍保留），再 rename 覆盖正式文件；
//     - 否则：该文件在保存前不存在，删除正式目录里的同名文件；
//   最后把 active 改名回 work 并清理。
// 若已提交（new-manifest 不在）：只清理事务目录，正式文件保持不变。
// [L4] 先 keepCopy 到 restore- 再 rename，是为了“恢复动作本身也可以安全重入”。
// [L4] fs::rename 在同一文件系统上通常是原子的，替换目标文件时不会留下半个文件。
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
    // [L5] 本函数小结：`new-manifest` 是否存在是唯一提交判据。
    // 未提交 -> 用 old- 快照把已经发布的文件逐个回滚；已提交 -> 只清理备份。
    // 由于备份会先落成 restore-，恢复过程即使再次崩溃也能重入。
}

// [L3] readFiles：把四份文件读入 files；若存在“未提交事务”，读旧快照。
// 返回：是否存在事务目录（true 表示调用方可能还需要做恢复）。
// 异常：文件缺失、大小获取失败、读取失败时抛 runtime_error。
// [L4] previous 为真时从 active/old-* 读，保证读到的是一致旧版本；
//      已提交事务则正式文件已经是新版本，直接读 root。
// [L4] text.resize(file_size) 预分配；随后 input.read(text.data(), n)
//      直接写入 string 的连续缓冲区（C++17 起 data() 可写非 const）。
// [L4] static_cast<std::streamsize>(text.size()) 同 writeText 的有符号转换。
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

// [L3] matchesSavedFiles：逐字节比较正式目录与内存快照 expected。
// 返回：四份文件都存在、大小与内容完全一致 true；任一不同 false。
// 异常：文件存在但读取失败时抛异常。
// 用途：保存前检测“内存中的基准快照”是否仍是磁盘内容，防止覆盖别人的修改。
// Compare the exact bytes read by this workspace. Timestamps, sizes and
// manifest-only changes cannot identify all edits made by older applications.
// [L4] 不使用时间戳/大小作为唯一依据：旧程序可能只改 manifest 或保留大小。
// [L4] std::array<char, 32768> 是栈上缓冲区；分块读避免一次分配整个文件。
// [L4] std::equal(first1, last1, first2) 比较区间；偏移量是 size_t。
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

// [L3] readConsistently：在锁保护下读取四份文件。
// 返回：readFiles 的返回值（是否存在事务目录）。
// 特殊处理：老版本目录没有锁文件，读者不能创建它（可能只读）。
//   - 先尝试共享锁；锁文件不存在时直接读一次；
//   - 若读的时候正好有写者发布（可能读到半更新状态）导致异常，
//     再尝试拿锁后重读；仍拿不到锁则抛出；
//   - 如果读期间写者创建了锁文件，拿到锁后重读以得到一致结果。
// [L4] acquire(root, false) 第二个参数 false 表示“共享(读)锁”，不是失败；
//      返回 false 仅表示锁文件不存在（Windows/POSIX 的 ENOENT 分支）。
// [L4] catch (...) 捕获所有异常后按需重试，不吞掉真正无法恢复的错误。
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
    // [L5] 本函数小结：正常（有锁文件）路径只有一次加锁 + 一次读取；
    // 老目录的无锁路径通过“读失败就重试”尽量避免读到发布中的半成品。
}

}  // namespace

// [L3] readCityFiles：一致性读取城市目录，并在可写时顺带修复未完成事务。
// 参数：root 目录；files 输出；error 可选错误输出。
// 返回：成功 true；任何 IO/事务错误 false，并把原因写入 error。
// 副作用：若读到未完成发布的事务，且当前用户可写，则调用 recover 回滚。
// [L4] 修复失败被 catch(...) 忽略：读操作仍返回已经读到的一致旧快照；
//      真正的错误留给下一次写操作去处理，不会因为“不能修复”而读失败。
// [L4] error 是可空指针，只有 catch 到异常且非空时才写入。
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

// [L3] publishCityFiles：加锁后把新快照原子发布到城市目录。
// 参数：root 目录；files 新内容；error 可选错误；
//       expected 非空时做“磁盘未变”冲突检测；newOnly 禁止覆盖已有城市。
// 返回：成功 true；冲突/权限/IO/恢复失败 false 并写 error。
// 算法：
//   1. 准备根目录（expected 模式要求已存在；否则创建）；
//   2. 排他锁，先 recover 旧事务；
//   3. 冲突检测（contents 完全一致 / 目标为空）；
//   4. prepare 生成暂存新文件与旧备份，整体改名为 active；
//   5. 按 components 顺序 rename 到正式文件，manifest 最后（提交点）；
//   6. 提交后 recover 只做清理；清理失败可留给下次保存继续。
// [L4] expected 为 const CityFiles*：可空指针，非空才比较；*expected 解引用。
// [L4] throw std::runtime_error(cityChangedOnDisk) 是一个固定错误文本，
//      上层 UI 可以据此区分“冲突”与“磁盘错误”。
// [L4] 发布循环中的 rename 若失败，catch 里先 recover 回滚，再把失败原因抛出；
//      若回滚也失败，用组合错误说明“原错误 + 恢复错误”。
// [L4] 提交后的 recover 只捕获 fs::filesystem_error 并忽略：数据已提交，
//      清理残留不应让保存报告失败。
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
    // [L5] 本函数小结：所有正式文件的更新都通过 rename 完成，读者看到的
    // 要么是旧快照、要么是新快照；manifest 是唯一的提交标记。
    // 任何在提交前发生的失败都会走 recover，把已发布的文件回滚到 old- 备份。
}

// [L5] 本文件小结：城市目录协议可以概括为
//   “暂存完整快照 -> 改名为事务 -> 逐个 rename -> manifest 最后提交 -> 清理备份”。
// 恢复时只看 manifest 是否已安装来决定“回滚”还是“清理”；
// 文件锁保证同一时刻只有一个写者，读者在锁缺失的旧目录上也有降级读取路径。
}  // namespace uc::v5
