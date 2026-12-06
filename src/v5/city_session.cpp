// ============================================================================
// [L1] 文件：v5/city_session.cpp
// 模块：v5 · 城市编辑会话（实现）
// 职责：实现 CitySession 的城市级操作：
//   - 新建 / 接管 / 打开 / 保存城市；
//   - 保存时维护“来源目录 + 文件快照”，检测磁盘冲突；
//   - 另存为城市库副本、恢复副本的幂等创建；
//   - 旧格式导入；
//   - 转发新增站点 / 重建近邻边到 Editor。
// 关系：调用 city_io（loadCity/saveCity/importLegacy）、city_directory（CityFiles）、
//       edit/editor（编辑与撤销）；被 UI / 城市库使用。
// 关键不变量：
//   - 加载失败不改变当前会话（先读到局部变量，成功后才 adopt）；
//   - 保存成功才更新 sourceDirectory_/sourceFiles_ 并 markClean；
//   - 保存到“来源目录”时要求磁盘内容仍等于快照，防止覆盖外部修改。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] 本文件实现的 CitySession 声明。
#include "v5/city_session.h"
// [L4] city_directory.h 提供 cityLockName、CityFiles 等；用于恢复副本清理。
#include "v5/city_directory.h"

// [L4] <filesystem> 提供路径规范化、equivalent、create_directory 等。
#include <filesystem>
// [L4] <fstream> 提供 std::ofstream：创建恢复回执空文件。
#include <fstream>
// [L4] <utility> 提供 std::move。
#include <utility>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 嵌套命名空间 v5。
namespace v5 {
// [L4] 匿名命名空间：本文件私有的路径辅助函数。
namespace {

// [L3] directoryPath：把用户传入的路径规范化为“目录路径”。
// 参数：path 可能是相对路径、带尾部分隔符的路径。
// 返回：绝对路径（无法 absolute 时退回原路径）；若路径只有相对部分且没有文件名
//       （例如 "foo/"），取 parent_path()。
// [L4] std::filesystem::absolute(path, ec)：失败不抛异常，把错误放进 ec。
// [L4] has_relative_path() && !has_filename()：识别“末尾带分隔符”的目录写法；
//      parent_path() 会去掉末尾分隔符，便于后续用 equivalent 比较。
std::filesystem::path directoryPath(const std::filesystem::path& path) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) absolute = path;
    if (absolute.has_relative_path() && !absolute.has_filename()) absolute = absolute.parent_path();
    return absolute;
}

// [L3] refersToSource：判断 target 是否就是当前来源目录 source。
// 参数：target 目标目录；source 上次读写目录（可为空）。
// 返回：source 为空 false；路径相同或指向同一文件系统实体 true。
// [L4] equivalent(target, source, ec) 比较的是“文件身份”（inode/文件 ID），
//      能识别不同写法（相对/绝对、大小写等）指向同一目录。
// [L4] ec 非空（例如源目录已被删除）时退回 lexically_normal() 字符串比较，
//      避免因为无法取身份就误判为“不是来源目录”。
bool refersToSource(const std::filesystem::path& target, const std::filesystem::path& source) {
    if (source.empty()) return false;
    if (target == source) return true;
    std::error_code ec;
    const bool same = std::filesystem::equivalent(target, source, ec);
    // A removed source can no longer be compared by file identity.
    return ec ? target.lexically_normal() == source.lexically_normal() : same;
}

}  // namespace

// [L3] newCity：新建空城市。
// 参数：id 城市标识；name 展示名（空则用 id）。
// 返回：总是 true。
// 副作用：清空来源目录/快照；重置 Editor（空 Network、清空撤销栈）；写入元数据。
// [L4] sourceFiles_ = {}：用空 CityFiles 覆盖，等价于四个空字符串。
bool CitySession::newCity(const std::string& id, const std::string& name) {
    sourceDirectory_.clear();
    sourceFiles_ = {};
    editor_.newDocument();
    meta().id = id;
    meta().name = name.empty() ? id : name;
    return true;
}

// [L3] adopt：接管外部构造好的 Network 与 CityMeta。
// 参数：network 按值传入（可移动）；meta 按值传入；nearestX 近邻参数。
// 副作用：清空来源目录/快照；替换 Editor 的线网；刷新元数据与统计。
// [L4] static_cast<Network&&>(network) 把形参转成右值引用，
//      让 resetNetwork 移动接管，避免复制整个线网（等价于 std::move）。
// [L4] auto& current = editor_.metadata()：引用，后续赋值直接改 Editor 内的对象。
void CitySession::adopt(Network network, CityMeta meta, int nearestX) {
    sourceDirectory_.clear();
    sourceFiles_ = {};
    editor_.resetNetwork(static_cast<Network&&>(network));
    auto& current = editor_.metadata();
    current = std::move(meta);
    current.nearestX = nearestX > 0 ? nearestX : defaultNearestX(current.stationCount);
    current.stationCount = editor_.network().map().stationCount();
    current.lineCount = static_cast<int>(editor_.network().lines().size());
    // [L5] 本函数小结：先接管线网，再用实际 Network 刷新统计；
    // 传入的 meta 即使计数字段过时，也会在这里被纠正。
}

