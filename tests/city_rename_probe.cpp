// Linux integration tests preload this module into the child being interrupted.
// All filesystem operations before the selected boundary use the real implementation.
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>

namespace {
bool endsWith(const char* path, const char* suffix) {
    if (!suffix || !*suffix) return false;
    const auto size = std::strlen(path);
    const auto tail = std::strlen(suffix);
    return size >= tail && std::strcmp(path + size - tail, suffix) == 0;
}
}

extern "C" int rename(const char* from, const char* to) {
    using Rename = int (*)(const char*, const char*);
    static const auto realRename = reinterpret_cast<Rename>(dlsym(RTLD_NEXT, "rename"));
    if (!realRename) _exit(90);
    if (endsWith(from, std::getenv("UC_QA_DENY_RENAME"))) {
        errno = EACCES;
        return -1;
    }
    const int result = realRename(from, to);
    if (result == 0 && endsWith(from, std::getenv("UC_QA_EXIT_AFTER_RENAME"))) _exit(91);
    return result;
}
