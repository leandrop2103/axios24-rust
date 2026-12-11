#pragma once
#include "dsp.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace axios24 {

constexpr size_t MT_SAMPLE_RATE = 48000;
constexpr size_t MT_MAX_CHANNELS = 24;

struct LoadedTrack {
    std::string name;
    size_t channel_idx = 0; // 0..23 -> CH1..CH24
    std::shared_ptr<std::vector<float>> samples;
    bool muted = false;
    bool solo = false;
};

struct PeqBandParam {
    PeqBandMode mode = PeqBandMode::Peaking;
    float freq = 1000.0f;
    float gain_db = 0.0f;
    float q = 1.5f;
};

struct ChannelDspParams {
    float gain_db = 20.0f; // 0..60
    float fader_db = 0.0f;
    bool muted = false;
    bool solo = false;
    int pan = 0; // -100..100
    bool phase_invert = false;
    bool to_main_lr = true;
    bool gate_enabled = false;
    float gate_threshold_db = -40.0f;
    bool comp_enabled = false;
    float comp_threshold_db = -18.0f;
    float comp_ratio = 3.0f;
    float comp_gain_db = 0.0f;
    bool eq_enabled = false;
    bool hpf_enabled = false;
    float hpf_freq = 20.0f;
    FilterFamily hpf_family = FilterFamily::Butterworth;
    FilterSlope hpf_slope = FilterSlope::Slope18dB;
    bool lpf_enabled = false;
    float lpf_freq = 20000.0f;
    FilterFamily lpf_family = FilterFamily::Butterworth;
    FilterSlope lpf_slope = FilterSlope::Slope12dB;
    size_t peq_count = 4;
    bool is_output = false;
    std::array<PeqBandParam, 7> peq = {{
        {PeqBandMode::LowShelf, 80.0f, 0.0f, 1.0f},
        {PeqBandMode::Peaking, 400.0f, 0.0f, 1.5f},
        {PeqBandMode::Peaking, 2500.0f, 0.0f, 1.5f},
        {PeqBandMode::HighShelf, 10000.0f, 0.0f, 1.0f},
        {PeqBandMode::Peaking, 1000.0f, 0.0f, 1.5f},
        {PeqBandMode::Peaking, 4000.0f, 0.0f, 1.5f},
        {PeqBandMode::Peaking, 8000.0f, 0.0f, 1.5f},
    }};
};

struct ConsoleDspSnapshot {
    std::array<ChannelDspParams, MT_MAX_CHANNELS> channels{};
    ChannelDspParams main_l{};
    ChannelDspParams main_r{};
    float main_l_db = 0.0f;
    float main_r_db = 0.0f;
    bool main_l_muted = false;
    bool main_r_muted = false;

    ConsoleDspSnapshot() {
        main_l.is_output = true;
        main_l.peq_count = 7;
        main_r.is_output = true;
        main_r.peq_count = 7;
    }
};

std::string clean_track_name(const std::string& path);
bool parse_wav_file(const std::string& path, std::vector<std::vector<float>>& out_channels, std::string& err_msg);

class MultitrackEngine {
public:
    struct SharedAudio {
        std::mutex tracks_mtx;
        std::vector<LoadedTrack> tracks;

        std::mutex snap_mtx;
        ConsoleDspSnapshot snapshot;

        std::mutex meters_mtx;
        std::array<float, MT_MAX_CHANNELS + 2> channel_meters_db;

        std::atomic<bool> playing{false};
        std::atomic<bool> looping{true};
        std::atomic<bool> stop_thread{false};
        std::atomic<size_t> cursor_samples{0};
        std::atomic<size_t> total_samples{0};

        SharedAudio() {
            channel_meters_db.fill(-90.0f);
        }
    };

    std::shared_ptr<SharedAudio> shared;
    std::string status = "Nenhum multitrack carregado";

    MultitrackEngine();
    ~MultitrackEngine();

    bool load_wav_paths(const std::vector<std::string>& paths, size_t& out_count, std::string& err_msg);
    void play();
    void pause();
    void stop();
    void clear();

private:
    bool thread_started_ = false;
    std::thread worker_;
    void ensure_audio_thread();
};

} // namespace axios24
