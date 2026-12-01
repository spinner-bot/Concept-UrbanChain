#pragma once

#include <random>
#include <string>

namespace uc {

inline std::string newObjectId() {
    std::random_device random;
    std::uniform_int_distribution<unsigned> nibble(0, 15);
    std::string key(32, '0');
    for (char& c : key) c = "0123456789abcdef"[nibble(random)];
    return key;
}

}  // namespace uc
