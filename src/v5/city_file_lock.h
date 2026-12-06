// ============================================================================
// [L1] 文件：v5/city_file_lock.h
// 模块：v5 · 城市目录跨进程文件锁
// 职责：用操作系统文件锁保护城市目录的读写：
//       - 写者持排他锁，读者持共享锁；
//       - 锁文件固定为目录下的 .uc-city.lock，与 manifest 分离，
//         因此替换 manifest 不会改变锁文件本身，锁仍然有效；
//       - 支持阻塞等待或非阻塞尝试（wait 参数）。
// 依赖：<filesystem>、<system_error>；Windows 用 Win32 API，POSIX 用 flock。
// 关键概念 / 不变量：
//   - RAII：锁在 acquire 成功后由对象持有，析构时自动释放；
//   - 锁对象不可拷贝（否则两个对象会重复关闭同一个句柄）；
//   - 读者不创建锁文件，老目录/只读目录也能安全读取；
//   - Windows 打开时用 FILE_FLAG_OPEN_REPARSE_POINT 并拒绝链接/目录，防止锁被伪造。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] city_directory.h：提供 cityLockName（固定锁文件名）。
#include "v5/city_directory.h"

// [L4] <filesystem> 提供 std::filesystem::path（锁文件路径）。
#include <filesystem>
// [L4] <stdexcept> 提供 std::runtime_error：锁文件类型非法时抛出。
#include <stdexcept>
// [L4] <system_error> 提供 std::system_error 与 std::error_code：
//      把系统调用错误（errno/GetLastError）包装成异常，保留错误码与文本。
#include <system_error>

// [L4] 平台分支：Windows 用 Win32 文件锁，其他平台用 POSIX flock。
#ifdef _WIN32
// [L4] NOMINMAX：阻止 <windows.h> 定义 min/max 宏，避免破坏 std::min/std::max。
#ifndef NOMINMAX
#define NOMINMAX
#endif
// [L4] <windows.h>：CreateFileW / LockFileEx / CloseHandle 等。
#include <windows.h>
#else
// [L4] <cerrno>：errno 与 EINTR/EWOULDBLOCK/EAGAIN/ENOENT。
#include <cerrno>
// [L4] <fcntl.h>：open 的 O_* 标志。
#include <fcntl.h>
// [L4] <sys/file.h>：flock 与 LOCK_EX/LOCK_SH/LOCK_NB。
#include <sys/file.h>
// [L4] <sys/stat.h>：fstat 与 S_ISREG。
#include <sys/stat.h>
// [L4] <unistd.h>：close 等 POSIX 系统调用。
#include <unistd.h>
#endif

// [L4] namespace uc::v5：C++17 嵌套命名空间写法。
namespace uc::v5 {

// Keep a stable inode across manifest replacements. Legacy reads never create it.
// ---------------------------------------------------------------------------
// [L2] CityFileLock：目录锁的 RAII 持有者。
// 成员变量（平台二选一）：
//   Windows: HANDLE handle_ = INVALID_HANDLE_VALUE;
//   POSIX:   int fd_ = -1;
// 所有权：对象独占一个已打开的锁文件句柄/描述符；
//         析构时关闭，未持锁时句柄为“无效值”（不关闭任何东西）。
// 不变量：
//   - 同一对象同一时刻最多持有一把锁；
//   - 拷贝被删除：两个对象不能共同拥有同一个句柄；
//   - 锁是进程级的（Windows 句柄/POSIX flock），进程退出时系统自动释放。
// 生命周期：默认构造为“未加锁”；acquire 成功后持锁；析构或对象销毁时释放。
// ---------------------------------------------------------------------------
class CityFileLock {
public:
    // [L3] 默认构造：创建一个未加锁的锁对象。
    // [L4] = default：成员使用各自的默认初始化（INVALID_HANDLE_VALUE / -1）。
    CityFileLock() = default;
    // [L3] 拷贝构造/拷贝赋值被删除。
    // 原因：句柄/描述符是独占资源，拷贝会导致双重关闭，破坏 RAII。
    // [L4] = delete 让误用变成编译错误，而不是运行时的悬空句柄。
    CityFileLock(const CityFileLock&) = delete;
    CityFileLock& operator=(const CityFileLock&) = delete;
    // [L3] 析构：释放锁与底层句柄。
    // [L4] RAII：acquire 成功后不需要手动解锁；对象离开作用域即自动关闭。
    // [L4] Windows CloseHandle、POSIX close；两者都会释放对应的文件锁。
    ~CityFileLock() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
        if (fd_ >= 0) close(fd_);
#endif
    }

