#pragma once

#include <cstddef>
#include <cstdint>

// The wire to the touchscreen: USART1 on the rev 2 board's display terminals,
// received by DMA into a ring that the main loop empties. It only moves bytes;
// touchscreen_link.h gives them meaning. Call everything from the main loop.
namespace link_uart {
void Init();

// Takes up to max_size received bytes, oldest first, and returns how many.
// Also restarts reception if it has stopped.
size_t Read(uint8_t *data, size_t max_size);

// Returns once the bytes are sent.
void Send(const uint8_t *data, size_t size);
} // namespace link_uart
