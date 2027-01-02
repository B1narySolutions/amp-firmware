#pragma once

#include "hwtest/capture.h"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string_view>

// Splits the bytes from USB into command lines and uploads, which go straight into the stimulus
// buffer. Receive is the USB interrupt's and the rest the main loop's.
class CommandReceiver {
  public:
    explicit constexpr CommandReceiver(std::span<float> stimulus) : stimulus_(stimulus) {}

    // Never blocks. A command that arrives before FinishCommand is dropped.
    void Receive(std::span<const uint8_t> data, bool capture_idle) {
        for (const uint8_t byte : data) {
            if (upload_remaining_ > 0)
                ReceiveUpload(byte);
            // Commands are lowercase, so a capital B is always the reboot request.
            else if (byte == 'B')
                bootloader_requested_.store(true, std::memory_order_relaxed);
            else if (byte == '\n' || byte == '\r')
                EndLine(capture_idle);
            else if (line_length_ < line_.size() - 1)
                line_[line_length_++] = static_cast<char>(byte);
        }
    }

    bool BootloaderRequested() const { return bootloader_requested_.load(std::memory_order_relaxed); }

    // The frames of an upload that has just finished.
    std::optional<uint32_t> TakeUpload() {
        if (!upload_done_.exchange(false, std::memory_order_acquire))
            return std::nullopt;
        return upload_frames_;
    }

    bool TakeUploadRejection() { return upload_rejected_.exchange(false, std::memory_order_acquire); }

    // The waiting command, or nullptr. It stays valid until FinishCommand.
    const char *Command() const { return command_ready_.load(std::memory_order_acquire) ? command_.data() : nullptr; }
    void FinishCommand() { command_ready_.store(false, std::memory_order_release); }

  private:
    using Line = std::array<char, 64>;
    static constexpr std::string_view kUploadCommand = "put ";
    static constexpr std::size_t kFrameBytes = Capture::kChannels * sizeof(float);

    std::size_t MaxFrames() const { return stimulus_.size() / Capture::kChannels; }

    void EndLine(bool capture_idle) {
        if (line_length_ == 0)
            return;
        line_[line_length_] = '\0';
        const std::string_view line(line_.data(), line_length_);
        line_length_ = 0;

        // An upload has to start here, before its first byte arrives.
        if (line.starts_with(kUploadCommand)) {
            BeginUpload(line_.data() + kUploadCommand.size(), capture_idle);
        } else if (!command_ready_.load(std::memory_order_acquire)) {
            command_ = line_;
            command_ready_.store(true, std::memory_order_release);
        }
    }

    // A refused upload still swallows its bytes, so they can't
    // be read as commands (a stray 'B' would reboot the board).
    void BeginUpload(const char *argument, bool capture_idle) {
        const unsigned long frames = std::strtoul(argument, nullptr, 10);
        if (frames == 0 || frames > 100 * MaxFrames()) {
            upload_rejected_.store(true, std::memory_order_release);
            return;
        }
        upload_discarded_ = frames > MaxFrames() || !capture_idle;
        upload_frames_ = static_cast<uint32_t>(frames);
        upload_position_ = 0;
        upload_remaining_ = upload_frames_ * kFrameBytes;
    }

    void ReceiveUpload(uint8_t byte) {
        if (!upload_discarded_)
            std::as_writable_bytes(stimulus_)[upload_position_++] = std::byte{byte};
        if (--upload_remaining_ == 0)
            (upload_discarded_ ? upload_rejected_ : upload_done_).store(true, std::memory_order_release);
    }

    std::span<float> stimulus_;

    Line line_{};
    std::size_t line_length_ = 0;
    std::size_t upload_position_ = 0;
    std::size_t upload_remaining_ = 0;
    bool upload_discarded_ = false;

    // The interrupt's until the flag below each is set.
    uint32_t upload_frames_ = 0;
    std::atomic<bool> upload_done_{false};
    Line command_{};
    std::atomic<bool> command_ready_{false};

    std::atomic<bool> upload_rejected_{false};
    std::atomic<bool> bootloader_requested_{false};
};
