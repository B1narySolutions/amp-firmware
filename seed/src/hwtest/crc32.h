#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

// The same as Python's zlib.crc32.
inline constexpr std::array<uint32_t, 256> kCrc32Table = [] {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < table.size(); ++i) {
        uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit)
            value = (value & 1) ? 0xEDB88320u ^ (value >> 1) : value >> 1;
        table[i] = value;
    }
    return table;
}();

inline uint32_t Crc32(std::span<const std::byte> data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (const std::byte byte : data)
        crc = kCrc32Table[(crc ^ std::to_integer<uint32_t>(byte)) & 0xFF] ^ (crc >> 8);
    return ~crc;
}
