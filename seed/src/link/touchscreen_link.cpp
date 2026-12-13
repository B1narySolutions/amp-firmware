#include "link/touchscreen_link.h"
#include "audio/nam_audio.h"
#include "daisy_seed.h"
#include "link/link_uart.h"
#include "models/a2_lite.h"
#include "slp_receiver.h"
#include "tuner.h"
#include <atomic>
#include <bit>
#include <cstring>

namespace touchscreen_link {
static Handlers handlers;

static slp_receiver_t link_rx;
static slp_rx_config_t link_cfg;   // kept so SendTelemetry can restart the handshake
static uint32_t link_rx_bytes = 0; // bytes received since boot, to notice bytes arriving while the link is down

// SD amp profiles: the receiver writes and CRC-checks an upload into the staging buffer. A
// selected one is copied out at once, because the next upload may overwrite staging, and waits
// there for TakeSelectedProfile.
static uint8_t upload_staging[A2Lite::kWeights * sizeof(float)];
static float upload_pending[A2Lite::kWeights];
static bool upload_requested = false;
static uint32_t upload_requested_hash = 0;

// The meters, raised by the audio callback and reset by SendTelemetry.
static std::atomic<float> in_peak{0.0f};
static std::atomic<float> out_peak{0.0f};
static std::atomic<uint32_t> clip_count{0};
static_assert(std::atomic<float>::is_always_lock_free, "Audio atomics must be lock-free");

// The tuner (../touchscreen/seed-dsp/tuner): while the touchscreen's tuner page is open, the audio
// callback feeds the guitar's input to the detector and the main loop sends its reading 20 times
// a second. It stops if the page goes quiet for SLP_TUNER_TIMEOUT_MS.
static tuner::Detector tuner_detector; // about 50 KB
static_assert(static_cast<double>(tuner::Detector::kRate) == NamAudio::kSampleRate, "The tuner is designed for another sample rate");
static std::atomic<bool> tuner_feed{false}; // the audio callback pushes input to the detector
static std::atomic<bool> tuner_mute{false}; // silence the output while tuning
static bool tuner_running = false;          // main loop
static uint32_t tuner_heard_ms = 0;         // the last SET_TUNER, main loop
static_assert(SLP_TUNER_TIMEOUT_MS > 2 * SLP_TUNER_REPEAT_MS, "One lost SET_TUNER must not stop the tuner");
static constexpr uint32_t kTunerPeriodMs = 50;
// The Seed's real audio rate: libDaisy's PLL3 (16 MHz / 6 * 295 / 16 = 49.167 MHz) through the
// SAI's divide by 1024 is 48014.3 Hz, not the 48000 it reports. Pitches read 0.52 cents flat
// without this.
static constexpr float kSeedAudioRate = 16e6f / 6.0f * 295.0f / 16.0f / 1024.0f;

// When SendTelemetry last sent each message.
static uint32_t last_status_ms = 0;
static uint32_t last_meters_ms = 0;
static uint32_t last_tuner_ms = 0;
// Handshake recovery: when the link was last up or quiet, and the byte count then.
static uint32_t link_ok_ms = 0;
static uint32_t link_bytes_mark = 0;

// The built-in amps for HELLO, in AmpId order, named by AmpName (filled in Init).
static slp_builtin_t builtins[kAmpCount];

static void LinkSend(void *, const uint8_t *bytes, size_t len) {
    // At most ~270 bytes, about 12 ms at 230400 baud; audio keeps running in its interrupt, and
    // reception keeps filling the ring from the DMA interrupt meanwhile.
    link_uart::Send(bytes, len);
}

static uint32_t LinkNow(void *) { return daisy::System::GetNow(); }

// Volume is 0..100. A squared curve is close to an audio taper and needs no libm.
static void OnMaster(void *, uint8_t volume, bool muted) {
    const float v = volume / 100.0f;
    handlers.set_master_gain(muted ? 0.0f : v * v);
}

static void OnSelectModel(void *, const slp_select_model_t *m, const uint8_t *weights) {
    // An SD profile the receiver holds (CRC verified): take a copy and switch to it in the main
    // loop. One it doesn't hold yet keeps the current sound; the touchscreen uploads it, then
    // selects it again.
    if (m->kind == SLP_MODEL_UPLOADED) {
        if (weights) {
            memcpy(upload_pending, weights, sizeof(upload_pending));
            upload_requested_hash = m->hash;
            upload_requested = true;
        }
        return;
    }
    if (m->kind == SLP_MODEL_BUILTIN && m->builtin_id >= 1 && m->builtin_id <= kAmpCount)
        handlers.select_amp(m->builtin_id);
    else if (m->kind == SLP_MODEL_BYPASS)
        handlers.select_amp(0);
}

static void OnLink(void *, bool up) { daisy::DaisySeed::PrintLine(">>> touchscreen link %s", up ? "up" : "lost"); }

// The tuner page opened, closed, or repeated its state (main loop, from Poll).
static void OnTuner(void *, bool on, bool mute) {
    tuner_heard_ms = daisy::System::GetNow();
    if (on && !tuner_running) {
        // tuner_feed is false, so the audio callback isn't pushing: safe to clear the detector.
        tuner_detector.Reset();
        daisy::DaisySeed::PrintLine(">>> tuner on%s", mute ? " (output muted)" : "");
    } else if (!on && tuner_running) {
        daisy::DaisySeed::PrintLine(">>> tuner off");
    }
    tuner_running = on;
    tuner_mute.store(on && mute, std::memory_order_relaxed);
    tuner_feed.store(on, std::memory_order_relaxed);
}

static void StopTunerIfAbandoned() {
    if (tuner_running && daisy::System::GetNow() - tuner_heard_ms > SLP_TUNER_TIMEOUT_MS) {
        daisy::DaisySeed::PrintLine(">>> tuner off (the touchscreen stopped asking)");
        OnTuner(nullptr, false, false);
    }
}

// The rig keeps its own copy of the protocol's effect ids.
static_assert(fx::Rig::kGate == int{SLP_FX_GATE} && fx::Rig::kComp == int{SLP_FX_COMP} && fx::Rig::kDrive == int{SLP_FX_DRIVE} && fx::Rig::kAmp == int{SLP_FX_AMP} && fx::Rig::kChorus == int{SLP_FX_CHORUS} && fx::Rig::kDelay == int{SLP_FX_DELAY} && fx::Rig::kReverb == int{SLP_FX_REVERB});

// The effects, their knobs and the chain order, from the touchscreen's full UI. The rig ignores
// the effects it doesn't run, the cabinet among them: the cabinet EQ keeps each amp's default
// (NamAudio::LoadAmpModel).
static void OnFx(void *, uint8_t fx, bool on, uint8_t model) { handlers.rig->SetFx(fx, on, model); }

static void OnParam(void *, uint16_t id, int16_t value) { handlers.rig->SetParam(id, value); }

static void OnChain(void *, const uint8_t *fx, uint8_t len) { handlers.rig->SetChain(fx, len); }

void Init(const Handlers &link_handlers) {
    handlers = link_handlers;
    tuner_detector.SetSampleRate(kSeedAudioRate);
    link_uart::Init();

    // The receiver: a new boot_id every boot tells the touchscreen to resend everything.
    daisy::Random::Init();
    slp_rx_config_t &cfg = link_cfg;
    cfg.send = LinkSend;
    cfg.now_ms = LinkNow;
    cfg.boot_id = daisy::Random::GetValue();
    cfg.fw_version = "nam-a2";
    cfg.sample_rate_hz = static_cast<uint32_t>(NamAudio::kSampleRate);
    cfg.block_size = NamAudio::kBlockSize;
    for (int i = 0; i < kAmpCount; ++i) {
        builtins[i].id = static_cast<uint8_t>(i + 1);
        // A copy loop: snprintf would link more of newlib for a plain copy.
        const char *name = AmpName(static_cast<AmpId>(i + 1));
        size_t k = 0;
        for (; k + 1 < sizeof(builtins[i].name) && name[k]; ++k)
            builtins[i].name[k] = name[k];
        builtins[i].name[k] = '\0';
    }
    cfg.builtins = builtins;
    cfg.builtin_count = kAmpCount;
    cfg.model_buf = upload_staging;
    cfg.model_buf_size = sizeof(upload_staging);
    cfg.on_master = OnMaster;
    cfg.on_select_model = OnSelectModel;
    cfg.on_link = OnLink;
    cfg.on_fx = OnFx;
    cfg.on_param = OnParam;
    cfg.on_chain = OnChain;
    cfg.on_tuner = OnTuner;
    slp_rx_init(&link_rx, &cfg);
}

void Poll() {
    StopTunerIfAbandoned();

    // Hand the received bytes to the receiver, which calls the handlers above.
    uint8_t buf[256];
    const size_t n = link_uart::Read(buf, sizeof(buf));
    link_rx_bytes += static_cast<uint32_t>(n);
    if (n)
        slp_rx_feed(&link_rx, buf, n);
    slp_rx_poll(&link_rx);
}

bool TakeSelectedProfile(Profile &profile) {
    if (!upload_requested)
        return false;
    upload_requested = false;
    profile.weights = upload_pending;
    profile.hash = upload_requested_hash;
    return true;
}

void FeedTuner(const float *guitar, size_t frame_count) noexcept {
    if (tuner_feed.load(std::memory_order_relaxed))
        tuner_detector.Push(guitar, frame_count);
}

bool TunerMuted() noexcept { return tuner_mute.load(std::memory_order_relaxed); }

// Raise a meter peak if this block's is higher; SendTelemetry resets it.
static void RaisePeak(std::atomic<float> &peak, float value) {
    float previous = peak.load(std::memory_order_relaxed);
    while (value > previous && !peak.compare_exchange_weak(previous, value, std::memory_order_relaxed)) {
    }
}

void RecordPeaks(float block_in_peak, float block_out_peak) noexcept {
    if (block_out_peak >= 1.0f)
        clip_count.fetch_add(1, std::memory_order_relaxed);
    RaisePeak(in_peak, block_in_peak);
    RaisePeak(out_peak, block_out_peak);
}

// 2000 * log10(x), without libm (its log10f alone is about 800 bytes of flash): x = m * 2^e with
// m in [1, 2), and ln(m) from the atanh series; t <= 1/3, so four terms are within 0.0001 dB.
static int16_t PeakToCentiDb(float x) {
    if (!(x > 1e-6f))
        return SLP_METER_SILENCE;
    const uint32_t bits = std::bit_cast<uint32_t>(x);
    const int32_t e = static_cast<int32_t>((bits >> 23) & 0xffu) - 127;
    const float m = std::bit_cast<float>((bits & 0x007fffffu) | 0x3f800000u);
    const float t = (m - 1.0f) / (m + 1.0f);
    const float t2 = t * t;
    const float ln_m = 2.0f * t * (1.0f + t2 * (1.0f / 3.0f + t2 * (0.2f + t2 * (1.0f / 7.0f))));
    return static_cast<int16_t>(602.05999f * static_cast<float>(e) + 868.58896f * ln_m);
}

// STATUS twice a second, METERS about 30 times a second.
void SendTelemetry(const Status &status) {
    const uint32_t now_ms = daisy::System::GetNow();
    if (now_ms - last_status_ms >= 500) {
        last_status_ms = now_ms;
        // Frames arriving but no link for 3 s: the touchscreen already knows this boot and sent
        // its one HELLO reply when it couldn't arrive (say, a cable connected one wire at a
        // time), so it won't send another. A new boot_id makes it answer and resend everything,
        // as after a reboot of the Seed, without touching the audio.
        if (slp_rx_link_up(&link_rx) || link_rx_bytes == link_bytes_mark)
            link_ok_ms = now_ms;
        else if (now_ms - link_ok_ms >= 3000) {
            link_cfg.boot_id = daisy::Random::GetValue();
            slp_rx_init(&link_rx, &link_cfg);
            link_ok_ms = now_ms;
            daisy::DaisySeed::PrintLine(">>> touchscreen link: restarting the handshake");
        }
        link_bytes_mark = link_rx_bytes;
        slp_status_t st{};
        st.cpu_avg_x10 = static_cast<uint16_t>(status.cpu_avg_x10);
        st.cpu_peak_x10 = static_cast<uint16_t>(status.cpu_peak_x10);
        st.overruns = status.overruns;
        st.model_kind = status.bypass ? SLP_MODEL_BYPASS : status.uploaded ? SLP_MODEL_UPLOADED : SLP_MODEL_BUILTIN;
        st.builtin_id = status.bypass || status.uploaded ? 0 : static_cast<uint8_t>(status.amp);
        st.model_hash = status.uploaded && !status.bypass ? status.uploaded_hash : 0;
        st.flags = SLP_STATUS_AUDIO_RUNNING | (status.bypass ? SLP_STATUS_BYPASS : 0) | (!status.bypass && !status.model_ready ? SLP_STATUS_MODEL_FAILED : 0);
        st.flags |= SLP_STATUS_HAS_TUNER;
        slp_rx_send_status(&link_rx, &st);
    }
    // The tuner's reading, 20 times a second while it's on (the detection takes well under 1 ms).
    if (tuner_running && now_ms - last_tuner_ms >= kTunerPeriodMs) {
        last_tuner_ms = now_ms;
        const tuner::Detector::Result r = tuner_detector.Estimate();
        slp_tuner_t t{};
        t.freq_mhz = r.hz > 0 ? static_cast<uint32_t>(r.hz * 1000.0f + 0.5f) : 0;
        t.level_cdb = r.level_db > -120.0f ? static_cast<int16_t>(r.level_db * 100.0f) : SLP_METER_SILENCE;
        const float clarity = r.clarity * 100.0f + 0.5f;
        t.clarity = static_cast<uint8_t>(clarity < 0 ? 0 : clarity > 100 ? 100 : clarity);
        slp_rx_send_tuner(&link_rx, &t);
    }
    if (now_ms - last_meters_ms >= 33) {
        last_meters_ms = now_ms;
        slp_meters_t m{};
        m.in_peak_cdb = PeakToCentiDb(in_peak.exchange(0.0f));
        m.out_peak_cdb = PeakToCentiDb(out_peak.exchange(0.0f));
        m.clip_count = clip_count.load(std::memory_order_relaxed);
        slp_rx_send_meters(&link_rx, &m);
    }
}
} // namespace touchscreen_link
