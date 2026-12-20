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
    void Request(uint32_t command) { requested_ = command; }

    // Both return whether they changed what runs. A failed load counts: see model_ready.
    bool ApplyRequest();
    bool ApplyUpload(const float *weights, uint32_t hash);

    const State &Current() const { return state_; }

  private:
    static constexpr uint32_t kBypassCommand = 0;
    static constexpr uint32_t kUploadedCommand = 255;

    Engine engine_;
    State state_;
    uint32_t requested_ = static_cast<uint32_t>(AmpId::Fender);
    uint32_t applied_ = static_cast<uint32_t>(AmpId::Fender);
};