    // [L3] acquire：锁定城市目录。
    // 参数：root 城市目录；write true=排他锁（写者），false=共享锁（读者）；
    //       wait true=阻塞等待，false=拿不到立即返回 false。
    // 返回：成功 true；“读锁且锁文件不存在”或“非阻塞且被占用”时 false；
    //       其他系统错误抛 std::system_error / std::runtime_error。
    // 副作用：打开（写者可能创建）锁文件并加锁，句柄保存在成员中。
    // [L4] root / cityLockName 用 operator/ 拼出 .uc-city.lock；path::c_str()
    //      在 Windows 返回 wchar_t*（配合 CreateFileW），POSIX 返回 char*。
    // [L4] write ? GENERIC_READ|GENERIC_WRITE : GENERIC_READ：
    //      写者需要可写句柄才能用 OPEN_ALWAYS 创建文件；读者只读打开。
    // [L4] FILE_SHARE_READ|FILE_SHARE_WRITE 允许其他进程读写，但不含
    //      FILE_SHARE_DELETE：持锁期间锁文件不能被删除/改名。
    // [L4] write ? OPEN_ALWAYS : OPEN_EXISTING：读者绝不创建锁文件，
    //      这样只读目录/旧目录也能读取（返回 false 表示“没有锁文件”）。
    // [L4] FILE_FLAG_OPEN_REPARSE_POINT：打开符号链接本身而不是目标，
    //      随后用文件属性拒绝目录/重解析点，防止锁被链接重定向。
    bool acquire(const std::filesystem::path& root, bool write, bool wait = true) {
        const auto path = root / cityLockName;
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            DWORD code = GetLastError();
            // [L4] 读者遇到“文件/路径不存在”是正常情况（老目录无锁文件），返回 false。
            if (!write && (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)) return false;
            throw std::system_error(code, std::system_category(), "open city lock");
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(handle_, &info)) {
            throw std::system_error(GetLastError(), std::system_category(), "inspect city lock");
        }
        // [L4] 拒绝目录或重解析点（符号链接/junction），只接受普通文件。
        if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
            throw std::runtime_error("invalid city lock file");
        }
        // [L4] OVERLAPPED 指定锁定文件的哪个字节范围；这里锁第 0 字节、长度 1。
        //      所有进程都用同一范围，才能互相排斥。
        OVERLAPPED position{};
        DWORD flags = write ? LOCKFILE_EXCLUSIVE_LOCK : 0;
        if (!wait) flags |= LOCKFILE_FAIL_IMMEDIATELY;
        if (!LockFileEx(handle_, flags, 0, 1, 0, &position)) {
            const DWORD code = GetLastError();
            // [L4] 非阻塞且锁冲突时返回 false；其他错误抛异常。
            if (!wait && code == ERROR_LOCK_VIOLATION) return false;
            throw std::system_error(code, std::system_category(), "lock city");
        }
#else
        // [L4] O_RDWR|O_CREAT：写者创建并可写；O_RDONLY：读者只打开已存在的文件。
        // [L4] O_NOFOLLOW：路径是符号链接时直接失败，防止锁被重定向。
        // [L4] O_CLOEXEC：exec 后子进程不继承锁描述符，避免意外持有。
        // [L4] O_NONBLOCK：打开阶段不阻塞（锁竞争由 flock 的 LOCK_NB 控制）。
        // [L4] 0666：文件权限，实际会受进程 umask 限制。
        fd_ = open(path.c_str(), (write ? O_RDWR | O_CREAT : O_RDONLY) |
                   O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0666);
        if (fd_ < 0) {
            // [L4] 读者遇到 ENOENT 表示没有锁文件，返回 false（不创建）。
            if (!write && errno == ENOENT) return false;
            throw std::system_error(errno, std::generic_category(), "open city lock");
        }
        struct stat st{};
        if (fstat(fd_, &st) < 0) throw std::system_error(errno, std::generic_category(), "inspect city lock");
        // [L4] 只接受普通文件，拒绝目录/FIFO/设备等，避免锁语义被破坏。
        if (!S_ISREG(st.st_mode)) throw std::runtime_error("invalid city lock file");
        // [L4] LOCK_EX=排他，LOCK_SH=共享；wait=false 时加 LOCK_NB 非阻塞。
        const int mode = (write ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB);
        // [L4] flock 可能被信号中断并返回 EINTR；循环重试，直到成功或遇到真实错误。
        while (flock(fd_, mode) < 0) {
            // [L4] 非阻塞且锁被占用：EWOULDBLOCK/EAGAIN，返回 false。
            if (!wait && (errno == EWOULDBLOCK || errno == EAGAIN)) return false;
            if (errno != EINTR) throw std::system_error(errno, std::generic_category(), "lock city");
        }
#endif
        // [L5] 本函数小结：acquire 成功即持锁，失败返回 false 只用于两种“正常”情况；
        // 其余系统错误一律异常，避免把权限/路径问题误当成“暂时没锁”。
        // 锁随对象析构自动释放，调用方无需手工解锁。
        return true;
    }

private:
    // [L2] 平台相关的锁句柄：
    //   Windows 的 HANDLE 默认 INVALID_HANDLE_VALUE（表示尚未打开）；
    //   POSIX 的 fd 默认 -1（表示尚未打开）。
    // [L4] 默认成员初始化保证“默认构造的锁对象”是未加锁状态，可安全析构。
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

// [L5] 本头文件小结：CityFileLock 把“打开锁文件 + 加锁 + 关闭”封装成一个 RAII 类型。
// Windows 与 POSIX 的差异（共享/排他、创建策略、链接防护）都在 acquire 内处理，
// 上层 city_directory 只需要构造锁对象并调用 acquire。
}  // namespace uc::v5
