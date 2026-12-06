// ============================================================================
// [L1] 文件：v5/city_session.h
// 模块：v5 · 城市编辑会话
// 职责：在 Editor（撤销栈 + Network + CityMeta）之上，补充“城市”层面的操作：
//       - 新建 / 接管 / 打开 / 保存城市目录；
//       - 旧格式导入与“另存为副本”；
//       - 记录上次打开目录的快照，用于保存冲突检测；
//       - 把新增站点 / 重建近邻边转发给 Editor，保持撤销与脏标记一致。
// 关系：被 UI / 城市库调用；持有 Editor；通过 city_io 的 loadCity/saveCity
//       与 city_directory 的原子发布读写磁盘。
// 关键概念：
//   - editor_ 是唯一的数据所有者；CitySession 自己不复制 Network；
//   - sourceDirectory_ / sourceFiles_ 记录“上次成功读写的目录与内容”，
//     保存时据此判断磁盘是否被别人改过；
//   - 所有磁盘操作失败都通过 std::string* error 回传，不抛异常给 UI。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <string> 提供 std::string：目录路径与错误信息。
#include <string>

// [L4] editor.h：Editor 是会话的核心成员，提供 Network、撤销与脏标记。
#include "edit/editor.h"
// [L4] city_io.h：loadCity / saveCity / importLegacy 等城市包读写接口。
#include "v5/city_io.h"
// [L4] city_directory.h：CityFiles 完整定义，用于保存冲突检测。
#include "v5/city_directory.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] 嵌套命名空间 v5。
namespace v5 {

// ---------------------------------------------------------------------------
// [L2] CitySession：一个“打开中的城市”的编辑会话。
// 成员变量：
//   editor_           拥有 Network、撤销栈、CityMeta；所有编辑都走它；
//   sourceDirectory_  上次成功加载/保存的目录（UTF-8 路径），newCity 时清空；
//   sourceFiles_      上次成功读写的四份文件文本快照，保存时用于冲突检测。
// 所有权：editor_ 是值成员（组合），随 CitySession 构造/析构；
//         sourceFiles_ 也由本对象拥有。
// 不变量：
//   - sourceDirectory_ 非空时，sourceFiles_ 对应该目录最近一次读写的内容；
//   - 编辑操作应通过 Editor，保证撤销栈与 isDirty 同步；
//   - 保存成功后 sourceFiles_ 更新，编辑器的脏标记被清除。
// 生命周期：默认构造；拷贝/移动由编译器生成（如需转移整个会话可整体移动）。
// ---------------------------------------------------------------------------
// v5 城市编辑会话：在 Editor 之上补充城市元数据、城市目录读写与 v5 数据语义。
class CitySession {
public:
    // [L3] 默认构造：创建一个没有城市、没有来源目录的空会话。
    // [L4] = default：让编译器生成默认构造；Editor 自己会初始化空的 Network。
    CitySession() = default;

    // [L3] editor（可修改版本）：返回内部 Editor 的引用，供 UI 发出编辑命令。
    // [L4] 返回 Editor&：调用方拿到的是成员对象的别名，可直接修改；不复制。
    Editor& editor() { return editor_; }
    // [L3] editor（只读版本）：const 会话只能拿到 const Editor&。
    // [L4] 常量重载：对象是否 const 决定调用哪个版本，保证 const 正确性。
    const Editor& editor() const { return editor_; }
    // [L3] network：只读访问当前线网。
    // [L4] editor_.network() 本身返回 const Network&，这里再把引用返回给调用方。
    const Network& network() const { return editor_.network(); }

    // [L3] meta（只读/可修改）：城市元数据的引用。
    // [L4] 两个重载分别服务 const 与非 const 会话；返回 CityMeta& 允许直接改字段。
    const CityMeta& meta() const { return editor_.metadata(); }
    CityMeta& meta() { return editor_.metadata(); }
    // [L3] nearestX：当前“每站连接最近 X 站”的参数。
    int nearestX() const { return meta().nearestX; }
    // [L3] setNearestX：修改近邻参数并委托 Editor（会进入撤销/脏标记流程）。
    void setNearestX(int value) { editor_.setNearestX(value); }

    // [L3] isDirty：自上次保存以来是否有未保存修改。
    bool isDirty() const { return editor_.isDirty(); }

