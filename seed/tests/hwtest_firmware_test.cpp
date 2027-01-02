#include "allocation_guard.h"
#include "hwtest/callback_timing.h"
#include "hwtest/command_receiver.h"
#include "hwtest/crc32.h"
#include "hwtest/memory_test.h"
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>

static constexpr std::size_t kMaxFrames = 4;

struct Rig {
    std::array<float, kMaxFrames * 2> stimulus{};
    CommandReceiver receiver{stimulus};

    void Receive(std::string_view text, bool capture_idle = true) { receiver.Receive({reinterpret_cast<const uint8_t *>(text.data()), text.size()}, capture_idle); }

    void ReceiveFrames(std::span<const float> samples) {
        const auto bytes = std::as_bytes(samples);
        receiver.Receive({reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()}, true);
    }

    bool HasCommand(std::string_view expected) const { return receiver.Command() != nullptr && receiver.Command() == expected; }
};

static void TestCommandArrivesInPieces() {
    Rig rig;
    rig.Receive("\r\nlo");
    assert(rig.receiver.Command() == nullptr);
    rig.Receive("ad 80\r\n");
    assert(rig.HasCommand("load 80"));
    rig.receiver.FinishCommand();
    assert(rig.receiver.Command() == nullptr);
}

static void TestDropsCommandsWhileOneWaits() {
    Rig rig;
    rig.Receive("id\nload 80\n");
    assert(rig.HasCommand("id"));
    rig.receiver.FinishCommand();
    assert(rig.receiver.Command() == nullptr);
}

static void TestTruncatesLongLines() {
    Rig rig;
    std::array<char, 200> text;
    text.fill('x');
    rig.Receive({text.data(), text.size()});
    rig.Receive("\n");
    assert(rig.HasCommand(std::string_view(text.data(), 63)));
}

static void TestUpload() {
    Rig rig;
    rig.Receive("put 2\n");
    assert(!rig.receiver.TakeUpload());
    rig.ReceiveFrames(std::array{0.5f, -0.5f, 0.25f, -0.25f});
    rig.Receive("id\n");

    assert(rig.receiver.TakeUpload() == 2u);
    assert(!rig.receiver.TakeUpload() && !rig.receiver.TakeUploadRejection());
    assert((rig.stimulus == std::array{0.5f, -0.5f, 0.25f, -0.25f, 0.0f, 0.0f, 0.0f, 0.0f}));
    assert(rig.HasCommand("id"));
}

static void TestRefusedUploadSwallowsItsBytes() {
    for (const bool capture_idle : {true, false}) {
        Rig rig;
        rig.Receive(capture_idle ? "put 5\n" : "put 1\n", capture_idle);
        const std::array<char, 5 * 8> reboots = [] {
            std::array<char, 5 * 8> bytes;
            bytes.fill('B');
            return bytes;
        }();
        rig.Receive({reboots.data(), capture_idle ? 40u : 8u}, capture_idle);

        assert(!rig.receiver.BootloaderRequested());
        assert(rig.receiver.TakeUploadRejection() && !rig.receiver.TakeUpload());
        assert(rig.stimulus == decltype(rig.stimulus){});
        rig.Receive("id\n");
        assert(rig.HasCommand("id"));
    }
}

static void TestRejectsSenselessUploadSizes() {
    for (const std::string_view command : {"put 0\n", "put x\n", "put 401\n"}) {
        Rig rig;
        rig.Receive(command);
        assert(rig.receiver.TakeUploadRejection());
        rig.Receive("id\n");
        assert(rig.HasCommand("id"));
    }
}

static void TestBootloaderRequest() {
    Rig rig;
    rig.Receive("iBd\n");
    assert(rig.receiver.BootloaderRequested());
    assert(rig.HasCommand("id"));
}

static void TestCrc32() {
    // CRC-32's published check value.
    assert(Crc32(std::as_bytes(std::span("123456789").first<9>())) == 0xCBF43926u);
    assert(Crc32({}) == 0);
}

static void TestMemoryTestPassesGoodMemory() {
    std::array<float, 1000> memory;
    assert(!FindBadWord(memory));
}

// Three pages of addresses over two of memory, like SDRAM with a dead address line.
static void TestMemoryTestFindsAliasedAddresses() {
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    std::FILE *file = std::tmpfile();
    assert(file != nullptr);
    const int descriptor = fileno(file);
    assert(ftruncate(descriptor, static_cast<off_t>(2 * page)) == 0);

    void *mapping = mmap(nullptr, 3 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(mapping != MAP_FAILED);
    auto *bytes = static_cast<std::byte *>(mapping);
    const std::array<std::size_t, 3> memory_pages{0, 1, 1};
    for (std::size_t i = 0; i < memory_pages.size(); ++i) {
        void *const address = bytes + i * page;
        assert(mmap(address, page, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, descriptor, static_cast<off_t>(memory_pages[i] * page)) == address);
    }

    const std::size_t page_words = page / sizeof(float);
    assert(FindBadWord({static_cast<float *>(mapping), 3 * page_words}) == page_words);
    munmap(mapping, 3 * page);
    std::fclose(file);
}

static void TestCallbackTiming() {
    CallbackTiming timing;
    timing.Record(999);
    timing.Record(1000);
    timing.Record(20);
    assert(timing.Callbacks() == 3 && timing.MaxUs() == 1000 && timing.Overruns() == 1);
    timing.Reset();
    assert(timing.Callbacks() == 0 && timing.MaxUs() == 0 && timing.Overruns() == 0);
}

int main() {
    const std::size_t allocations = allocation_count;
    TestCommandArrivesInPieces();
    TestDropsCommandsWhileOneWaits();
    TestTruncatesLongLines();
    TestUpload();
    TestRefusedUploadSwallowsItsBytes();
    TestRejectsSenselessUploadSizes();
    TestBootloaderRequest();
    TestCrc32();
    TestMemoryTestPassesGoodMemory();
    TestMemoryTestFindsAliasedAddresses();
    TestCallbackTiming();
    assert(allocation_count == allocations);

    std::cout << "Hardware test firmware: commands, uploads, checksum, memory test and timing passed\n";
}
