#include "amp_selection.h"
#include <cassert>
#include <iostream>

static int amp_loads, upload_loads, bypasses;
static AmpId loaded_amp;
static const float *loaded_weights;
static bool load_succeeds;

static const float kWeights[1] = {};

static AmpSelection Booted() {
    amp_loads = upload_loads = bypasses = 0;
    load_succeeds = true;
    AmpSelection::Engine engine;
    engine.load_amp = [](AmpId amp) {
        ++amp_loads;
        loaded_amp = amp;
        return load_succeeds;
    };
    engine.load_uploaded = [](const float *weights) {
        ++upload_loads;
        loaded_weights = weights;
        return load_succeeds;
    };
    engine.enter_bypass = [] { ++bypasses; };
    AmpSelection selection(engine);
    selection.LoadDefault();
    return selection;
}

static void Select(AmpSelection &selection, AmpId amp) { selection.Request(static_cast<uint32_t>(amp)); }

static bool ApplyUpload(AmpSelection &selection, uint32_t hash) {
    selection.RequestUpload(kWeights, hash);
    return selection.ApplyRequest();
}

static void TestBoot() {
    AmpSelection selection = Booted();
    assert(amp_loads == 1 && loaded_amp == AmpId::Fender && selection.Current().model_ready);
    assert(!selection.ApplyRequest());
    Select(selection, AmpId::Fender);
    assert(!selection.ApplyRequest() && amp_loads == 1);
}

static void TestAmps() {
    AmpSelection selection = Booted();
    Select(selection, AmpId::Vox);
    Select(selection, AmpId::Marshall);
    assert(amp_loads == 1);
    assert(selection.ApplyRequest() && amp_loads == 2 && loaded_amp == AmpId::Marshall);
    assert(selection.Current().amp == AmpId::Marshall);

    Select(selection, AmpId::Marshall);
    assert(!selection.ApplyRequest() && amp_loads == 2);
}

static void TestBypass() {
    AmpSelection selection = Booted();
    selection.Request(0);
    assert(selection.ApplyRequest() && bypasses == 1 && amp_loads == 1);
    assert(selection.Current().bypass && selection.Current().amp == AmpId::Fender);
    selection.Request(0);
    assert(!selection.ApplyRequest() && bypasses == 1);

    Select(selection, AmpId::Fender);
    assert(selection.ApplyRequest() && amp_loads == 2 && !selection.Current().bypass);
}

static void TestUploads() {
    AmpSelection selection = Booted();
    assert(ApplyUpload(selection, 7) && upload_loads == 1 && loaded_weights == kWeights);
    assert(selection.Current().uploaded && selection.Current().uploaded_hash == 7);
    assert(!selection.ApplyRequest());

    assert(!ApplyUpload(selection, 7) && upload_loads == 1);
    assert(ApplyUpload(selection, 8) && upload_loads == 2);

    Select(selection, AmpId::Fender);
    assert(selection.ApplyRequest() && amp_loads == 2 && !selection.Current().uploaded);
    assert(ApplyUpload(selection, 8) && upload_loads == 3);

    selection.Request(0);
    assert(selection.ApplyRequest() && selection.Current().bypass);
    assert(ApplyUpload(selection, 8) && upload_loads == 4 && !selection.Current().bypass);
}

static void TestLastRequestWins() {
    AmpSelection selection = Booted();
    selection.RequestUpload(kWeights, 7);
    Select(selection, AmpId::Vox);
    assert(selection.ApplyRequest() && loaded_amp == AmpId::Vox && upload_loads == 0);
    assert(!selection.ApplyRequest());

    Select(selection, AmpId::Marshall);
    selection.RequestUpload(kWeights, 7);
    assert(selection.ApplyRequest() && upload_loads == 1 && loaded_amp == AmpId::Vox);
    assert(!selection.ApplyRequest());
}

static void TestFailedLoads() {
    AmpSelection selection = Booted();
    load_succeeds = false;
    assert(ApplyUpload(selection, 7) && !selection.Current().model_ready);
    assert(ApplyUpload(selection, 7) && upload_loads == 2);
    load_succeeds = true;
    assert(ApplyUpload(selection, 7) && selection.Current().model_ready);
    assert(!ApplyUpload(selection, 7) && upload_loads == 3);

    load_succeeds = false;
    Select(selection, AmpId::Vox);
    assert(selection.ApplyRequest() && !selection.Current().model_ready);
    assert(!selection.ApplyRequest());
}

int main() {
    TestBoot();
    TestAmps();
    TestBypass();
    TestUploads();
    TestLastRequestWins();
    TestFailedLoads();
    std::cout << "Amp selection: requests, bypass, uploads and failed loads passed\n";
}
