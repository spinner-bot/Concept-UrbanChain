#pragma once

#include <filesystem>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace uc::v5 {

// Keep a stable inode across manifest replacements. Legacy reads never create it.
inline constexpr const char* cityLockName = ".uc-city.lock";

class CityFileLock {
public:
    CityFileLock() = default;
    CityFileLock(const CityFileLock&) = delete;
    CityFileLock& operator=(const CityFileLock&) = delete;
    ~CityFileLock() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
        if (fd_ >= 0) close(fd_);
#endif
    }

    bool acquire(const std::filesystem::path& root, bool write) {
        const auto path = root / cityLockName;
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            DWORD code = GetLastError();
            if (!write && (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)) return false;
            throw std::system_error(code, std::system_category(), "open city lock");
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(handle_, &info)) {
            throw std::system_error(GetLastError(), std::system_category(), "inspect city lock");
        }
        if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
            throw std::runtime_error("invalid city lock file");
        }
        OVERLAPPED position{};
        if (!LockFileEx(handle_, write ? LOCKFILE_EXCLUSIVE_LOCK : 0, 0, 1, 0, &position)) {
            throw std::system_error(GetLastError(), std::system_category(), "lock city");
        }
#else
        fd_ = open(path.c_str(), (write ? O_RDWR | O_CREAT : O_RDONLY) |
                   O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0666);
        if (fd_ < 0) {
            if (!write && errno == ENOENT) return false;
            throw std::system_error(errno, std::generic_category(), "open city lock");
        }
        struct stat st{};
        if (fstat(fd_, &st) < 0) throw std::system_error(errno, std::generic_category(), "inspect city lock");
        if (!S_ISREG(st.st_mode)) throw std::runtime_error("invalid city lock file");
        while (flock(fd_, write ? LOCK_EX : LOCK_SH) < 0) {
            if (errno != EINTR) throw std::system_error(errno, std::generic_category(), "lock city");
        }
#endif
        return true;
    }

private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

}  // namespace uc::v5
