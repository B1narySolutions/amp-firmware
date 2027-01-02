#include "link/touchscreen_link.h"
#include "audio/nam_audio.h"
#include "daisy_seed.h"
#include "interval.h"
#include "link/link_uart.h"
#include "models/a2_lite.h"
#include "slp_params.h"
#include "slp_receiver.h"
#include "tuner.h"
#include "usb_log.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>

namespace touchscreen_link {
static Handlers handlers;

static slp_receiver_t link_rx;
static slp_rx_config_t link_cfg;
static uint32_t link_rx_bytes = 0;

// The next upload may overwrite staging, so a selected profile
// is copied out at once.
static uint8_t upload_staging[A2Lite::kWeights * sizeof(float)];
static float upload_pending[A2Lite::kWeights];

// Raised by the audio callback and reset by SendTelemetry.
static std::atomic<float> in_peak{0.0f};
static std::atomic<float> out_peak{0.0f};
static std::atomic<uint32_t> clip_count{0};
static_assert(std::atomic<float>::is_always_lock_free, "Audio atomics must be lock-free");

static tuner::Detector tuner_detector;
static_assert(static_cast<double>(tuner::Detector::kRate) == NamAudio::kSampleRate, "The tuner is designed for another sample rate");
static std::atomic<bool> tuner_feed{false};
static std::atomic<bool> tuner_mute{false};
static bool tuner_running = false;
static uint32_t tuner_heard_ms = 0;
static_assert(SLP_TUNER_TIMEOUT_MS > 2 * SLP_TUNER_REPEAT_MS, "One lost SET_TUNER must not stop the tuner");
// The Seed's real audio rate: libDaisy's PLL3 (16 MHz / 6 * 295 / 16 = 49.167 MHz) through the
// SAI's divide by 1024 is 48014.3 Hz, not the 48000 it reports. Pitches read 0.52 cents flat
// without this.
static constexpr float kSeedAudioRate = 16e6f / 6.0f * 295.0f / 16.0f / 1024.0f;

static Interval status_interval(500);
static Interval meters_interval(33);
static Interval tuner_interval(50);
static Interval battery_interval(SLP_BATTERY_PERIOD_MS);

static constexpr uint32_t kHandshakeTimeoutMs = 3000;
static uint32_t link_ok_ms = 0;
static uint32_t link_bytes_mark = 0;

static slp_builtin_t builtins[kAmpCount];

static void LinkSend(void *, const uint8_t *bytes, size_t len) {
    // At most ~270 bytes, about 12 ms at 230400 baud.
    link_uart::Send(bytes, len);
}

static uint32_t LinkNow(void *) { return daisy::System::GetNow(); }

static void OnMaster(void *, uint8_t volume, bool muted) { handlers.set_master_gain(muted ? 0.0f : VolumeGain(volume)); }

static void OnSelectModel(void *, const slp_select_model_t *m, const uint8_t *weights) {
    // The touchscreen uploads a profile the Seed doesn't hold, then selects it again.
    if (m->kind == SLP_MODEL_UPLOADED) {
        if (weights) {
            memcpy(upload_pending, weights, sizeof(upload_pending));
            handlers.select_upload(upload_pending, m->hash);
        }
        return;
    }
    if (m->kind == SLP_MODEL_BUILTIN && m->builtin_id >= 1 && m->builtin_id <= kAmpCount)
        handlers.select_amp(m->builtin_id);
    else if (m->kind == SLP_MODEL_BYPASS)
        handlers.select_amp(0);
}

static void OnLink(void *, bool up) { usb_log::PrintLine(">>> touchscreen link %s", up ? "up" : "lost"); }

static void OnTuner(void *, bool on, bool mute) {
    tuner_heard_ms = daisy::System::GetNow();
    if (on && !tuner_running) {
        // tuner_feed is false, so the audio callback isn't pushing: safe to clear the detector.
        tuner_detector.Reset();
        usb_log::PrintLine(">>> tuner on%s", mute ? " (output muted)" : "");
    } else if (!on && tuner_running) {
        usb_log::PrintLine(">>> tuner off");
    }
    tuner_running = on;
    tuner_mute.store(on && mute, std::memory_order_relaxed);
    tuner_feed.store(on, std::memory_order_relaxed);
}

static void StopTunerIfAbandoned() {
    if (tuner_running && daisy::System::GetNow() - tuner_heard_ms > SLP_TUNER_TIMEOUT_MS) {
        usb_log::PrintLine(">>> tuner off (the touchscreen stopped asking)");
        OnTuner(nullptr, false, false);
    }
}

static_assert(fx::Rig::kGate == int{SLP_FX_GATE} && fx::Rig::kComp == int{SLP_FX_COMP} && fx::Rig::kDrive == int{SLP_FX_DRIVE} && fx::Rig::kAmp == int{SLP_FX_AMP} && fx::Rig::kChorus == int{SLP_FX_CHORUS} && fx::Rig::kDelay == int{SLP_FX_DELAY} && fx::Rig::kReverb == int{SLP_FX_REVERB});

static_assert(fx::Rig::kChainMax >= SLP_FX_COUNT - 1, "The rig can't hold the longest chain SET_CHAIN carries");

// The rig ignores the effects it doesn't run, the cabinet among them: the cabinet EQ keeps each
// amp's default (NamAudio::LoadAmpModel).
static void OnFx(void *, uint8_t fx, bool on, uint8_t model) { handlers.rig->SetFx(fx, on, model); }

static void OnParam(void *, uint16_t id, int16_t value) {
    if (id == SLP_P_AUX_VOLUME)
        handlers.set_aux_gain(VolumeGain(std::clamp<int>(value, 0, 100)));
    else
        handlers.rig->SetParam(id, value);
}

static void OnChain(void *, const uint8_t *fx, uint8_t len) { handlers.rig->SetChain(fx, len); }

static void OnResetSpeaker(void *) { handlers.reset_speaker(); }

static void ListBuiltins() {
    for (int i = 0; i < kAmpCount; ++i) {
        builtins[i].id = static_cast<uint8_t>(i + 1);
        // A copy loop: snprintf would link more of newlib for a plain copy.
        const char *name = AmpName(static_cast<AmpId>(i + 1));
        size_t k = 0;
        for (; k + 1 < sizeof(builtins[i].name) && name[k]; ++k)
            builtins[i].name[k] = name[k];
        builtins[i].name[k] = '\0';
    }
}

// A new boot_id tells the touchscreen to resend everything.
static void StartHandshake() {
    link_cfg.boot_id = daisy::Random::GetValue();
    slp_rx_init(&link_rx, &link_cfg);
}

void Init(const Handlers &link_handlers) {
    handlers = link_handlers;
    tuner_detector.SetSampleRate(kSeedAudioRate);
    link_uart::Init();
    daisy::Random::Init();
    ListBuiltins();

    slp_rx_config_t &cfg = link_cfg;
    cfg.send = LinkSend;
    cfg.now_ms = LinkNow;
    cfg.fw_version = "nam-a2";
    cfg.sample_rate_hz = static_cast<uint32_t>(NamAudio::kSampleRate);
    cfg.block_size = NamAudio::kBlockSize;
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
    cfg.on_reset_speaker = OnResetSpeaker;
    StartHandshake();
}

void Poll() {
    StopTunerIfAbandoned();

    uint8_t buf[256];
    const size_t n = link_uart::Read(buf, sizeof(buf));
    link_rx_bytes += static_cast<uint32_t>(n);
    if (n)
        slp_rx_feed(&link_rx, buf, n);
    slp_rx_poll(&link_rx);
}

void FeedTuner(const float *guitar, size_t frame_count) noexcept {
    if (tuner_feed.load(std::memory_order_relaxed))
        tuner_detector.Push(guitar, frame_count);
}

bool TunerMuted() noexcept { return tuner_mute.load(std::memory_order_relaxed); }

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

// 2000 * log10(x), without libm: x = m * 2^e with m in [1, 2), and ln(m) from the atanh series;
// t <= 1/3, so four terms are within about 0.0001 dB.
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

// Tenths of a percent of the block budget.
static uint16_t TenthsOfBudget(uint32_t us) { return static_cast<uint16_t>(us * 1000 / audio_format::kBlockBudgetUs); }

// Bytes arriving but no link for 3 s: the touchscreen already knows this boot and sent
// its one HELLO reply when it couldn't arrive (say, a cable connected one wire at a
// time), so it won't send another. A new boot_id makes it answer and resend everything,
// as after a reboot of the Seed, without touching the audio.
static void RestartStuckHandshake(uint32_t now_ms) {
    const bool touchscreen_silent = link_rx_bytes == link_bytes_mark;
    link_bytes_mark = link_rx_bytes;
    if (slp_rx_link_up(&link_rx) || touchscreen_silent) {
        link_ok_ms = now_ms;
    } else if (now_ms - link_ok_ms >= kHandshakeTimeoutMs) {
        StartHandshake();
        link_ok_ms = now_ms;
        usb_log::PrintLine(">>> touchscreen link: restarting the handshake");
    }
}

static void SendStatus(const Status &status) {
    const AmpSelection::State &selection = status.selection;
    slp_status_t st{};
    st.cpu_avg_x10 = TenthsOfBudget(status.timing.avg_us);
    st.cpu_peak_x10 = TenthsOfBudget(status.timing.max_us);
    st.overruns = status.timing.total_overruns;
    st.flags = SLP_STATUS_HAS_TUNER;

    if (selection.bypass) {
        st.model_kind = SLP_MODEL_BYPASS;
        st.flags |= SLP_STATUS_BYPASS;
    } else if (selection.uploaded) {
        st.model_kind = SLP_MODEL_UPLOADED;
        st.model_hash = selection.uploaded_hash;
    } else {
        st.model_kind = SLP_MODEL_BUILTIN;
        st.builtin_id = static_cast<uint8_t>(selection.amp);
    }

    if (!selection.bypass && !selection.model_ready)
        st.flags |= SLP_STATUS_MODEL_FAILED;
    if (status.audio_running)
        st.flags |= SLP_STATUS_AUDIO_RUNNING;
    if (status.board.speaker_fault)
        st.flags |= SLP_STATUS_SPEAKER_FAULT;
    slp_rx_send_status(&link_rx, &st);
}

static void SendTunerReading() {
    const tuner::Detector::Result reading = tuner_detector.Estimate();
    slp_tuner_t t{};
    t.freq_mhz = reading.hz > 0 ? static_cast<uint32_t>(reading.hz * 1000.0f + 0.5f) : 0;
    t.level_cdb = reading.level_db > -120.0f ? static_cast<int16_t>(reading.level_db * 100.0f) : SLP_METER_SILENCE;
    t.clarity = static_cast<uint8_t>(std::clamp(reading.clarity * 100.0f + 0.5f, 0.0f, 100.0f));
    slp_rx_send_tuner(&link_rx, &t);
}

static void SendBattery(float volts) {
    const slp_battery_t battery{static_cast<uint16_t>(volts * 1000.0f + 0.5f)};
    slp_rx_send_battery(&link_rx, &battery);
}

static void SendMeters() {
    slp_meters_t m{};
    m.in_peak_cdb = PeakToCentiDb(in_peak.exchange(0.0f));
    m.out_peak_cdb = PeakToCentiDb(out_peak.exchange(0.0f));
    m.clip_count = clip_count.load(std::memory_order_relaxed);
    slp_rx_send_meters(&link_rx, &m);
}

void SendTelemetry(const Status &status) {
    const uint32_t now_ms = daisy::System::GetNow();
    if (status_interval.Due(now_ms)) {
        RestartStuckHandshake(now_ms);
        SendStatus(status);
    }
    if (tuner_running && tuner_interval.Due(now_ms))
        SendTunerReading();
    if (battery_interval.Due(now_ms))
        SendBattery(status.board.battery_volts);
    if (meters_interval.Due(now_ms))
        SendMeters();
}
}
