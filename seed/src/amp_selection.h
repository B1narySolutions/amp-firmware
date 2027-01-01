#pragma once

#include "models/amp_models.h"
#include <cstdint>

// Decides which model to load, and when. Call everything from the main loop.
class AmpSelection {
  public:
    struct Engine {
        bool (*load_amp)(AmpId amp);
        bool (*load_uploaded)(const float *weights);
        void (*enter_bypass)();
    };

    struct State {
        // Keeps the last built-in amp during bypass or an uploaded profile.
        AmpId amp = AmpId::Fender;
        bool bypass = false;
        bool model_ready = false;
        bool uploaded = false;
        uint32_t uploaded_hash = 0;
    };

    explicit AmpSelection(const Engine &engine) : engine_(engine) {}

    void LoadDefault();

    // Takes 0 for bypass, or an AmpId's value. Nothing loads until ApplyRequest.
    void Request(uint32_t command) { requested_ = {command, 0, nullptr}; }
    // The weights must stay valid until ApplyRequest.
    void RequestUpload(const float *weights, uint32_t hash) { requested_ = {kUploadedCommand, hash, weights}; }

    // Applies the last request. Returns whether it changed what runs. A failed load counts: see
    // model_ready.
    bool ApplyRequest();

    const State &Current() const { return state_; }

  private:
    static constexpr uint32_t kBypassCommand = 0;
    static constexpr uint32_t kUploadedCommand = 255;

    struct Choice {
        uint32_t command;
        uint32_t upload_hash;
        // Null once an upload has been applied.
        const float *upload_weights;
    };

    Engine engine_;
    State state_;
    Choice requested_{static_cast<uint32_t>(AmpId::Fender), 0, nullptr};
    uint32_t applied_ = static_cast<uint32_t>(AmpId::Fender);

    bool ApplyUpload();
};
