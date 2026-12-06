// ============================================================================
// [L1] 文件：v5/city_directory.h
// 模块：v5 · 城市目录的原子读写
// 职责：定义“四份城市文件”的文本快照 CityFiles，以及读取/发布整个目录的接口。
//       - readCityFiles：加共享锁后读取四份文件，必要时先完成上次未完成的恢复；
//       - publishCityFiles：加排他锁，先写三个数据文件，最后安装 manifest 完成提交。
// 依赖：<filesystem> 表示目录路径；city_file_lock.h 提供进程间文件锁。
// 关键不变量 / 概念：
//   - CityFiles 的成员顺序就是“发布顺序”，manifest 永远最后写；
//   - manifest 落盘即视为本次保存提交成功；
//   - 目录中 .uc-city-stage / .uc-city-publishing 是内部事务目录，用户不应依赖；
//   - 路径一律按 UTF-8 字符串传入，内部用 u8path 转平台路径。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <filesystem> 提供 std::filesystem::path：跨平台表示目录/文件路径。
#include <filesystem>
// [L4] <string> 提供 std::string：CityFiles 用文本保存四份文件内容（UTF-8）。
#include <string>

// [L4] namespace uc::v5：C++17 嵌套命名空间写法，等价于 namespace uc { namespace v5 {。
namespace uc::v5 {

// [L3] cityChangedOnDisk：保存冲突时统一返回的错误文本。
// 调用方（UI）据此提示“磁盘上的城市已被其他程序修改”，而不是普通 IO 错误。
// [L4] inline 变量（C++17）：头文件中定义常量，多个 .cpp 包含时只保留一份实体，
//      不会触发重复定义；用 const char* 而不是 std::string 避免动态初始化顺序问题。
inline constexpr const char* cityChangedOnDisk = "city changed on disk";
// [L3] cityLockName：城市目录锁文件名；必须固定，所有进程才能锁到同一个 inode。
inline constexpr const char* cityLockName = ".uc-city.lock";

// [L2] CityFiles：一次城市保存/读取的“四份文件文本快照”。
// 成员（顺序即发布顺序）：
//   map       map.cuc5m 内容（背景要素）；
//   stations  stations.cuc5s 内容（站点、补充边、nearestX）；
//   network   network.cuc5n 内容（线路、运营参数、换乘）；
//   manifest  manifest.json 内容（城市元数据，最后发布，落盘即提交）。
// 所有权：CityFiles 是值类型，每个成员独立拥有自己的字符串；
//         拷贝会复制四份文本，移动则直接接管缓冲区。
// 不变量：发布顺序固定为 map -> stations -> network -> manifest；
//         读取时若发现“未提交的事务”，会从备份回滚到旧版本。
// 生命周期：无手写析构；std::string 自动管理内存。
// The order is also the publication order. Installing the manifest commits the save.
struct CityFiles {
    std::string map;
    std::string stations;
    std::string network;
    std::string manifest;
};

// [L3] readCityFiles：读取一个城市目录的四份文件。
// 参数：root 目录路径；files 输出（四个字段都会被写入）；error 可选错误输出。
// 返回：成功 true；目录不存在、文件缺失/不可读、事务目录损坏时 false。
// 副作用：若发现上次保存只完成了一部分，会在获得写锁时先回滚到旧快照。
// 线程/进程：内部使用共享锁，允许多个读者同时读；恢复阶段会升级为排他锁。
// [L4] std::filesystem::path 按值/const 引用传递，内部持有平台原生路径。
bool readCityFiles(const std::filesystem::path& root, CityFiles& files, std::string* error);

// [L3] publishCityFiles：把四份文本原子地发布到城市目录。
// 参数：root 目录；files 要写入的内容；error 可选错误；
//       expected 非空时要求磁盘内容仍等于该快照，否则报 cityChangedOnDisk；
//       newOnly 为真时目标目录中不允许已存在任何城市文件。
// 返回：成功 true；冲突、权限、IO 错误、恢复失败时 false。
// 算法：加排他锁 -> 恢复旧事务 -> 冲突检测 -> 写暂存目录 ->
//       数据文件逐个 rename -> 最后 rename manifest（提交点）-> 清理。
// [L4] expected / newOnly 的默认值让常见调用（无条件覆盖）可以只传三个参数。
// [L4] const CityFiles& files：只读引用，发布过程中不复制四份大文本。
bool publishCityFiles(const std::filesystem::path& root, const CityFiles& files, std::string* error,
                      const CityFiles* expected = nullptr, bool newOnly = false);

// [L5] 本头文件小结：对外只暴露“读/写整个城市”两个动作；
// 加锁、暂存、备份、崩溃恢复等细节全部藏在 city_directory.cpp 内部。
// 调用方只需关心：read 得到一致快照；publish 成功即 manifest 已提交。
}  // namespace uc::v5
