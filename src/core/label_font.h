#pragma once

#include <string>

namespace uc {

struct LabelFont {
    std::string family;
    int sizePx = 0;
    int weight = 0;

    bool empty() const { return family.empty() && sizePx == 0 && weight == 0; }
};

}  // namespace uc
