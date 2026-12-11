#include "multitrack.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace axios24 {

namespace {

constexpr float HALF_PI_F = 1.57079632679489661923f;

std::wstring utf8_to_wide_mt(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), needed);
    return out;
}

bool read_file_bytes_utf8(const std::string& path, std::vector<uint8_t>& out) {
    std::wstring wpath = utf8_to_wide_mt(path);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    size_t offset = 0;
    while (offset < out.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(out.size() - offset, 1 << 24));
        DWORD read_bytes = 0;
        if (!ReadFile(h, out.data() + offset, chunk, &read_bytes, nullptr) || read_bytes == 0) {
            break;
        }
        offset += read_bytes;
    }
    out.resize(offset);
    CloseHandle(h);
    return !out.empty();
}

struct BiquadState {
    double z1 = 0.0;
    double z2 = 0.0;

    inline double process(double x, const BiquadCoeffs& c) {
        double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

uint64_t eq_key(const ChannelDspParams& p) {
    uint64_t h = p.eq_enabled ? 1ull : 0ull;
    h = h * 131ull + (p.hpf_enabled ? 2ull : 0ull);
    h = h * 131ull + static_cast<uint64_t>(p.hpf_freq * 10.0f);
    h = h * 131ull + static_cast<uint64_t>(p.hpf_family);
    h = h * 131ull + static_cast<uint64_t>(p.hpf_slope);
    h = h * 131ull + (p.lpf_enabled ? 3ull : 0ull);
    h = h * 131ull + static_cast<uint64_t>(p.lpf_freq * 10.0f);
    h = h * 131ull + static_cast<uint64_t>(p.lpf_family);
    h = h * 131ull + static_cast<uint64_t>(p.lpf_slope);
    size_t n = std::min<size_t>(p.peq_count, 7);
    for (size_t i = 0; i < n; ++i) {
        const auto& b = p.peq[i];
        h = h * 131ull + static_cast<uint64_t>(b.mode);
        h = h * 131ull + static_cast<uint64_t>(b.freq * 10.0f);
        h = h * 131ull + static_cast<uint64_t>((b.gain_db + 20.0f) * 100.0f);
        h = h * 131ull + static_cast<uint64_t>(b.q * 100.0f);
    }
    return h;
}

struct ChannelRuntime {
    std::vector<BiquadCoeffs> stages;
    std::vector<BiquadState> states;
    float gate_env = 1.0f;
    float comp_env = 0.0f;
    uint64_t last_eq_key = UINT64_MAX;

    void sync_filters(const ChannelDspParams& p) {
        uint64_t key = eq_key(p);
        if (key == last_eq_key) return;
        last_eq_key = key;
        stages.clear();
        if (p.eq_enabled) {
            if (p.hpf_enabled && p.hpf_freq > 20.5f) {
                auto hs = hpf_lpf_stages(p.hpf_freq, p.hpf_family, p.hpf_slope, false);
                stages.insert(stages.end(), hs.begin(), hs.end());
            }
            if (p.lpf_enabled && p.lpf_freq < 19900.0f) {
                auto ls = hpf_lpf_stages(p.lpf_freq, p.lpf_family, p.lpf_slope, true);
                stages.insert(stages.end(), ls.begin(), ls.end());
            }
            size_t n = std::min<size_t>(p.peq_count, 7);
            for (size_t i = 0; i < n; ++i) {
                const auto& b = p.peq[i];
                if (std::fabs(b.gain_db) > 0.05f || b.mode != PeqBandMode::Peaking) {
                    stages.push_back(peq_band_biquad(b.mode, b.freq, b.gain_db, b.q));
                }
            }
        }
        states.resize(stages.size());
    }

    inline float process_sample(float x, const ChannelDspParams& p) {
        if (!p.is_output) {
            float g_db = std::clamp((p.gain_db - 20.0f) * 0.5f, -15.0f, 24.0f);
            x *= std::pow(10.0f, g_db / 20.0f);
        }
        if (p.phase_invert) {
            x = -x;
        }
        if (p.gate_enabled) {
            float env_in = std::fabs(x);
            float th_lin = std::pow(10.0f, p.gate_threshold_db / 20.0f);
            float target = (env_in >= th_lin) ? 1.0f : 0.02f;
            float coeff = (target > gate_env) ? 0.01f : 0.0005f;
            gate_env += (target - gate_env) * coeff;
            x *= gate_env;
        }
        if (!stages.empty()) {
            double xd = static_cast<double>(x);
            for (size_t i = 0; i < stages.size(); ++i) {
                xd = states[i].process(xd, stages[i]);
            }
            x = static_cast<float>(xd);
        }
        if (p.comp_enabled) {
            float abs_x = std::max(std::fabs(x), 1e-6f);
            comp_env = comp_env * 0.995f + abs_x * 0.005f;
            float level_db = 20.0f * std::log10(comp_env);
            float over = std::max(0.0f, level_db - p.comp_threshold_db);
            float gr_db = over * (1.0f - 1.0f / std::max(1.0f, p.comp_ratio));
            float comp_lin = std::pow(10.0f, (p.comp_gain_db - gr_db) / 20.0f);
            x *= comp_lin;
        }
        return x;
    }
};

struct MixerEngineState {
    std::vector<ChannelRuntime> runtimes;
    ChannelRuntime rt_main_l;
    ChannelRuntime rt_main_r;

    MixerEngineState() : runtimes(MT_MAX_CHANNELS) {}

    bool render_stereo_block(
        float* out_stereo,
        size_t num_frames,
        MultitrackEngine::SharedAudio& sh
    ) {
        std::vector<LoadedTrack> tr_guard;
        {
            std::lock_guard<std::mutex> lk(sh.tracks_mtx);
            tr_guard = sh.tracks;
        }
        ConsoleDspSnapshot snap;
        {
            std::lock_guard<std::mutex> lk(sh.snap_mtx);
            snap = sh.snapshot;
        }
        size_t tot = sh.total_samples.load(std::memory_order_relaxed);
        if (!sh.playing.load(std::memory_order_relaxed) || tr_guard.empty() || tot == 0) {
            std::fill(out_stereo, out_stereo + num_frames * 2, 0.0f);
            if (tr_guard.empty() || tot == 0) {
                sh.playing.store(false, std::memory_order_relaxed);
            }
            return false;
        }

        bool any_solo = false;
        for (const auto& c : snap.channels) if (c.solo) { any_solo = true; break; }
        if (!any_solo) {
            for (const auto& t : tr_guard) if (t.solo) { any_solo = true; break; }
        }

        for (size_t ch = 0; ch < MT_MAX_CHANNELS; ++ch) {
            runtimes[ch].sync_filters(snap.channels[ch]);
        }
        rt_main_l.sync_filters(snap.main_l);
        rt_main_r.sync_filters(snap.main_r);

        float main_l_lin = (snap.main_l_muted || snap.main_l_db <= -119.0f)
            ? 0.0f
            : std::pow(10.0f, snap.main_l_db / 20.0f);
        float main_r_lin = (snap.main_r_muted || snap.main_r_db <= -119.0f)
            ? 0.0f
            : std::pow(10.0f, snap.main_r_db / 20.0f);

        std::array<float, MT_MAX_CHANNELS> ch_peaks{};
        float peak_l = 0.0f;
        float peak_r = 0.0f;
        size_t pos = sh.cursor_samples.load(std::memory_order_relaxed);

        for (size_t f = 0; f < num_frames; ++f) {
            if (pos >= tot) {
                if (sh.looping.load(std::memory_order_relaxed)) {
                    pos = 0;
                } else {
                    sh.playing.store(false, std::memory_order_relaxed);
                    out_stereo[f * 2] = 0.0f;
                    out_stereo[f * 2 + 1] = 0.0f;
                    continue;
                }
            }

            float sum_l = 0.0f;
            float sum_r = 0.0f;
            for (const auto& tr : tr_guard) {
                size_t ch = std::min<size_t>(tr.channel_idx, MT_MAX_CHANNELS - 1);
                const auto& p = snap.channels[ch];
                float raw = (tr.samples && pos < tr.samples->size()) ? (*tr.samples)[pos] : 0.0f;
                float proc_s = runtimes[ch].process_sample(raw, p);

                bool muted = tr.muted || p.muted || (any_solo && !p.solo && !tr.solo);
                float fader_lin = (muted || p.fader_db <= -119.0f)
                    ? 0.0f
                    : std::pow(10.0f, p.fader_db / 20.0f);
                float post = proc_s * fader_lin;
                float pk = muted ? (std::fabs(proc_s) * 0.25f) : std::fabs(post);
                if (pk > ch_peaks[ch]) ch_peaks[ch] = pk;

                if (p.to_main_lr && !muted) {
                    float pan_norm = (static_cast<float>(p.pan) / 100.0f + 1.0f) * 0.5f;
                    float pan_l = std::sin((1.0f - pan_norm) * HALF_PI_F);
                    float pan_r = std::sin(pan_norm * HALF_PI_F);
                    sum_l += post * pan_l;
                    sum_r += post * pan_r;
                }
            }

            float proc_l = rt_main_l.process_sample(sum_l, snap.main_l);
            float proc_r = rt_main_r.process_sample(sum_r, snap.main_r);
            float out_l = std::tanh(proc_l * main_l_lin);
            float out_r = std::tanh(proc_r * main_r_lin);
            peak_l = std::max(peak_l, std::fabs(out_l));
            peak_r = std::max(peak_r, std::fabs(out_r));
            out_stereo[f * 2] = out_l;
            out_stereo[f * 2 + 1] = out_r;
            ++pos;
        }

        sh.cursor_samples.store(pos, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(sh.meters_mtx);
            for (size_t ch = 0; ch < MT_MAX_CHANNELS; ++ch) {
                sh.channel_meters_db[ch] = (ch_peaks[ch] > 1e-5f)
                    ? std::clamp(20.0f * std::log10(ch_peaks[ch]), -90.0f, 3.0f)
                    : -90.0f;
            }
            sh.channel_meters_db[MT_MAX_CHANNELS] = (peak_l > 1e-5f)
                ? std::clamp(20.0f * std::log10(peak_l), -90.0f, 3.0f)
                : -90.0f;
            sh.channel_meters_db[MT_MAX_CHANNELS + 1] = (peak_r > 1e-5f)
                ? std::clamp(20.0f * std::log10(peak_r), -90.0f, 3.0f)
                : -90.0f;
        }
        return true;
    }
};

} // namespace

std::string clean_track_name(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    std::string fname = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = fname.find_last_of('.');
    std::string stem = (dot == std::string::npos || dot == 0) ? fname : fname.substr(0, dot);

    size_t start = 0;
    while (start < stem.size()) {
        unsigned char c = static_cast<unsigned char>(stem[start]);
        if (std::isdigit(c) || c == '_' || c == '-' || c == ' ') ++start;
        else break;
    }
    std::string trimmed = stem.substr(start);
    for (char& c : trimmed) {
        if (c == '_' || c == '-') c = ' ';
    }
    std::string base = trimmed.empty() ? stem : trimmed;
    if (base.empty()) base = "Track";

    // Truncate cleanly at UTF-8 codepoint boundary up to 12 chars
    size_t count = 0;
    size_t idx = 0;
    while (idx < base.size() && count < 12) {
        unsigned char b = static_cast<unsigned char>(base[idx]);
        size_t len = (b < 0x80) ? 1 : ((b < 0xE0) ? 2 : ((b < 0xF0) ? 3 : 4));
        if (idx + len > base.size()) break;
        idx += len;
        ++count;
    }
    return base.substr(0, idx);
}

bool parse_wav_file(const std::string& path, std::vector<std::vector<float>>& out_channels, std::string& err_msg) {
    std::vector<uint8_t> data;
    if (!read_file_bytes_utf8(path, data)) {
        err_msg = "Erro ao ler arquivo WAV: " + path;
        return false;
    }
    if (data.size() < 44 || std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0) {
        err_msg = path + " não é um arquivo WAV RIFF válido.";
        return false;
    }

    size_t pos = 12;
    uint16_t audio_fmt = 1;
    uint16_t num_ch = 1;
    uint32_t sample_rate = 48000;
    uint16_t bits_per_sample = 16;
    const uint8_t* pcm_ptr = nullptr;
    size_t pcm_len = 0;

    while (pos + 8 <= data.size()) {
        const uint8_t* id = data.data() + pos;
        uint32_t size = static_cast<uint32_t>(
            data[pos + 4] |
            (static_cast<uint32_t>(data[pos + 5]) << 8) |
            (static_cast<uint32_t>(data[pos + 6]) << 16) |
            (static_cast<uint32_t>(data[pos + 7]) << 24)
        );
        size_t body_start = pos + 8;
        size_t body_end = std::min<size_t>(body_start + size, data.size());

        if (std::memcmp(id, "fmt ", 4) == 0 && body_end - body_start >= 16) {
            const uint8_t* b = data.data() + body_start;
            audio_fmt = static_cast<uint16_t>(b[0] | (static_cast<uint16_t>(b[1]) << 8));
            num_ch = std::max<uint16_t>(1, static_cast<uint16_t>(b[2] | (static_cast<uint16_t>(b[3]) << 8)));
            sample_rate = std::max<uint32_t>(8000, static_cast<uint32_t>(
                b[4] | (static_cast<uint32_t>(b[5]) << 8) | (static_cast<uint32_t>(b[6]) << 16) | (static_cast<uint32_t>(b[7]) << 24)
            ));
            bits_per_sample = static_cast<uint16_t>(b[14] | (static_cast<uint16_t>(b[15]) << 8));
            if (audio_fmt == 0xFFFE && body_end - body_start >= 26) {
                audio_fmt = static_cast<uint16_t>(b[24] | (static_cast<uint16_t>(b[25]) << 8));
            }
        } else if (std::memcmp(id, "data", 4) == 0) {
            pcm_ptr = data.data() + body_start;
            pcm_len = body_end - body_start;
            break;
        }
        pos = body_start + size + (size & 1u);
    }

    if (!pcm_ptr) {
        err_msg = "Chunk 'data' não encontrado no WAV.";
        return false;
    }

    size_t bytes_per_sample = std::max<size_t>(1, bits_per_sample / 8);
    size_t frame_stride = bytes_per_sample * num_ch;
    if (frame_stride == 0) {
        err_msg = "Formato WAV inválido.";
        return false;
    }

    size_t num_frames = pcm_len / frame_stride;
    out_channels.assign(num_ch, std::vector<float>());
    for (auto& ch : out_channels) ch.reserve(num_frames);

    for (size_t f = 0; f < num_frames; ++f) {
        size_t f_off = f * frame_stride;
        for (size_t c = 0; c < num_ch; ++c) {
            size_t s_off = f_off + c * bytes_per_sample;
            float sample = 0.0f;
            if (audio_fmt == 1 && bits_per_sample == 16) {
                int16_t v = static_cast<int16_t>(pcm_ptr[s_off] | (static_cast<uint16_t>(pcm_ptr[s_off + 1]) << 8));
                sample = static_cast<float>(v) / 32768.0f;
            } else if (audio_fmt == 1 && bits_per_sample == 24) {
                int32_t b0 = pcm_ptr[s_off];
                int32_t b1 = static_cast<int32_t>(pcm_ptr[s_off + 1]) << 8;
                int32_t b2 = static_cast<int32_t>(static_cast<int8_t>(pcm_ptr[s_off + 2])) << 16;
                sample = static_cast<float>(b0 | b1 | b2) / 8388608.0f;
            } else if (audio_fmt == 1 && bits_per_sample == 32) {
                int32_t v = 0;
                std::memcpy(&v, pcm_ptr + s_off, 4);
                sample = static_cast<float>(v) / 2147483648.0f;
            } else if (audio_fmt == 3 && bits_per_sample == 32) {
                float v = 0.0f;
                std::memcpy(&v, pcm_ptr + s_off, 4);
                sample = std::clamp(v, -1.0f, 1.0f);
            } else {
                err_msg = "Formato WAV não suportado (fmt=" + std::to_string(audio_fmt) + ", " + std::to_string(bits_per_sample) + " bits).";
                return false;
            }
            out_channels[c].push_back(sample);
        }
    }

    if (sample_rate != MT_SAMPLE_RATE && num_frames > 1) {
        double ratio = static_cast<double>(sample_rate) / static_cast<double>(MT_SAMPLE_RATE);
        size_t out_len = std::max<size_t>(1, static_cast<size_t>(std::round(static_cast<double>(num_frames) / ratio)));
        for (auto& ch : out_channels) {
            std::vector<float> resampled(out_len);
            for (size_t i = 0; i < out_len; ++i) {
                double src_pos = static_cast<double>(i) * ratio;
                size_t idx = std::min<size_t>(static_cast<size_t>(std::floor(src_pos)), ch.size() - 1);
                size_t next = std::min<size_t>(idx + 1, ch.size() - 1);
                float frac = static_cast<float>(src_pos - static_cast<double>(idx));
                resampled[i] = ch[idx] * (1.0f - frac) + ch[next] * frac;
            }
            ch = std::move(resampled);
        }
    }

    return true;
}

MultitrackEngine::MultitrackEngine() {
    shared = std::make_shared<SharedAudio>();
}

MultitrackEngine::~MultitrackEngine() {
    if (shared) {
        shared->playing.store(false);
        shared->stop_thread.store(true);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool MultitrackEngine::load_wav_paths(const std::vector<std::string>& paths, size_t& out_count, std::string& err_msg) {
    shared->playing.store(false, std::memory_order_relaxed);
    shared->cursor_samples.store(0, std::memory_order_relaxed);

    std::vector<LoadedTrack> loaded;
    size_t max_len = 0;

    for (const auto& path : paths) {
        std::vector<std::vector<float>> ch_vecs;
        if (!parse_wav_file(path, ch_vecs, err_msg)) {
            return false;
        }
        std::string base_name = clean_track_name(path);
        if (ch_vecs.size() > 2 && paths.size() == 1) {
            for (size_t sub_i = 0; sub_i < ch_vecs.size(); ++sub_i) {
                if (loaded.size() >= MT_MAX_CHANNELS) break;
                max_len = std::max(max_len, ch_vecs[sub_i].size());
                std::string short_base = base_name.substr(0, std::min<size_t>(base_name.size(), 8));
                LoadedTrack lt;
                lt.name = short_base + " " + std::to_string(sub_i + 1);
                lt.channel_idx = loaded.size();
                lt.samples = std::make_shared<std::vector<float>>(std::move(ch_vecs[sub_i]));
                loaded.push_back(std::move(lt));
            }
        } else if (!ch_vecs.empty() && loaded.size() < MT_MAX_CHANNELS) {
            std::vector<float> mono;
            if (ch_vecs.size() == 1) {
                mono = std::move(ch_vecs[0]);
            } else {
                size_t len = ch_vecs[0].size();
                mono.resize(len);
                for (size_t i = 0; i < len; ++i) {
                    mono[i] = 0.5f * (ch_vecs[0][i] + ch_vecs[1][i]);
                }
            }
            max_len = std::max(max_len, mono.size());
            LoadedTrack lt;
            lt.name = base_name;
            lt.channel_idx = loaded.size();
            lt.samples = std::make_shared<std::vector<float>>(std::move(mono));
            loaded.push_back(std::move(lt));
        }
    }

    out_count = loaded.size();
    if (out_count == 0) {
        err_msg = "Nenhuma faixa WAV encontrada.";
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(shared->tracks_mtx);
        shared->tracks = std::move(loaded);
    }
    shared->total_samples.store(max_len, std::memory_order_relaxed);
    char buf[128];
    std::snprintf(
        buf,
        sizeof(buf),
        "%zu faixas carregadas (%.1fs @ 48kHz)",
        out_count,
        static_cast<float>(max_len) / static_cast<float>(MT_SAMPLE_RATE)
    );
    status = buf;
    ensure_audio_thread();
    return true;
}

void MultitrackEngine::play() {
    if (shared->total_samples.load(std::memory_order_relaxed) > 0) {
        ensure_audio_thread();
        shared->playing.store(true, std::memory_order_relaxed);
    }
}

void MultitrackEngine::pause() {
    shared->playing.store(false, std::memory_order_relaxed);
}

void MultitrackEngine::stop() {
    shared->playing.store(false, std::memory_order_relaxed);
    shared->cursor_samples.store(0, std::memory_order_relaxed);
}

void MultitrackEngine::clear() {
    stop();
    {
        std::lock_guard<std::mutex> lk(shared->tracks_mtx);
        shared->tracks.clear();
    }
    shared->total_samples.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(shared->meters_mtx);
        shared->channel_meters_db.fill(-90.0f);
    }
    status = "Nenhum multitrack carregado";
}

void MultitrackEngine::ensure_audio_thread() {
    if (thread_started_) return;
    thread_started_ = true;
    auto sh = shared;
    worker_ = std::thread([sh]() {
        constexpr size_t FRAMES = 1024;
        constexpr size_t NUM_BUFS = 4;

        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 2;
        fmt.nSamplesPerSec = static_cast<DWORD>(MT_SAMPLE_RATE);
        fmt.nAvgBytesPerSec = static_cast<DWORD>(MT_SAMPLE_RATE * 4);
        fmt.nBlockAlign = 4;
        fmt.wBitsPerSample = 16;
        fmt.cbSize = 0;

        HWAVEOUT hwo = nullptr;
        if (waveOutOpen(&hwo, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR || !hwo) {
            return;
        }

        std::array<std::vector<int16_t>, NUM_BUFS> bufs;
        std::array<WAVEHDR, NUM_BUFS> hdrs{};
        for (size_t b = 0; b < NUM_BUFS; ++b) {
            bufs[b].assign(FRAMES * 2, 0);
            hdrs[b].lpData = reinterpret_cast<LPSTR>(bufs[b].data());
            hdrs[b].dwBufferLength = static_cast<DWORD>(FRAMES * 4);
            waveOutPrepareHeader(hwo, &hdrs[b], sizeof(WAVEHDR));
            hdrs[b].dwFlags |= WHDR_DONE;
        }

        MixerEngineState eng;
        std::vector<float> f32_buf(FRAMES * 2, 0.0f);
        size_t buf_idx = 0;

        while (!sh->stop_thread.load(std::memory_order_relaxed)) {
            if (!sh->playing.load(std::memory_order_relaxed)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            if ((hdrs[buf_idx].dwFlags & WHDR_DONE) == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }

            if (!eng.render_stereo_block(f32_buf.data(), FRAMES, *sh)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }

            auto& out = bufs[buf_idx];
            for (size_t i = 0; i < FRAMES * 2; ++i) {
                float clamped = std::clamp(f32_buf[i] * 32767.0f, -32767.0f, 32767.0f);
                out[i] = static_cast<int16_t>(clamped);
            }

            hdrs[buf_idx].dwFlags &= ~WHDR_DONE;
            waveOutWrite(hwo, &hdrs[buf_idx], sizeof(WAVEHDR));
            buf_idx = (buf_idx + 1) % NUM_BUFS;
        }

        waveOutReset(hwo);
        for (size_t b = 0; b < NUM_BUFS; ++b) {
            waveOutUnprepareHeader(hwo, &hdrs[b], sizeof(WAVEHDR));
        }
        waveOutClose(hwo);
    });
}

} // namespace axios24
