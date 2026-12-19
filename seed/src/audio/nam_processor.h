#pragma once

#include "models/amp_model.h"
#include <cstddef>
#include <memory>

// Owns one mono model. Change or destroy it only while Process isn't running;
// Process is the only method intended for the audio callback.
class NamProcessor {
  public:
    NamProcessor();
    ~NamProcessor();

    NamProcessor(const NamProcessor &) = delete;
    NamProcessor &operator=(const NamProcessor &) = delete;

    void ClearModel();

    // On failure, keeps the previously prepared model.
    bool SetModel(std::unique_ptr<AmpModel> model, double sample_rate_hz, std::size_t max_block_size);

    // Input and output must be distinct buffers. Returns false, without writing output, if
    // unprepared or given invalid arguments.
    bool Process(const float *input, float *output, std::size_t frame_count) noexcept;

  private:
    std::unique_ptr<AmpModel> model_;
    std::size_t max_block_size_ = 0;
};
