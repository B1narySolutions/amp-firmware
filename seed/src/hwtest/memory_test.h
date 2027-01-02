#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// Fills the memory with a different value in each word, then with the inverse, and returns the
// first word that reads back wrong. Filling all of it first finds address lines that alias.
inline std::optional<std::size_t> FindBadWord(std::span<float> memory) {
    static_assert(sizeof(float) == sizeof(uint32_t));
    for (const uint32_t flip : {0u, 0xFFFFFFFFu}) {
        // Knuth's multiplicative hash: odd, so no two indices give the same word.
        const auto pattern = [flip](std::size_t index) { return (static_cast<uint32_t>(index) * 2654435761u) ^ flip; };
        for (std::size_t i = 0; i < memory.size(); ++i)
            memory[i] = std::bit_cast<float>(pattern(i));
        for (std::size_t i = 0; i < memory.size(); ++i)
            if (std::bit_cast<uint32_t>(memory[i]) != pattern(i))
                return i;
    }
    return std::nullopt;
}
