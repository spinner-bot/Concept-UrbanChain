#pragma once

#include <string>
#include <string_view>

namespace uc::v5 {

bool writeExportFile(const std::string& path, std::string_view data, std::string* error);

}  // namespace uc::v5
