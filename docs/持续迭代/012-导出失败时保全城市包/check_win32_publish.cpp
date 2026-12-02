// The compatibility runner lacks MSZIP. Exercise the shipping publisher with two
// real uncompressed .cuc5 payloads and verify each with the shipping package reader.
#include "v5/package.cpp"
#include <iostream>

int main() {
    namespace fs = std::filesystem;
    const fs::path target = fs::u8path(u8"交付 & 线路.cuc5");
    std::vector<std::uint8_t> first, next;
    std::string error;
    const auto expectName = [&](const std::string& expected) {
        uc::Network network;
        uc::v5::CityMeta meta;
        return uc::v5::readCuc5File(target.u8string(), network, &meta, &error)
               && meta.name == expected;
    };
    if (!uc::v5::readFile("first.cuc5", &first, &error) ||
        !uc::v5::readFile("next.cuc5", &next, &error) ||
        !uc::v5::writeFile(target.u8string(), first, &error) || !expectName("First"))
        return 1;
    HANDLE reader = CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reader == INVALID_HANDLE_VALUE) return 2;
    const bool replacedWhileLocked = uc::v5::writeFile(target.u8string(), next, &error);
    CloseHandle(reader);
    if (replacedWhileLocked || !expectName("First")) return 3;
    std::cout << "Win32 open handle denied replacement; original package intact.\n";
    if (!uc::v5::writeFile(target.u8string(), next, &error) || !expectName("Next")) {
        std::cerr << "Replacement after unlock failed: " << error << '\n';
        return 4;
    }
    for (const auto& entry : fs::directory_iterator(".")) {
        if (entry.path().filename().u8string().find(".uc-export-") == 0) return 5;
    }
    std::cout << "After unlock, replacement and readback passed on a Unicode filename.\n";
    return 0;
}
