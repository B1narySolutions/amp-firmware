#include "amp_selection.h"

void AmpSelection::LoadDefault() { state_.model_ready = engine_.load_amp(state_.amp); }

bool AmpSelection::ApplyRequest() {
    if (requested_ == applied_)
        return false;

    applied_ = requested_;
    state_.bypass = requested_ == kBypassCommand;
    if (state_.bypass) {
        engine_.enter_bypass();
        return true;
    }
    state_.amp = static_cast<AmpId>(requested_);
    state_.model_ready = engine_.load_amp(state_.amp);
    state_.uploaded = false;
    return true;
}

bool AmpSelection::ApplyUpload(const float *weights, uint32_t hash) {
    // The touchscreen resends its whole state every 5 s: don't reload a model that's running.
    if (state_.uploaded && state_.uploaded_hash == hash && !state_.bypass && state_.model_ready)
        return false;

    state_.bypass = false;
    state_.model_ready = engine_.load_uploaded(weights);
    state_.uploaded = true;
    state_.uploaded_hash = hash;
    applied_ = kUploadedCommand;
    requested_ = kUploadedCommand;
    return true;
}
