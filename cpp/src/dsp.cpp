#include "dsp.hpp"
#include <algorithm>

namespace axios24 {

static constexpr uint8_t HPF_FILTER_IDS[7][3] = {
    {8, 10, 12},
    {14, 16, 18},
    {20, 22, 24},
    {46, 48, 50},
    {52, 54, 56},
    {58, 60, 62},
    {26, 28, 30}
};

static constexpr uint8_t LPF_FILTER_IDS[7][3] = {
    {9, 11, 13},
    {15, 17, 19},
    {21, 23, 25},
    {47, 49, 51},
    {53, 55, 57},
    {59, 61, 63},
    {27, 29, 31}
};

const char* filter_family_label(FilterFamily f) {
    switch (f) {
        case FilterFamily::Butterworth: return "Butterworth";
        case FilterFamily::Bessel: return "Bessel";
        case FilterFamily::LinkwitzRiley: return "Linkwitz-Riley";
    }
    return "Butterworth";
}

const char* filter_family_short(FilterFamily f) {
    switch (f) {
        case FilterFamily::Butterworth: return "BW";
        case FilterFamily::Bessel: return "BS";
        case FilterFamily::LinkwitzRiley: return "LR";
    }
    return "BW";
}

const char* filter_slope_label(FilterSlope s) {
    switch (s) {
        case FilterSlope::Slope12dB: return "12dB";
        case FilterSlope::Slope18dB: return "18dB";
        case FilterSlope::Slope24dB: return "24dB";
        case FilterSlope::Slope30dB: return "30dB";
        case FilterSlope::Slope36dB: return "36dB";
        case FilterSlope::Slope42dB: return "42dB";
        case FilterSlope::Slope48dB: return "48dB";
    }
    return "24dB";
}

std::pair<FilterFamily, FilterSlope> decode_hpf_lpf_id(uint16_t raw_id, bool is_lpf) {
    const auto& table = is_lpf ? LPF_FILTER_IDS : HPF_FILTER_IDS;
    uint8_t id = static_cast<uint8_t>(raw_id & 0xFF);
    for (int s = 0; s < 7; ++s) {
        for (int f = 0; f < 3; ++f) {
            if (table[s][f] == id) {
                return {static_cast<FilterFamily>(f), static_cast<FilterSlope>(s)};
            }
        }
    }
    return {FilterFamily::Butterworth, FilterSlope::Slope24dB};
}

uint16_t encode_hpf_lpf_id(FilterFamily family, FilterSlope slope, bool is_lpf) {
    const auto& table = is_lpf ? LPF_FILTER_IDS : HPF_FILTER_IDS;
    int s = std::clamp(static_cast<int>(slope), 0, 6);
    int f = std::clamp(static_cast<int>(family), 0, 2);
    return table[s][f];
}

PeqBandMode peq_mode_from_reg(uint16_t val) {
    switch (val & 0xFF) {
        case 6:
        case 1: return PeqBandMode::LowShelf;
        case 5:
        case 2: return PeqBandMode::HighShelf;
        default: return PeqBandMode::Peaking;
    }
}

uint16_t peq_mode_to_reg(PeqBandMode m) {
    switch (m) {
        case PeqBandMode::Peaking: return 7;
        case PeqBandMode::LowShelf: return 6;
        case PeqBandMode::HighShelf: return 5;
    }
    return 7;
}

const char* peq_mode_label(PeqBandMode m) {
    switch (m) {
        case PeqBandMode::Peaking: return "PEQ";
        case PeqBandMode::LowShelf: return "L-SHELF";
        case PeqBandMode::HighShelf: return "H-SHELF";
    }
    return "PEQ";
}

double BiquadCoeffs::eval_db(double freq) const {
    double w = 2.0 * DSP_PI * freq / DSP_SAMPLE_RATE;
    double sin_w = std::sin(w);
    double cos_w = std::cos(w);
    double cos_2w = cos_w * cos_w - sin_w * sin_w;
    double sin_2w = 2.0 * sin_w * cos_w;

    double num_re = b0 * cos_2w + b1 * cos_w + b2;
    double num_im = b0 * sin_2w + b1 * sin_w;
    double den_re = cos_2w + a1 * cos_w + a2;
    double den_im = sin_2w + a1 * sin_w;

    double den_mag_sq = den_re * den_re + den_im * den_im;
    if (den_mag_sq <= 1e-30) return 0.0;
    double re = (den_re * num_re + den_im * num_im) / den_mag_sq;
    double im = (den_re * num_im - den_im * num_re) / den_mag_sq;
    double mag = std::max(std::sqrt(re * re + im * im), 1e-9);
    return 20.0 * std::log10(mag);
}

BiquadCoeffs peq_band_biquad(PeqBandMode mode, float freq, float gain_db, float q) {
    double f = std::clamp(static_cast<double>(freq), 19.6, 20600.0);
    double g = std::clamp(static_cast<double>(gain_db), -15.0, 15.0);
    double q_val = std::clamp(static_cast<double>(q), 0.4, 30.0);

    double w0 = 2.0 * DSP_PI * f / DSP_SAMPLE_RATE;
    double sin_w0 = std::sin(w0);
    double cos_w0 = std::cos(w0);

    if (mode == PeqBandMode::Peaking) {
        double a = std::pow(10.0, g / 40.0);
        double alpha = sin_w0 / (2.0 * q_val);
        double a0 = 1.0 + alpha / a;
        return {
            (1.0 + alpha * a) / a0,
            (-2.0 * cos_w0) / a0,
            (1.0 - alpha * a) / a0,
            (-2.0 * cos_w0) / a0,
            (1.0 - alpha / a) / a0
        };
    } else if (mode == PeqBandMode::LowShelf) {
        double a = std::pow(10.0, g / 40.0);
        double sqrt_a = std::sqrt(a);
        double alpha = sin_w0 * 0.7071067811865475;
        double two_sa = 2.0 * sqrt_a * alpha;
        double a0 = (a + 1.0) + (a - 1.0) * cos_w0 + two_sa;
        return {
            (a * ((a + 1.0) - (a - 1.0) * cos_w0 + two_sa)) / a0,
            (2.0 * a * ((a - 1.0) - (a + 1.0) * cos_w0)) / a0,
            (a * ((a + 1.0) - (a - 1.0) * cos_w0 - two_sa)) / a0,
            (-2.0 * ((a - 1.0) + (a + 1.0) * cos_w0)) / a0,
            ((a + 1.0) + (a - 1.0) * cos_w0 - two_sa) / a0
        };
    } else {
        double a = std::pow(10.0, g / 40.0);
        double sqrt_a = std::sqrt(a);
        double alpha = sin_w0 * 0.7071067811865475;
        double two_sa = 2.0 * sqrt_a * alpha;
        double a0 = (a + 1.0) - (a - 1.0) * cos_w0 + two_sa;
        return {
            (a * ((a + 1.0) + (a - 1.0) * cos_w0 + two_sa)) / a0,
            (-2.0 * a * ((a - 1.0) + (a + 1.0) * cos_w0)) / a0,
            (a * ((a + 1.0) + (a - 1.0) * cos_w0 - two_sa)) / a0,
            (2.0 * ((a - 1.0) - (a + 1.0) * cos_w0)) / a0,
            ((a + 1.0) - (a - 1.0) * cos_w0 - two_sa) / a0
        };
    }
}

static BiquadCoeffs second_order_hpf_lpf(double freq, double q, bool is_lpf) {
    double w0 = 2.0 * DSP_PI * freq / DSP_SAMPLE_RATE;
    double sin_w0 = std::sin(w0);
    double cos_w0 = std::cos(w0);
    double alpha = (sin_w0 * 0.5) / q;
    double a0 = 1.0 + alpha;
    double a1 = (-2.0 * cos_w0) / a0;
    double a2 = (1.0 - alpha) / a0;
    if (is_lpf) {
        double b1 = (1.0 - cos_w0) / a0;
        double b0 = b1 * 0.5;
        return {b0, b1, b0, a1, a2};
    } else {
        double b0 = ((1.0 + cos_w0) * 0.5) / a0;
        double b1 = -(1.0 + cos_w0) / a0;
        return {b0, b1, b0, a1, a2};
    }
}

static BiquadCoeffs first_order_hpf_lpf(double freq, bool is_lpf) {
    double w0 = 2.0 * DSP_PI * freq / DSP_SAMPLE_RATE;
    double sin_w0 = std::sin(w0);
    double cos_w0 = std::cos(w0);
    double k = cos_w0 / (sin_w0 + 1.0);
    double a1 = -k;
    if (is_lpf) {
        double b0 = (1.0 - k) * 0.5;
        return {b0, b0, 0.0, a1, 0.0};
    } else {
        double b0 = (1.0 + k) * 0.5;
        return {b0, -b0, 0.0, a1, 0.0};
    }
}

std::vector<BiquadCoeffs> hpf_lpf_stages(float freq, FilterFamily family, FilterSlope slope, bool is_lpf) {
    std::vector<BiquadCoeffs> st;
    if (!is_lpf && freq <= 19.65f) return st;
    if (is_lpf && freq >= 20000.0f) return st;
    double f = std::clamp(static_cast<double>(freq), 19.6, 20600.0);
    st.reserve(4);

    auto add2 = [&](double q) { st.push_back(second_order_hpf_lpf(f, q, is_lpf)); };
    auto add1 = [&]() { st.push_back(first_order_hpf_lpf(f, is_lpf)); };

    switch (slope) {
        case FilterSlope::Slope12dB:
            if (family == FilterFamily::Butterworth) add2(0.70710678);
            else if (family == FilterFamily::Bessel) add2(0.57735027);
            else add2(0.5);
            break;
        case FilterSlope::Slope18dB:
            add1();
            if (family == FilterFamily::Butterworth) add2(1.0);
            else if (family == FilterFamily::Bessel) add2(0.6910466);
            else add2(0.70710678);
            break;
        case FilterSlope::Slope24dB:
            if (family == FilterFamily::Butterworth) { add2(0.5411961); add2(1.3065630); }
            else if (family == FilterFamily::Bessel) { add2(0.5219346); add2(0.8055383); }
            else { add2(0.70710678); add2(0.70710678); }
            break;
        case FilterSlope::Slope30dB:
            add1();
            if (family == FilterFamily::Butterworth) { add2(0.6180340); add2(1.6180340); }
            else if (family == FilterFamily::Bessel) { add2(0.5635356); add2(0.9164774); }
            else { add2(0.5411961); add2(1.3065630); }
            break;
        case FilterSlope::Slope36dB:
            if (family == FilterFamily::Butterworth) { add2(0.5176381); add2(0.70710678); add2(1.9318517); }
            else if (family == FilterFamily::Bessel) { add2(0.5103178); add2(0.6111945); add2(1.0233140); }
            else { add2(0.5); add2(1.0); add2(1.0); }
            break;
        case FilterSlope::Slope42dB:
            add1();
            if (family == FilterFamily::Butterworth) { add2(2.2469796); add2(0.8019377); add2(0.5549581); }
            else if (family == FilterFamily::Bessel) { add2(0.5773505); add2(0.5773505); add2(0.5773505); }
            else { add2(1.0); add2(1.3065645); add2(0.5411964); }
            break;
        case FilterSlope::Slope48dB:
            if (family == FilterFamily::Butterworth) { add2(0.5097956); add2(0.6013449); add2(0.8999762); add2(2.5629154); }
            else if (family == FilterFamily::Bessel) { add2(0.5059911); add2(0.5596092); add2(0.7108521); add2(1.2256694); }
            else { add2(0.5411961); add2(1.3065630); add2(0.5411961); add2(1.3065630); }
            break;
    }
    return st;
}

float eval_stages_db(const std::vector<BiquadCoeffs>& stages, double freq) {
    double sum = 0.0;
    for (const auto& s : stages) {
        sum += s.eval_db(freq);
    }
    return static_cast<float>(sum);
}

} // namespace axios24
