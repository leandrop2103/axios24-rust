#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace axios24 {

constexpr double DSP_SAMPLE_RATE = 48000.0;
constexpr double DSP_PI = 3.14159265358979323846;

inline constexpr std::array<float, 31> GEQ_FREQS = {
    20.0f, 25.0f, 31.5f, 40.0f, 50.0f, 63.0f, 80.0f, 100.0f, 125.0f, 160.0f, 200.0f,
    250.0f, 315.0f, 400.0f, 500.0f, 630.0f, 800.0f, 1000.0f, 1250.0f, 1600.0f, 2000.0f,
    2500.0f, 3150.0f, 4000.0f, 5000.0f, 6300.0f, 8000.0f, 10000.0f, 12500.0f, 16000.0f, 20000.0f
};

inline constexpr std::array<const char*, 31> GEQ_LABELS = {
    "20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160", "200", "250", "315", "400",
    "500", "630", "800", "1k", "1.25k", "1.6k", "2k", "2.5k", "3.15k", "4k", "5k", "6.3k", "8k",
    "10k", "12.5k", "16k", "20k"
};

enum class FilterFamily : int {
    Butterworth = 0,
    Bessel = 1,
    LinkwitzRiley = 2
};

const char* filter_family_label(FilterFamily f);
const char* filter_family_short(FilterFamily f);

enum class FilterSlope : int {
    Slope12dB = 0,
    Slope18dB = 1,
    Slope24dB = 2,
    Slope30dB = 3,
    Slope36dB = 4,
    Slope42dB = 5,
    Slope48dB = 6
};

const char* filter_slope_label(FilterSlope s);

std::pair<FilterFamily, FilterSlope> decode_hpf_lpf_id(uint16_t raw_id, bool is_lpf);
uint16_t encode_hpf_lpf_id(FilterFamily family, FilterSlope slope, bool is_lpf);

enum class PeqBandMode : int {
    Peaking = 0,
    LowShelf = 1,
    HighShelf = 2
};

PeqBandMode peq_mode_from_reg(uint16_t val);
uint16_t peq_mode_to_reg(PeqBandMode m);
const char* peq_mode_label(PeqBandMode m);

struct BiquadCoeffs {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;

    double eval_db(double freq) const;
};

BiquadCoeffs peq_band_biquad(PeqBandMode mode, float freq, float gain_db, float q);
std::vector<BiquadCoeffs> hpf_lpf_stages(float freq, FilterFamily family, FilterSlope slope, bool is_lpf);
float eval_stages_db(const std::vector<BiquadCoeffs>& stages, double freq);

inline float freq_to_norm_x(float freq) {
    float f = freq < 20.0f ? 20.0f : (freq > 20000.0f ? 20000.0f : freq);
    float nx = std::log10(f / 20.0f) / 3.0f;
    return nx < 0.0f ? 0.0f : (nx > 1.0f ? 1.0f : nx);
}

inline float norm_x_to_freq(float norm_x) {
    float nx = norm_x < 0.0f ? 0.0f : (norm_x > 1.0f ? 1.0f : norm_x);
    return 20.0f * std::pow(10.0f, nx * 3.0f);
}

inline float gate_transfer_db(float in_db, float threshold_db, bool enabled) {
    if (!enabled) return in_db;
    if (in_db >= threshold_db) return in_db;
    float v = threshold_db + (in_db - threshold_db) * 8.0f;
    return v < -80.0f ? -80.0f : v;
}

inline float comp_transfer_db(float in_db, float threshold_db, float ratio, float makeup_gain_db, bool enabled) {
    if (!enabled) return in_db;
    float r = ratio < 1.0f ? 1.0f : ratio;
    float compressed = (in_db <= threshold_db) ? in_db : (threshold_db + (in_db - threshold_db) / r);
    float res = compressed + makeup_gain_db;
    return res < -80.0f ? -80.0f : (res > 0.0f ? 0.0f : res);
}

} // namespace axios24
