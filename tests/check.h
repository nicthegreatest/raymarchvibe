#pragma once

#include <iostream>

struct CheckState {
    int passed = 0;
    int failed = 0;
};

inline CheckState& Checks() {
    static CheckState state;
    return state;
}

#define CHECK(condition)                                                                 \
    do {                                                                                 \
        if (static_cast<bool>(condition)) {                                              \
            ++Checks().passed;                                                           \
        } else {                                                                         \
            ++Checks().failed;                                                           \
            std::cerr << __FILE__ << ":" << __LINE__ << " failed: " << #condition << '\n'; \
        }                                                                                \
    } while (0)