    // [L3] newCity：清空当前文档，创建一个以 id/name 标识的新城市。
    // 参数：id 城市标识（非空）；name 展示名，空则用 id。
    // 返回：当前实现总是 true；副作用：清空来源目录与快照。
    bool newCity(const std::string& id, const std::string& name);
    // [L3] adopt：接管外部已经构造好的 Network 与 CityMeta（cuc5 包导入等）。
    // 参数：network 按值传入，函数内移入 Editor；meta 同理；nearestX 近邻参数。
    // 副作用：清空来源目录与快照，并把统计字段刷新为实际数量。
    // [L4] 按值 + std::move：调用方用 std::move 传入可避免复制整个线网。
    // 接管外部网络（cuc5 包导入等）。
    void adopt(Network network, CityMeta meta, int nearestX);
    // [L3] loadDirectory：打开城市目录，成功后记录来源目录与文件快照。
    // 参数：directory UTF-8 路径；error 可选错误输出。
    // 返回：成功 true；失败 false 且会话保持原状（先读入局部变量再 adopt）。
    bool loadDirectory(const std::string& directory, std::string* error);
    // [L3] saveDirectory：把当前城市保存回目录。
    // 参数：directory 目标目录；error 可选错误；newOnly 为真时只允许新建。
    // 副作用：成功时更新来源目录/快照并清除脏标记。
    // [L4] bool newOnly = false：默认允许覆盖；另存为新副本时传 true。
    bool saveDirectory(const std::string& directory, std::string* error, bool newOnly = false);
    // [L3] saveConflictCopy：保存冲突时，把当前内容另存为城市库中的副本。
    // 参数：library 城市库根目录；suffix 追加到名称后的后缀；error 可选错误。
    // 返回：成功 true。
    bool saveConflictCopy(const std::string& library, const std::string& suffix, std::string* error);
    // [L3] importLegacy：读取旧格式地图/线路并接管为新城市。
    // 参数：mapPath / linePath 旧文件路径（可为空）；error 可选错误。
    bool importLegacy(const std::string& mapPath, const std::string& linePath,
                      std::string* error);
    // [L3] 将已经读入的城市作为新副本保存；sourcePath 仅用于选取目录名。
    // 参数：library 目标城市库；sourcePath 用于取文件名主干作为目录名；
    //       error 可选错误；recoveryKey 用于恢复流程的幂等标记（空表示普通副本）。
    // [L4] const std::string& recoveryKey = {}：默认空字符串，表示不是恢复操作。
    // 将已经读入的城市作为新副本保存；sourcePath 仅用于选取目录名。
    bool saveNewLibraryCopy(const std::string& library, const std::string& sourcePath,
                            std::string* error, const std::string& recoveryKey = {});

    // [L3] addStation：创建站点并按当前 nearestX 自动连边（单步撤销）。
    // 参数：name 站名；x/y 坐标；error 可选错误输出。
    // 返回：新站点下标；失败返回 kInvalidIndex 并写 error。
    // 创建站点并按当前 nearestX 自动连边（单步撤销）。
    Index addStation(const std::string& name, double x, double y, std::string* error);
    // [L3] rebuildNearestEdges：按 nearestX 为所有站点补齐近邻边（单步撤销）。
    // 返回：新增边数。
    // 依据 nearestX 补齐所有站点的近邻边（单步撤销）。
    int rebuildNearestEdges(int nearestX);

private:
    // [L3] saveLibraryCopy：把当前城市保存为城市库下的一个新目录。
    // 参数：library 库根；base 目录名主干；name 城市展示名；
    //       error 可选错误；recoveryKey 恢复标记（只允许十六进制字符，空表示普通副本）。
    // 返回：成功 true；目录名冲突时自动追加 " (n)"。
    // [L4] 这是实现细节：外部应通过 saveNewLibraryCopy / saveConflictCopy 调用。
    bool saveLibraryCopy(const std::string& library, std::string base, const std::string& name,
                         std::string* error, const std::string& recoveryKey);
    // [L2] editor_：会话的数据核心，拥有 Network、撤销栈与 CityMeta。
    // 生命周期：随 CitySession 构造/析构；本类只转发操作，不直接改其内部。
    Editor editor_;
    // [L2] sourceDirectory_：上次成功读写的城市目录；为空表示“尚未落盘”。
    // [L4] std::filesystem::path 是值成员，内部保存平台原生路径。
    std::filesystem::path sourceDirectory_;
    // [L2] sourceFiles_：sourceDirectory_ 对应的四份文件文本快照。
    // 用途：保存时作为“预期磁盘内容”，检测其他进程是否改过文件。
    CityFiles sourceFiles_;
};

// [L5] 本头文件小结：CitySession 是“UI 与城市文件格式之间的门面”。
// 它不重复实现 JSON 或原子发布，只负责维护“当前城市 + 来源快照”的关系，
// 并保证加载失败时不会破坏当前会话、保存成功后脏标记与快照同步更新。
}  // namespace v5
}  // namespace uc
