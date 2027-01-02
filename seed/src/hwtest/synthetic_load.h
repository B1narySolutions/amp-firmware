#pragma once

#include "audio/audio_format.h"
#include "daisy_seed.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

// Keeps the CPU and its memory busy for a share of each block, as an amp model would.
class SyntheticLoad {
  public:
    // Main loop.
    void SetPercent(uint32_t percent) { percent_.store(std::min(percent, kMaxPercent), std::memory_order_relaxed); }

    uint32_t Percent() const { return percent_.load(std::memory_order_relaxed); }

    // Audio callback. start_tick is when the callback began.
    void Run(uint32_t start_tick, uint32_t ticks_per_us) noexcept {
        const uint32_t percent = Percent();
        if (percent == 0)
            return;

        const uint32_t target_ticks = percent * audio_format::kBlockBudgetUs * ticks_per_us / 100;
        float sum = 0.0f;
        std::size_t index = 0;
        while (daisy::System::GetTick() - start_tick < target_ticks) {
            for (std::size_t k = 0; k < 64; ++k)
                sum += kTable[index] * kTable[(index + k * 67) % kTable.size()];
            index = (index + 1) % kTable.size();
        }
        sink_ = sum;
    }

  private:
    static constexpr uint32_t kMaxPercent = 95;
    static constexpr std::array<float, 4096> kTable = [] {
        std::array<float, 4096> table{};
        for (std::size_t i = 0; i < table.size(); ++i)
            table[i] = 1.0f / static_cast<float>(i + 1);
        return table;
    }();

    std::atomic<uint32_t> percent_{0};
    // Volatile, so the compiler keeps the arithmetic.
    volatile float sink_ = 0.0f;
};
