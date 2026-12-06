// ============================================================================
// [L1] 文件：v5/export_file.cpp
// 模块：v5 · 导出落盘
// 职责：实现“临时文件 + 原子 rename”的导出：
//       1) 解析/跟随符号链接（有深度上限）；
//       2) 检查目标是普通文件且可写；
//       3) 在目标同目录创建临时 staging 目录写 payload；
//       4) rename 到目标，再清理临时目录。
// 依赖：<filesystem>/<fstream>/<random>。
// 关系：package.cpp 的 writeCuc5File 调用；保证读者不会看到半截文件。
// 关键概念：
//   - 临时文件与目标在同一目录/文件系统，rename 才可原子完成；
//   - 符号链接跟随有 40 层上限，防止循环链接；
//   - 保留原文件权限（覆盖已有文件时）。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] 本文件实现 export_file.h 的 writeExportFile。
#include "v5/export_file.h"

// [L4] <filesystem>：路径、状态、符号链接、权限、目录与 rename。
#include <filesystem>
// [L4] <fstream>：写入临时 payload 文件。
#include <fstream>
// [L4] <random>：给 staging 目录名加随机后缀，降低并发碰撞概率。
#include <random>

// [L4] namespace uc::v5：C++17 嵌套命名空间写法。
namespace uc::v5 {

// [L3] writeExportFile：原子导出实现（声明见 export_file.h）。
// 参数：path 目标；data 只读内容视图；error 可选错误输出。
// 返回：成功 true，失败 false。副作用：见文件头。
// [L4] namespace fs = ... 是命名空间别名，缩短 std::filesystem 前缀。
// [L4] fail 是 lambda，按引用捕获 path/error；返回 false 便于 if/return 链式使用。
// [L4] std::string_view data 不拥有字符，调用期间必须有效。
bool writeExportFile(const std::string& path, std::string_view data, std::string* error) {
    namespace fs = std::filesystem;
    // [L4] [&] 表示按引用捕获局部变量；lambda 返回 bool，内部只在 error 非空时写它。
    const auto fail = [&](const std::string& reason) {
        if (error != nullptr) *error = "cannot export " + path + ": " + reason;
        return false;
    };
    // [L4] fs::u8path 把 UTF-8 路径转成平台路径（Windows 下是宽字符）。
    // [L4] std::error_code 重载避免 filesystem 抛异常，失败靠 ec 判断。
    fs::path target = fs::u8path(path);
    std::error_code ec;
    // [L4] symlink_status 只查询链接本身而不跟随，用来识别符号链接。
    fs::file_status status = fs::symlink_status(target, ec);
    // Follow the user's link, as opening the destination directly used to do.
    // [L4] 手动循环跟随符号链接：fs::is_symlink(status) 为真时继续；
    //      depth >= 40 判为“过多链接”，防止 A->B->A 的无限循环。
    // [L4] read_symlink 可能返回相对路径，所以用 target.parent_path() / next 拼接。
    for (int depth = 0; fs::is_symlink(status); ++depth) {
        if (depth >= 40) return fail("too many symbolic links");
        const auto next = fs::read_symlink(target, ec);
        if (ec) return fail(ec.message());
        target = target.parent_path() / next;
        status = fs::symlink_status(target, ec);
    }
    // [L4] ec 不是“文件不存在”时才视为真错误；不存在意味着要新建目标。
    if (ec && ec != std::errc::no_such_file_or_directory) return fail(ec.message());
    // [L4] replacing 表示目标已存在；下面要校验它是普通文件且可写。
    const bool replacing = fs::exists(status);
    if (replacing) {
        if (!fs::is_regular_file(status)) return fail("destination is not a file");
    // [L4] 可写权限位是 owner/group/others 三个 write 位的按位或；
    //      (perms & writable) == none 表示只剩只读，拒绝覆盖。
        const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
        if ((status.permissions() & writable) == fs::perms::none) return fail("destination is read-only");
    }

    // Reserving a directory is exclusive even when several processes export simultaneously.
    // [L4] std::random_device 生成随机数拼进 staging 目录名，降低并发冲突。
    std::random_device random;
    fs::path staging;
    for (unsigned attempt = 0; ; ++attempt) {
        staging = target.parent_path() /
                  (".uc-export-" + std::to_string(random()) + "-" + std::to_string(attempt));
        if (fs::create_directory(staging, ec)) break;
        if (ec && ec != std::errc::file_exists) return fail(ec.message());
    }
    const auto temporary = staging / "payload";
    // [L4] publish 也是 lambda，封装“写临时文件并 rename”的完整动作；
    //      返回 bool 供外层统一清理临时目录。
    const auto publish = [&]() {
        // [L4] 下面的 #ifndef _WIN32 块仅 POSIX 编译：把 staging 权限设为
        //      仅本人可访问，避免临时内容被他人读取。
        //      Windows 的权限模型不同，这段（含 #endif）被条件编译跳过。
#ifndef _WIN32
        fs::permissions(staging, fs::perms::owner_all, ec);
        if (ec) return fail(ec.message());
#endif
        // [L4] 以二进制模式打开临时文件；失败则返回 false。
        std::ofstream output(temporary, std::ios::binary);
        if (!output) return fail("cannot open temporary file");
        // [L4] static_cast<std::streamsize>(data.size())：size() 是 size_t，
        //      stream::write 需要 streamsize（有符号），显式转换避免告警。
        output.write(data.data(),
                     static_cast<std::streamsize>(data.size()));
        output.close();
        if (!output) return fail("cannot finish writing temporary file");
        // [L4] 覆盖已有文件时，把目标原权限复制到临时文件，保持用户预期。
        if (replacing) {
            fs::permissions(temporary, status.permissions(), ec);
            if (ec) return fail(ec.message());
        }
        // [L4] rename 在同一文件系统上是原子操作：读者要么看到旧文件，
        //      要么看到完整新文件，不会看到写了一半的内容。
        // Both paths share the destination filesystem. No reader observes a partially written file.
        fs::rename(temporary, target, ec);
        if (ec) return fail(ec.message());
        return true;
    };
    // [L4] 无论 publish 成功与否都清理临时文件与 staging 目录；remove 用 ec 版本不抛异常。
    const bool written = publish();
    fs::remove(temporary, ec);
    fs::remove(staging, ec);
    return written;
}


// [L5] writeExportFile 小结：临时目录 + rename 保证原子发布；失败路径统一清理
// staging/payload。注意它不负责 fsync，断电级持久性不在保证范围内。
}  // namespace uc::v5
