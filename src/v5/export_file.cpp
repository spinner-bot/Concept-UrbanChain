#include "v5/export_file.h"

#include <filesystem>
#include <fstream>
#include <random>

namespace uc::v5 {

bool writeExportFile(const std::string& path, std::string_view data, std::string* error) {
    namespace fs = std::filesystem;
    const auto fail = [&](const std::string& reason) {
        if (error != nullptr) *error = "cannot export " + path + ": " + reason;
        return false;
    };
    fs::path target = fs::u8path(path);
    std::error_code ec;
    fs::file_status status = fs::symlink_status(target, ec);
    // Follow the user's link, as opening the destination directly used to do.
    for (int depth = 0; fs::is_symlink(status); ++depth) {
        if (depth >= 40) return fail("too many symbolic links");
        const auto next = fs::read_symlink(target, ec);
        if (ec) return fail(ec.message());
        target = target.parent_path() / next;
        status = fs::symlink_status(target, ec);
    }
    if (ec && ec != std::errc::no_such_file_or_directory) return fail(ec.message());
    const bool replacing = fs::exists(status);
    if (replacing) {
        if (!fs::is_regular_file(status)) return fail("destination is not a file");
        const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
        if ((status.permissions() & writable) == fs::perms::none) return fail("destination is read-only");
    }

    // Reserving a directory is exclusive even when several processes export simultaneously.
    std::random_device random;
    fs::path staging;
    for (unsigned attempt = 0; ; ++attempt) {
        staging = target.parent_path() /
                  (".uc-export-" + std::to_string(random()) + "-" + std::to_string(attempt));
        if (fs::create_directory(staging, ec)) break;
        if (ec && ec != std::errc::file_exists) return fail(ec.message());
    }
    const auto temporary = staging / "payload";
    const auto publish = [&]() {
#ifndef _WIN32
        fs::permissions(staging, fs::perms::owner_all, ec);
        if (ec) return fail(ec.message());
#endif
        std::ofstream output(temporary, std::ios::binary);
        if (!output) return fail("cannot open temporary file");
        output.write(data.data(),
                     static_cast<std::streamsize>(data.size()));
        output.close();
        if (!output) return fail("cannot finish writing temporary file");
        if (replacing) {
            fs::permissions(temporary, status.permissions(), ec);
            if (ec) return fail(ec.message());
        }
        // Both paths share the destination filesystem. No reader observes a partially written file.
        fs::rename(temporary, target, ec);
        if (ec) return fail(ec.message());
        return true;
    };
    const bool written = publish();
    fs::remove(temporary, ec);
    fs::remove(staging, ec);
    return written;
}

}  // namespace uc::v5
