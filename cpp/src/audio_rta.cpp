#include "audio_rta.hpp"
#include "dsp.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace axios24 {

namespace {
constexpr float PI_F = 3.14159265358979323846f;

std::string wide_to_utf8_rta(const wchar_t* wstr) {
    if (!wstr || !wstr[0]) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}
} // namespace

void fft_in_place(std::vector<float>& re, std::vector<float>& im) {
    size_t n = re.size();
    if (n == 0 || n != im.size() || (n & (n - 1)) != 0) return;

    size_t j = 0;
    for (size_t i = 1; i < n; ++i) {
        size_t bit = n >> 1;
        while ((j & bit) != 0) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }

    for (size_t len = 2; len <= n; len <<= 1) {
        size_t half = len >> 1;
        float ang = -2.0f * PI_F / static_cast<float>(len);
        float wlen_re = std::cos(ang);
        float wlen_im = std::sin(ang);

        for (size_t i = 0; i < n; i += len) {
            float w_re = 1.0f;
            float w_im = 0.0f;
            for (size_t k = 0; k < half; ++k) {
                float u_re = re[i + k];
                float u_im = im[i + k];
                float v_re = re[i + k + half] * w_re - im[i + k + half] * w_im;
                float v_im = re[i + k + half] * w_im + im[i + k + half] * w_re;

                re[i + k] = u_re + v_re;
                im[i + k] = u_im + v_im;
                re[i + k + half] = u_re - v_re;
                im[i + k + half] = u_im - v_im;

                float next_w_re = w_re * wlen_re - w_im * wlen_im;
                w_im = w_re * wlen_im + w_im * wlen_re;
                w_re = next_w_re;
            }
        }
    }
}

RtaSnapshot compute_rta_from_pcm(const float* samples, size_t count, uint32_t sample_rate) {
    const size_t n = FFT_SIZE;
    std::vector<float> re(n, 0.0f);
    std::vector<float> im(n, 0.0f);

    float sum_sq = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float s = (samples && i < count) ? samples[i] : 0.0f;
        sum_sq += s * s;
        float w = 0.5f * (1.0f - std::cos(2.0f * PI_F * static_cast<float>(i) / static_cast<float>(n - 1)));
        re[i] = s * w;
    }

    float rms = std::sqrt(sum_sq / static_cast<float>(n));
    float input_rms_db = (rms > 1e-6f)
        ? std::clamp(20.0f * std::log10(rms), -90.0f, 6.0f)
        : -90.0f;

    fft_in_place(re, im);

    size_t half = n / 2;
    float bin_hz = static_cast<float>(sample_rate) / static_cast<float>(n);
    float norm_factor = 2.0f / static_cast<float>(half);

    size_t min_peak_bin = std::max<size_t>(2, static_cast<size_t>(std::round(60.0f / bin_hz)));
    size_t max_peak_bin = std::min<size_t>(half - 2, static_cast<size_t>(std::round(16000.0f / bin_hz)));
    size_t best_k = min_peak_bin;
    float best_mag = 0.0f;

    std::vector<float> mags(half, 0.0f);
    for (size_t k = 1; k < half; ++k) {
        float m = std::sqrt(re[k] * re[k] + im[k] * im[k]) * norm_factor;
        mags[k] = m;
        if (k >= min_peak_bin && k <= max_peak_bin && m > best_mag) {
            best_mag = m;
            best_k = k;
        }
    }

    float m_left = std::log(std::max(mags[best_k - 1], 1e-9f));
    float m_center = std::log(std::max(mags[best_k], 1e-9f));
    float m_right = std::log(std::max(mags[best_k + 1], 1e-9f));
    float denom = 2.0f * (2.0f * m_center - m_left - m_right);
    float delta = (std::fabs(denom) > 1e-6f)
        ? std::clamp((m_right - m_left) / denom, -0.5f, 0.5f)
        : 0.0f;

    RtaSnapshot snap;
    snap.peak_freq_hz = std::clamp((static_cast<float>(best_k) + delta) * bin_hz, 20.0f, 20000.0f);
    snap.peak_db = (best_mag > 1e-6f)
        ? std::clamp(20.0f * std::log10(best_mag), -85.0f, 6.0f)
        : -85.0f;
    snap.input_rms_db = input_rms_db;

    for (size_t b = 0; b < 64; ++b) {
        float nx0 = std::max(0.0f, static_cast<float>(b) - 0.5f) / 63.0f;
        float nx1 = std::min(63.0f, static_cast<float>(b) + 0.5f) / 63.0f;
        float f0 = norm_x_to_freq(nx0);
        float f1 = norm_x_to_freq(nx1);

        size_t k0 = std::clamp<size_t>(static_cast<size_t>(std::floor(f0 / bin_hz)), 1, half - 1);
        size_t k1 = std::clamp<size_t>(static_cast<size_t>(std::ceil(f1 / bin_hz)), k0, half - 1);

        float band_peak = 0.0f;
        for (size_t k = k0; k <= k1; ++k) {
            if (mags[k] > band_peak) band_peak = mags[k];
        }
        snap.bins_db[b] = (band_peak > 1e-6f)
            ? std::clamp(20.0f * std::log10(band_peak), -85.0f, 6.0f)
            : -85.0f;
    }

    return snap;
}

