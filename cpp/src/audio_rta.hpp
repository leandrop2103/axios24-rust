#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace axios24 {

constexpr size_t FFT_SIZE = 2048;
constexpr uint32_t RTA_SAMPLE_RATE = 48000;

struct RtaSnapshot {
    std::array<float, 64> bins_db;
    float peak_freq_hz = 1000.0f;
    float peak_db = -85.0f;
    float input_rms_db = -90.0f;

    RtaSnapshot() {
        bins_db.fill(-85.0f);
    }
};

void fft_in_place(std::vector<float>& re, std::vector<float>& im);
RtaSnapshot compute_rta_from_pcm(const float* samples, size_t count, uint32_t sample_rate);
inline RtaSnapshot compute_rta_from_pcm(const std::vector<float>& samples, uint32_t sample_rate) {
    return compute_rta_from_pcm(samples.data(), samples.size(), sample_rate);
}

std::vector<std::pair<uint32_t, std::string>> list_audio_input_devices();

class LiveAudioRtaEngine {
public:
    bool active = false;
    uint32_t selected_device_id = 0;
    std::vector<std::pair<uint32_t, std::string>> available_devices;

    LiveAudioRtaEngine();
    ~LiveAudioRtaEngine();

    void refresh_devices();
    void start(uint32_t device_id);
    void stop();
    RtaSnapshot latest_snapshot() const;

private:
    struct SharedCapture {
        std::atomic<bool> stop{false};
        mutable std::mutex snap_mtx;
        RtaSnapshot snap;
    };

    std::shared_ptr<SharedCapture> shared_;
    std::thread worker_;
};

} // namespace axios24
