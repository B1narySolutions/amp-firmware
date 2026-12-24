#pragma once

#include <cstddef>
#include <cstdint>

// Call everything from the main loop.
namespace link_uart {
void Init();

// Also restarts reception if it has stopped.
size_t Read(uint8_t *data, size_t max_size);

// Blocks until the bytes are sent.
void Send(const uint8_t *data, size_t size);
}
