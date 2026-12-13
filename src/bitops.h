#pragma once
#include <cstdint>

namespace e4t {

inline bool testBit(const uint8_t* bm, uint64_t i) {
    return (bm[i >> 3] >> (i & 7)) & 1u;
}

inline void setBit(uint8_t* bm, uint64_t i) {
    bm[i >> 3] |= static_cast<uint8_t>(1u << (i & 7));
}

inline void clearBit(uint8_t* bm, uint64_t i) {
    bm[i >> 3] &= static_cast<uint8_t>(~(1u << (i & 7)));
}

}
