#include "link/link_uart.h"
#include "board/rev2.h"
#include "daisy_seed.h"
#include <atomic>

namespace link_uart {
// USART1 (rev2.h), received by DMA. 230400 baud: Rocco's amp board puts 10k in series with TX and
// RX (R8, R9), which with about 60 pF is fine to 230400 and not faster (amp-board DESIGN.md). The
// touchscreen's CONFIG_SEED_LINK_BAUD must match.
static constexpr uint32_t kBaud = 230400;
static daisy::UartHandler uart;
// DMA can only reach some RAM; libDaisy's section macro puts the buffer there.
static uint8_t DMA_BUFFER_MEM_SECTION dma_buf[256];
// Single-producer / single-consumer ring between the DMA callback and the main loop.
static uint8_t ring[2048];
static std::atomic<uint32_t> ring_head{0};
static std::atomic<uint32_t> ring_tail{0};

// UART DMA interrupt: copy bytes only. If the ring is full, drop them; the protocol resyncs.
static void OnReceive(uint8_t *data, size_t size, void *, daisy::UartHandler::Result result) {
    if (result != daisy::UartHandler::Result::OK)
        return;
    uint32_t head = ring_head.load(std::memory_order_relaxed);
    for (size_t i = 0; i < size; ++i) {
        const uint32_t next = (head + 1) % sizeof(ring);
        if (next == ring_tail.load(std::memory_order_acquire))
            break;
        ring[head] = data[i];
        head = next;
    }
    ring_head.store(head, std::memory_order_release);
}

// Starts DMA reception with line-error interrupts off. libDaisy's error callback leaves listen
// mode but keeps the IDLE interrupt enabled, and its IRQ handler only clears the IDLE flag in
// listen mode, so a single framing error (the touchscreen's 115200-baud boot banner arrives at
// the link's baud) became an endless USART1 interrupt that starved the main loop. Without the error
// interrupts the DMA still delivers a damaged byte, and the protocol's CRC drops the frame.
static void StartListening() {
    uart.DmaListenStart(dma_buf, sizeof(dma_buf), OnReceive, nullptr);
    USART1->CR3 &= ~USART_CR3_EIE;
    USART1->CR1 &= ~USART_CR1_PEIE;
}

void Init() {
    daisy::UartHandler::Config config{};
    config.periph = daisy::UartHandler::Config::Peripheral::USART_1;
    config.mode = daisy::UartHandler::Config::Mode::TX_RX;
    config.baudrate = kBaud;
    config.pin_config.tx = rev2::kDisplayTx;
    config.pin_config.rx = rev2::kDisplayRx;
    uart.Init(config);
    StartListening();
}

size_t Read(uint8_t *data, size_t max_size) {
    // Clear line-error flags left by damaged bytes, and listen again should reception stop.
    USART1->ICR = USART_ICR_FECF | USART_ICR_NECF | USART_ICR_ORECF | USART_ICR_PECF;
    if (!uart.IsListening()) {
        uart.DmaListenStop();
        StartListening();
    }

    // Empty the ring, as far as the caller has room.
    size_t n = 0;
    uint32_t tail = ring_tail.load(std::memory_order_relaxed);
    while (tail != ring_head.load(std::memory_order_acquire) && n < max_size) {
        data[n++] = ring[tail];
        tail = (tail + 1) % sizeof(ring);
    }
    ring_tail.store(tail, std::memory_order_release);
    return n;
}

void Send(const uint8_t *data, size_t size) { uart.BlockingTransmit(const_cast<uint8_t *>(data), size); }
} // namespace link_uart