// [L3] loadDirectory：打开城市目录。
// 参数：directory UTF-8 目录；error 可选错误输出。
// 返回：成功 true；失败 false，会话保持原状。
// 算法：先把 Network/CityMeta/CityFiles 读到局部变量，全部成功后再 adopt。
bool CitySession::loadDirectory(const std::string& directory, std::string* error) {
    Network network;
    CityMeta meta;
    CityFiles files;
    if (!loadCity(directory, network, &meta, error, &files)) {
        return false;
    }
    adopt(std::move(network), meta, meta.nearestX);
    sourceDirectory_ = directoryPath(std::filesystem::u8path(directory));
    sourceFiles_ = std::move(files);
    // [L5] 本函数小结：adopt 之前任何一步失败都不会改动当前会话；
    // 成功后来源目录与快照同时更新，后续保存可做冲突检测。
    return true;
}

// [L3] saveDirectory：保存当前城市到目录。
// 参数：directory 目标；error 可选错误；newOnly 只允许新建。
// 返回：成功 true；失败 false（会话保持脏状态，可重试）。
// 关键逻辑：
//   - 目标就是来源目录：把 sourceFiles_ 作为 expected，要求磁盘未被修改；
//   - 目标不是来源目录（另存为）：不做 expected 冲突检测；
//   - newOnly 只在“不是来源目录”时生效，避免把正常保存误判为覆盖。
// [L4] saved 是 meta() 的拷贝：先刷新统计与默认 id，再整体替换元数据。
// [L4] original ? &sourceFiles_ : nullptr：三元表达式取成员地址，得到可空指针。
// [L4] &sourceFiles_ 作为 written 输出：saveCity 成功后把刚写入的四份文本存回快照。
bool CitySession::saveDirectory(const std::string& directory, std::string* error, bool newOnly) {
    CityMeta saved = meta();
    saved.stationCount = network().map().stationCount();
    saved.lineCount = static_cast<int>(network().lines().size());
    if (saved.id.empty()) saved.id = "city";
    const auto path = directoryPath(std::filesystem::u8path(directory));
    const bool original = refersToSource(path, sourceDirectory_);
    if (!saveCity(directory, network(), saved, error, original ? &sourceFiles_ : nullptr,
                  &sourceFiles_, newOnly && !original)) return false;
    sourceDirectory_ = path;
    meta() = std::move(saved);
    editor_.markClean();
    // [L5] 本函数小结：只有 saveCity 真正成功后才更新来源目录、快照与脏标记；
    // 失败时三者都不变，用户不会误以为已经保存。
    return true;
}

// [L3] importLegacy：导入旧格式地图/线路并接管。
// 参数：mapPath / linePath 旧文件（可为空）；error 可选错误。
// 返回：成功 true；读取失败 false。
// [L4] 成员函数名与命名空间函数同名，这里用 v5::importLegacy 显式限定，
//      否则会被解析成对成员函数的递归调用。
bool CitySession::importLegacy(const std::string& mapPath, const std::string& linePath,
                               std::string* error) {
    Network network;
    if (!v5::importLegacy(mapPath, linePath, network, error)) {
        return false;
    }
    CityMeta imported;
    imported.sourceMap = mapPath;
    imported.sourceLines = linePath;
    const int nearest = defaultNearestX(network.map().stationCount());
    adopt(std::move(network), imported, nearest);
    return true;
}

// [L3] saveNewLibraryCopy：把当前城市作为新副本保存到城市库。
// 参数：library 库根目录；sourcePath 用于取目录名主干；error 可选错误；
//       recoveryKey 恢复标记（传给 saveLibraryCopy）。
// 返回：成功 true；库目录不可用/创建失败/保存失败 false。
// [L4] create_directories(library, ec)：接受 std::error_code 的版本不抛异常；
//      若 ec 非空说明库目录无法创建，直接返回错误。
// [L4] u8path(sourcePath).stem().u8string()：取文件名去掉扩展名后的 UTF-8 字符串，
//      例如 "Shanghai.cuc5" -> "Shanghai"，作为新目录名主干。
bool CitySession::saveNewLibraryCopy(const std::string& library, const std::string& sourcePath,
                                     std::string* error, const std::string& recoveryKey) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(library), ec);
    if (ec) {
        if (error) *error = "cannot open city library: " + ec.message();
        return false;
    }
    return saveLibraryCopy(library, std::filesystem::u8path(sourcePath).stem().u8string(),
                           meta().name, error, recoveryKey);
}

// [L3] saveConflictCopy：保存冲突时另存一个带后缀的副本。
// 参数：library 城市库；suffix 名称后缀；error 可选错误。
// 返回：saveLibraryCopy 的结果。
// [L4] u8path(meta().id).filename().u8string()：只取 id 的最后一段作为目录名，
//      防止 id 里带路径分隔符导致目录逃逸；空则用 "city"。
bool CitySession::saveConflictCopy(const std::string& library, const std::string& suffix, std::string* error) {
    const auto base = std::filesystem::u8path(meta().id).filename().u8string();
    return saveLibraryCopy(library, (base.empty() ? "city" : base) + "-copy",
                           meta().name + suffix, error, {});
}

