#include "crc32c.h"

namespace e4t {

namespace {

struct Table {
    uint32_t t[256];
    Table() {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c >> 1) ^ (0x82F63B78u & (0u - (c & 1u)));
            t[i] = c;
        }
    }
};

const Table& table() {
    static const Table tbl;
    return tbl;
}

}

uint32_t crc32c(uint32_t crc, const void* data, size_t len) {
    const uint32_t* t = table().t;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    while (len--)
        crc = t[(crc ^ *p++) & 0xFFu] ^ (crc >> 8);
    return crc;
}

}
