#pragma once
#include <cstdint>
#include <cstddef>

namespace e4t {

uint32_t crc32c(uint32_t crc, const void* data, size_t len);

}
