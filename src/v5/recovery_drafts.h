// ============================================================================
// [L1] 文件：v5/recovery_drafts.h
// 模块：v5 · 崩溃恢复草稿
// 职责：把编辑中的城市定期保存为“恢复草稿”，崩溃/异常退出后可列出并恢复。
//       每个草稿是一个独立目录 <root>/draft-<32 位 key>/city/，内部沿用
//       city_directory 的四文件格式；草稿目录用 CityFileLock 防止并发使用。
// 关系：依赖 city_session（读当前城市、另存恢复副本）与 city_file_lock（租约）；
//       被 UI 的自动保存/恢复流程调用。
// 关键概念：
//   - root_ 为空表示“未配置草稿目录”，此时 enabled() 为 false，所有操作退化；
//   - active_ 是当前正在写入的草稿槽位；lease_ 持有该槽位的排他锁；
//   - 恢复不是“覆盖当前城市”，而是通过 saveNewLibraryCopy 在城市库里新建副本；
//   - 草稿 key 固定为 32 位小写十六进制（newObjectId 生成的格式）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <filesystem> 提供 std::filesystem::path。
#include <filesystem>
// [L4] <memory> 提供 std::unique_ptr：以 RAII 方式持有 CityFileLock。
#include <memory>
// [L4] <string> 提供 std::string：草稿 key、城市 id/name。
#include <string>
// [L4] <utility> 提供 std::move：构造函数里把 root 字符串/路径移入成员。
#include <utility>
// [L4] <vector> 提供 std::vector<DraftInfo>：list() 的返回容器。
#include <vector>

// [L4] city_file_lock.h：草稿槽位的租约锁类型。
#include "v5/city_file_lock.h"
// [L4] city_session.h：capture 读取会话状态、restore 创建恢复副本。
#include "v5/city_session.h"

// [L4] namespace uc::v5：C++17 嵌套命名空间写法。
namespace uc::v5 {

// [L2] DraftInfo：一个恢复草稿的摘要信息（用于列表展示，不包含城市数据本身）。
// 成员：
//   key          草稿标识（目录名 draft- 后的 32 位十六进制）；
//   cityId       草稿内 manifest 记录的城市 id；
//   name         城市展示名；
//   updatedAt    最后修改时间（Unix 毫秒）；
//   readable     manifest 是否能成功读取；
//   stationCount 站点数；lineCount 线路数（来自 manifest）。
// 所有权：纯值类型，字段各自持有字符串；随 vector 拷贝/移动。
// 不变量：key 一定是对应目录名的一部分；readable=false 时其余统计可能为默认值。
struct DraftInfo {
    std::string key;
    std::string cityId;
    std::string name;
    // [L4] 默认成员初始化：未显式赋值时从 0 开始，避免读到未初始化内存。
    long long updatedAt = 0;
    bool readable = false;
    int stationCount = 0;
    int lineCount = 0;
};

// ---------------------------------------------------------------------------
// [L2] RecoveryDrafts：恢复草稿管理器。
// 成员变量：
//   root_    草稿根目录；为空表示功能未启用；
//   active_  当前正在使用的草稿槽位路径；空表示没有活动草稿；
//   lease_   指向 active_ 槽位锁的 unique_ptr；非空即持有排他锁。
// 所有权：lease_ 独占拥有一个 CityFileLock，析构时自动释放（RAII）；
//         root_/active_ 是值成员。
// 生命周期：构造时只保存目录，不创建文件；第一次 capture 才 reserve() 创建槽位；
//           release()/discardActive()/析构会释放活动锁与槽位。
// 并发：同一槽位同一时刻只允许一个进程持有写锁；list() 会跳过被占用的草稿。
// ---------------------------------------------------------------------------
class RecoveryDrafts {
public:
    // [L3] 构造函数：记录草稿根目录。
    // 参数：root 草稿目录（空表示禁用）。
    // [L4] explicit 禁止隐式转换；root_(std::move(root)) 在初始化列表中
    //      按值形参直接移动进成员，避免复制路径字符串。
    explicit RecoveryDrafts(std::filesystem::path root) : root_(std::move(root)) {}
    // [L3] configuredDirectory：读取环境变量 UC_DRAFT_DIRECTORY。
    // 返回：配置的目录；未设置返回空 path（即功能禁用）。
    // [L4] Windows 用 _wgetenv 取宽字符环境变量，再构造 path；
    //      POSIX 用 std::getenv + u8path。返回空 path 表示未配置。
    static std::filesystem::path configuredDirectory();
    // [L3] enabled：是否配置了草稿目录。
    bool enabled() const { return !root_.empty(); }
    // [L3] capture：把会话当前未保存状态写成一个恢复草稿。
    // 参数：session 只读会话（读取 meta 与 network）。
    // 返回：成功空字符串；失败返回错误文本（调用方展示即可）。
    // 副作用：脏会话会创建/复用 active_ 槽位并写 city 文件；干净会话会丢弃活动草稿。
    std::string capture(const CitySession& session);
    // [L3] release：释放活动草稿的锁并清空 active_，但保留磁盘草稿。
    void release();
    // [L3] discardActive：丢弃当前活动草稿（正常保存成功后调用）。
    void discardActive();
    // [L3] list：列出所有可列出的草稿摘要，按更新时间降序（同时间按 key 升序）。
    std::vector<DraftInfo> list();
    // [L3] discard：按 key 删除一个草稿。
    // 异常：目录不可用、key 非法、草稿被占用时抛 std::runtime_error。
    void discard(const std::string& key);
    // [L3] restore：把指定草稿恢复为城市库中的新副本。
    // 参数：key 草稿标识；library 城市库根；suffix 追加到城市名的后缀。
    // 返回：新副本的城市 id。
    // 异常：目录不可用、草稿不可用/被占用、读取或保存失败时抛 std::runtime_error。
    std::string restore(const std::string& key, const std::string& library, const std::string& suffix);

private:
    // [L2] root_：草稿根目录；为空表示禁用。
    std::filesystem::path root_;
    // [L2] active_：当前活动草稿槽位（draft-<key>）；release 后清空。
    std::filesystem::path active_;
    // [L2] lease_：活动槽位的排他锁；unique_ptr 独占所有权，
    //            reset()/析构即释放锁（关闭文件句柄）。
    // [L4] std::unique_ptr 是“独占所有权智能指针”：不能拷贝，只能 std::move；
    //      这里用它表达“有锁/无锁”两种状态，避免手动 new/delete。
    std::unique_ptr<CityFileLock> lease_;
    // [L3] reserve：创建（或复用）一个活动草稿槽位并取得写锁。
    // 异常：目录创建/锁/回执失败时抛异常。
    void reserve();
    // [L3] claim：校验 key 并锁定对应槽位；成功返回槽位路径，失败抛异常。
    // [L4] 参数 CityFileLock& lease：调用方传入的锁对象，函数内对它 acquire，
    //      生命周期由调用方控制（通常在局部作用域结束时释放）。
    std::filesystem::path claim(const std::string& key, CityFileLock& lease) const;
    // [L3] retire：把槽位内的 city 目录改名为 retired，标记为“待删除”。
    void retire(const std::filesystem::path& slot);
};

// [L5] 本头文件小结：RecoveryDrafts 的公开接口围绕“捕获 -> 列表 -> 恢复/丢弃”展开；
// 锁与槽位生命周期由 unique_ptr<CityFileLock> 自动管理，调用方不需要手动解锁。
}  // namespace uc::v5