std::vector<std::pair<uint32_t, std::string>> list_audio_input_devices() {
    std::vector<std::pair<uint32_t, std::string>> list;
    UINT count = waveInGetNumDevs();
    for (UINT id = 0; id < count; ++id) {
        WAVEINCAPSW caps{};
        if (waveInGetDevCapsW(id, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            list.emplace_back(static_cast<uint32_t>(id), wide_to_utf8_rta(caps.szPname));
        }
    }
    return list;
}

LiveAudioRtaEngine::LiveAudioRtaEngine() {
    available_devices = list_audio_input_devices();
    selected_device_id = available_devices.empty() ? 0 : available_devices.front().first;
    shared_ = std::make_shared<SharedCapture>();
}

LiveAudioRtaEngine::~LiveAudioRtaEngine() {
    stop();
}

void LiveAudioRtaEngine::refresh_devices() {
    available_devices = list_audio_input_devices();
    bool found = false;
    for (const auto& d : available_devices) {
        if (d.first == selected_device_id) {
            found = true;
            break;
        }
    }
    if (!found) {
        selected_device_id = available_devices.empty() ? 0 : available_devices.front().first;
    }
}

void LiveAudioRtaEngine::start(uint32_t device_id) {
    stop();
    selected_device_id = device_id;
    shared_ = std::make_shared<SharedCapture>();
    auto sh = shared_;
    active = true;

    worker_ = std::thread([device_id, sh]() {
        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 1;
        wfx.nSamplesPerSec = RTA_SAMPLE_RATE;
        wfx.nAvgBytesPerSec = RTA_SAMPLE_RATE * 2;
        wfx.nBlockAlign = 2;
        wfx.wBitsPerSample = 16;
        wfx.cbSize = 0;

        HWAVEIN hwi = nullptr;
        if (waveInOpen(&hwi, device_id, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR || !hwi) {
            return;
        }

        constexpr size_t NUM_BUFS = 3;
        std::array<std::vector<int16_t>, NUM_BUFS> pcm_buffers;
        std::array<WAVEHDR, NUM_BUFS> headers{};

        for (size_t b = 0; b < NUM_BUFS; ++b) {
            pcm_buffers[b].assign(FFT_SIZE, 0);
            headers[b].lpData = reinterpret_cast<LPSTR>(pcm_buffers[b].data());
            headers[b].dwBufferLength = static_cast<DWORD>(FFT_SIZE * sizeof(int16_t));
            waveInPrepareHeader(hwi, &headers[b], sizeof(WAVEHDR));
            waveInAddBuffer(hwi, &headers[b], sizeof(WAVEHDR));
        }

        waveInStart(hwi);
        std::vector<float> float_buf(FFT_SIZE, 0.0f);

        while (!sh->stop.load()) {
            for (size_t b = 0; b < NUM_BUFS; ++b) {
                if ((headers[b].dwFlags & WHDR_DONE) != 0) {
                    size_t recorded_samples = std::min<size_t>(headers[b].dwBytesRecorded / 2, FFT_SIZE);
                    if (recorded_samples >= 512) {
                        for (size_t i = 0; i < recorded_samples; ++i) {
                            float_buf[i] = static_cast<float>(pcm_buffers[b][i]) / 32768.0f;
                        }
                        for (size_t i = recorded_samples; i < FFT_SIZE; ++i) {
                            float_buf[i] = 0.0f;
                        }
                        RtaSnapshot snap = compute_rta_from_pcm(float_buf, RTA_SAMPLE_RATE);
                        std::lock_guard<std::mutex> lk(sh->snap_mtx);
                        sh->snap = snap;
                    }
                    headers[b].dwBytesRecorded = 0;
                    headers[b].dwFlags &= ~WHDR_DONE;
                    waveInAddBuffer(hwi, &headers[b], sizeof(WAVEHDR));
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }

        waveInReset(hwi);
        for (size_t b = 0; b < NUM_BUFS; ++b) {
            waveInUnprepareHeader(hwi, &headers[b], sizeof(WAVEHDR));
        }
        waveInClose(hwi);
    });
}

void LiveAudioRtaEngine::stop() {
    if (shared_) {
        shared_->stop.store(true);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    active = false;
}

RtaSnapshot LiveAudioRtaEngine::latest_snapshot() const {
    if (!shared_) return RtaSnapshot{};
    std::lock_guard<std::mutex> lk(shared_->snap_mtx);
    return shared_->snap;
}

} // namespace axios24
