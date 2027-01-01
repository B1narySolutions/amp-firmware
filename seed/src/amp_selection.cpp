#include "amp_selection.h"

void AmpSelection::LoadDefault() { state_.model_ready = engine_.load_amp(state_.amp); }

bool AmpSelection::ApplyRequest() {
    if (requested_.command == kUploadedCommand)
        return ApplyUpload();
    if (requested_.command == applied_)
        return false;

    applied_ = requested_.command;
    state_.bypass = applied_ == kBypassCommand;
    if (state_.bypass) {
        engine_.enter_bypass();
        return true;
    }
    state_.amp = static_cast<AmpId>(applied_);
    state_.model_ready = engine_.load_amp(state_.amp);
    state_.uploaded = false;
    return true;
}

bool AmpSelection::ApplyUpload() {
    const float *weights = requested_.upload_weights;
    requested_.upload_weights = nullptr;
    // The touchscreen resends its whole state every 5 s: don't reload a model that's running.
    const bool running = applied_ == kUploadedCommand && state_.uploaded_hash == requested_.upload_hash && state_.model_ready;
    if (!weights || running)
        return false;

    applied_ = kUploadedCommand;
    state_.bypass = false;
    state_.model_ready = engine_.load_uploaded(weights);
    state_.uploaded = true;
    state_.uploaded_hash = requested_.upload_hash;
    return true;
}