// [L3] saveLibraryCopy：在城市库下选择一个不冲突的目录名并保存。
// 参数：library 库根；base 目录名主干；name 展示名；error 可选错误；
//       recoveryKey 恢复标记（允许为空）。
// 返回：成功 true；库不可用、恢复标记非法、创建/保存失败 false。
// 算法：从 base、base (2)、base (3)… 依次尝试 create_directory；
//       成功后用 newOnly 保存（绝不覆盖已有文件）；
//       失败则删除本次新建目录/回执，保持库干净。
// [L4] find_first_not_of("0123456789abcdef")：只允许十六进制字符；
//      找不到其他字符（npos）表示合法。
// [L4] base 为 "." / ".." 时替换成 "city"，避免目录穿越。
// [L4] fs::create_directory(directory, ec) 返回 bool：true 表示本次创建成功；
//      false 且 !ec 表示目录本来已存在。
// [L4] ec == std::errc::file_exists / filename_too_long 是标准错误条件比较。
// [L4] receipt 是恢复回执：记录“这个副本是恢复流程创建的”，用于中断后幂等续做。
// [L4] saveCity 的 newOnly=true：目录里已有任何城市文件就失败，避免覆盖。
bool CitySession::saveLibraryCopy(const std::string& library, std::string base, const std::string& name,
                                 std::string* error, const std::string& recoveryKey) {
    namespace fs = std::filesystem;
    const fs::path root = fs::u8path(library);
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        if (error) *error = "city library unavailable";
        return false;
    }
    if (recoveryKey.find_first_not_of("0123456789abcdef") != std::string::npos) {
        if (error) *error = "invalid recovery key";
        return false;
    }
    if (base.empty() || base == "." || base == "..") base = "city";
    for (unsigned long long copy = 1; ; ++copy) {
        const std::string id = copy == 1 ? base : base + " (" + std::to_string(copy) + ")";
        const fs::path directory = root / fs::u8path(id);
        const fs::path receipt = directory / (".uc-recovered-" + recoveryKey);
        const bool created = fs::create_directory(directory, ec);
        if (!created && (!ec || ec == std::errc::file_exists)) {
            // An interrupted restore may already have published this independent copy.
            if (recoveryKey.empty() || !fs::is_directory(fs::symlink_status(directory, ec)) ||
                !fs::is_regular_file(fs::symlink_status(receipt, ec))) continue;
            if (fs::exists(directory / "manifest.json", ec)) return loadDirectory(directory.u8string(), error);
        } else if (!created) {
            if (ec == std::errc::filename_too_long && base != "city") {
                base = "city";
                continue;
            }
            if (error) *error = "cannot create imported city: " + ec.message();
            return false;
        }
        if (created && !recoveryKey.empty()) {
            std::ofstream marker(receipt, std::ios::binary);
            marker.close();
            if (!marker) {
                if (error) *error = "cannot reserve recovered city";
                fs::remove(directory, ec);
                return false;
            }
        }
        CityMeta imported = meta();
        imported.id = id;
        imported.name = name.empty() ? base : name;
        if (!saveCity(directory.u8string(), network(), imported, error, nullptr, &sourceFiles_, true)) {
            // The publisher owns rollback. Release our newly reserved empty library slot.
            if (!recoveryKey.empty()) fs::remove(receipt, ec);
            fs::remove(directory / cityLockName, ec);
            fs::remove(directory, ec);
            return false;
        }
        sourceDirectory_ = directoryPath(directory);
        meta() = std::move(imported);
        meta().stationCount = network().map().stationCount();
        meta().lineCount = static_cast<int>(network().lines().size());
        editor_.markClean();
        // [L5] 本函数小结：目录名冲突时自动递增，恢复流程用回执文件实现幂等；
        // 任何失败都会移除本次新建的空目录（以及锁文件/回执），不留半成品。
        return true;
    }
}

// [L3] addStation：转发给 Editor 的“新增站点并按 nearestX 连边”。
// 返回：新站点下标；失败 kInvalidIndex 并写 error。
// [L4] 转发保持单步撤销：Editor::addStationConnected 内部 pushUndo/commitEdit。
Index CitySession::addStation(const std::string& name, double x, double y,
                              std::string* error) {
    return editor_.addStationConnected(name, x, y, nearestX(), error);
}

// [L3] rebuildNearestEdges：转发给 Editor 重建近邻边。
// 返回：新增边数；同样进入撤销栈。
int CitySession::rebuildNearestEdges(int nearestX) {
    return editor_.rebuildNearestEdges(nearestX);
}

// [L5] 本文件小结：CitySession 把“城市文件”和“编辑状态”粘在一起：
// 读取走“先局部后提交”，保存走“成功后更新快照 + 清脏标记”，
// 另存为副本则通过 newOnly 保证绝不覆盖已有城市。
}  // namespace v5
}  // namespace uc
