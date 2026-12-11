#include "ui_app.hpp"
#include "audio_rta.hpp"
#include "default_scene.hpp"
#include "dsp.hpp"
#include "file_dialogs.hpp"
#include "model.hpp"
#include "multitrack.hpp"
#include "protocol.hpp"
#include "updater.hpp"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace axios24 {

namespace {

int g_failed = 0;
int g_passed = 0;

void check_cond(bool cond, const char* expr, int line) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "[FAIL] tests.cpp:%d: %s\n", line, expr);
    }
}

#define AX_CHECK(expr) check_cond((expr), #expr, __LINE__)

void test_default_startup_has_demo_off() {
    Axios24State st(false);
    AX_CHECK(!st.demo_running);
}

void test_scene_block_roundtrip_and_crc() {
    auto block = encode_scene_block(DEFAULT_REGS);
    AX_CHECK(block.size() == SCENE_BLOCK_SIZE);
    uint16_t crc = crc16_axios(block.data(), 0x2FFE);
    uint16_t stored_crc = static_cast<uint16_t>(block[0x2FFE] | (static_cast<uint16_t>(block[0x2FFF]) << 8));
    AX_CHECK(crc == stored_crc);

    auto decoded = decode_scene_block(block.data(), block.size());
    AX_CHECK(decoded.has_value());
    if (decoded) {
        AX_CHECK((*decoded)[0x4B] == DEFAULT_REGS[0x4B]);
    }
}

void test_import_igreja_scn_and_official_roundtrip() {
    std::vector<unsigned char> bytes;
    if (read_binary_file_utf8("igreja.scn", bytes) && !bytes.empty()) {
        auto scn = decode_official_scn(bytes);
        AX_CHECK(scn.has_value());
        if (scn) {
            AX_CHECK(scn->name == "Padrao");
            AX_CHECK(scn->text.size() == 60);
            AX_CHECK(scn->text[0] == "Vermelho");
            AX_CHECK(scn->text[4] == "BUMBO");
            AX_CHECK(scn->text[38] == "Microfones");

            std::array<std::string, 60> ch_names;
            for (size_t i = 0; i < 60; ++i) {
                ch_names[i] = (i < scn->text.size()) ? scn->text[i] : "";
            }
            auto reencoded_legacy = encode_official_scn(1, scn->name, ch_names, scn->regs, FirmwareLayout::Legacy);
            auto scn2 = decode_official_scn(reencoded_legacy);
            AX_CHECK(scn2.has_value());
            if (scn2) {
                AX_CHECK(scn2->name == "Padrao");
                AX_CHECK(scn2->regs == scn->regs);
                AX_CHECK(scn2->text[0] == "Vermelho");
            }

            auto reencoded_ax24e = encode_official_scn(1, scn->name, ch_names, scn->regs, FirmwareLayout::Ax24e2511);
            auto scn3 = decode_official_scn(reencoded_ax24e);
            AX_CHECK(scn3.has_value());
            if (scn3) {
                AX_CHECK(scn3->regs == scn->regs);
            }
        }
    }

    FirmwareLayout ax = FirmwareLayout::Ax24e2511;
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(1, 0, 0xEA))) == 0x004C);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(1, 0, 0xEB))) == 0x004A);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(1, 0, 0xEC))) == 0x0057);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(3, 8, 0xEA))) == 0x09F4);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(3, 8, 0xEB))) == 0x09F6);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(3, 8, 0xEC))) == 0x0A00);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(2, 0, 0xEA))) == 0x0B53);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(2, 0, 0xEB))) == 0x0B54);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(2, 0, 0xEC))) == 0x0B5F);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(4, 0, 0xEA))) == 0x0BCC);
    AX_CHECK(firmware_to_device(ax, static_cast<uint16_t>(map_reg(4, 0, 0xD9))) == 0x0BCB);
    AX_CHECK(firmware_to_device(ax, 0x0BCC) == 0x0BF0);
}

void test_frame_build_and_parse() {
    std::pair<uint16_t, uint16_t> p{0x0057, 0x04B0};
    auto frame = build_param_write_frame(&p, 1);
    AX_CHECK(frame[0] == 0x80);
    auto pf = parse_frame(frame);
    AX_CHECK(pf.has_value());
    if (pf) {
        AX_CHECK(pf->cmd == 0x03);
        AX_CHECK(pf->payload_len == 4);
        AX_CHECK(pf->payload[0] == 0x00 && pf->payload[1] == 0x57 && pf->payload[2] == 0x04 && pf->payload[3] == 0xB0);
    }

    auto demo_start = build_demo_cmd_frame(true);
    AX_CHECK(demo_start.size() == 9);
    AX_CHECK(demo_start[0] == 0x80 && demo_start[1] == 0x07 && demo_start[2] == 0x26 && demo_start[3] == 0x13 && demo_start[4] == 0x01);
    AX_CHECK(parse_frame(demo_start).has_value());

    auto bt_frame = build_media_source_frame(1);
    auto bt_pf = parse_frame(bt_frame);
    AX_CHECK(bt_pf.has_value() && bt_pf->cmd == 0x72 && bt_pf->payload_len == 3 && bt_pf->payload[2] == 0xC7);

    uint8_t zero = 0x00;
    auto disc = build_frame(0x00, &zero, 1);
    AX_CHECK(disc.size() == 6 && disc[0] == 0x80 && disc[1] == 0x04 && disc[4] == 0x25 && disc[5] == 0x68);
}

void test_peq_and_hpf_lpf_biquad_response() {
    auto bq = peq_band_biquad(PeqBandMode::Peaking, 1000.0f, 9.0f, 2.0f);
    double center_db = bq.eval_db(1000.0);
    AX_CHECK(std::fabs(center_db - 9.0) < 0.15);
    double far_db = bq.eval_db(50.0);
    AX_CHECK(std::fabs(far_db) < 0.2);

    auto hpf_bw = hpf_lpf_stages(100.0f, FilterFamily::Butterworth, FilterSlope::Slope24dB, false);
    float bw_cutoff_db = eval_stages_db(hpf_bw, 100.0);
    AX_CHECK(std::fabs(bw_cutoff_db - (-3.01f)) < 0.12f);

    auto hpf_lr = hpf_lpf_stages(100.0f, FilterFamily::LinkwitzRiley, FilterSlope::Slope24dB, false);
    float lr_cutoff_db = eval_stages_db(hpf_lr, 100.0);
    AX_CHECK(std::fabs(lr_cutoff_db - (-6.02f)) < 0.12f);

    float pass_db = eval_stages_db(hpf_bw, 5000.0);
    AX_CHECK(std::fabs(pass_db) < 0.1f);
}

void test_real_fft_rta_1000hz_sine_detection() {
    std::vector<float> pcm(FFT_SIZE, 0.0f);
    float target_freq = 1000.0f;
    for (size_t i = 0; i < FFT_SIZE; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(RTA_SAMPLE_RATE);
        pcm[i] = std::sin(2.0f * 3.14159265358979323846f * target_freq * t) * 0.5f;
    }
    RtaSnapshot snap = compute_rta_from_pcm(pcm, RTA_SAMPLE_RATE);
    AX_CHECK(std::fabs(snap.peak_freq_hz - target_freq) < 12.0f);
    AX_CHECK(snap.peak_db > -10.0f);
}

void test_updater_semver_and_release_json() {
    AX_CHECK(is_newer_version("0.2.5", "0.2.4"));
    AX_CHECK(is_newer_version("v1.0.0", "0.2.4"));
    AX_CHECK(!is_newer_version("0.2.4", "0.2.4"));
    AX_CHECK(!is_newer_version("0.2.3", "0.2.4"));

    std::string sample = "{\"tag_name\":\"v0.5.0\",\"body\":\"- Novo EQ\\n- Correcao Wi-Fi\",\"assets\":[{\"browser_download_url\":\"https://example.com/axios24_android.apk\"},{\"browser_download_url\":\"https://example.com/axios24_emulator.exe\"},{\"browser_download_url\":\"https://example.com/axios24_rust.exe\"},{\"browser_download_url\":\"https://example.com/axios24_cpp.exe\"}]}";
    auto info = parse_github_release_json(sample);
    AX_CHECK(info.has_value());
    if (info) {
        AX_CHECK(info->version == "0.5.0");
        AX_CHECK(info->notes.find("Novo EQ") != std::string::npos);
        AX_CHECK(info->download_url == "https://example.com/axios24_cpp.exe");
    }

    std::string sample_w = "{\"tag_name\":\"v0.5.0\",\"body\":\"- Release\",\"assets\":[{\"browser_download_url\":\"https://example.com/axios24_rust.exe\"},{\"browser_download_url\":\"https://example.com/axios24_windows_cpp.exe\"}]}";
    auto info_w = parse_github_release_json(sample_w);
    AX_CHECK(info_w.has_value() && info_w->download_url == "https://example.com/axios24_windows_cpp.exe");

    std::string no_cpp = "{\"tag_name\":\"v0.5.0\",\"body\":\"- Notas\",\"assets\":[{\"browser_download_url\":\"https://example.com/axios24_emulator.exe\"},{\"browser_download_url\":\"https://example.com/axios24_rust.exe\"}]}";
    auto info2 = parse_github_release_json(no_cpp);
    AX_CHECK(info2.has_value());
    if (info2) {
        AX_CHECK(info2->download_url.empty());
    }
}

void test_channel_links_preserve_pan() {
    Axios24State st(false);
    AX_CHECK(st.is_output_stereo_linked(8));
    st.set_channel_fader_db(SelectedChannel::Output(8), -5.5f);
    AX_CHECK(std::fabs(st.channel_fader_db(SelectedChannel::Output(9)) - (-5.5f)) < 0.2f);
    st.set_channel_muted(SelectedChannel::Output(8), true);
    AX_CHECK(st.channel_muted(SelectedChannel::Output(9)));
    st.set_channel_muted(SelectedChannel::Output(8), false);
    st.set_output_geq_db(8, 10, 4.5f);
    AX_CHECK(std::fabs(st.output_geq_db[9][10] - 4.5f) < 0.1f);
    auto bd = st.peq_band(3, 8, 0);
    bd.gain_db = 3.5f;
    st.set_peq_band(3, 8, 0, bd);
    AX_CHECK(std::fabs(st.peq_band(3, 9, 0).gain_db - 3.5f) < 0.15f);

    st.set_input_pan(13, -100);
    st.set_input_pan(14, 100);
    st.set_input_custom_link_group(13, 1);
    st.set_input_custom_link_group(14, 1);
    st.set_channel_fader_db(SelectedChannel::Input(13), -3.0f);
    AX_CHECK(std::fabs(st.channel_fader_db(SelectedChannel::Input(14)) - (-3.0f)) < 0.2f);
    st.set_input_preamp_gain_db(13, 24.0f);
    AX_CHECK(std::fabs(st.input_preamp_gain_db(14) - 24.0f) < 0.5f);
    AX_CHECK(st.input_pan(13) == -100);
    AX_CHECK(st.input_pan(14) == 100);

    st.selected_channel = SelectedChannel::Input(13);
    st.ctrl_link_channel(SelectedChannel::Input(15));
    AX_CHECK(st.input_custom_link_group(15) == 1);
    st.set_channel_color_idx(SelectedChannel::Input(13), 21);
    AX_CHECK(st.channel_color_idx(SelectedChannel::Input(14)) == 21);
    AX_CHECK(st.channel_color_idx(SelectedChannel::Input(15)) == 21);
    st.ctrl_link_channel(SelectedChannel::Input(15));
    AX_CHECK(st.input_custom_link_group(15) == 0);

    st.set_in_dca_group(0, 4, true);
    AX_CHECK(st.is_in_dca_group(0, 4));
    st.clear_dca_group(0);
    AX_CHECK(!st.is_in_dca_group(0, 4));
}

void test_recall_safe_and_undo() {
    Axios24State st(false);
    st.recall_safe_channels[0] = true;
    st.set_channel_fader_db(SelectedChannel::Input(0), -2.0f);
    st.set_channel_fader_db(SelectedChannel::Input(1), -12.0f);

    st.recall_scene(1);
    AX_CHECK(std::fabs(st.channel_fader_db(SelectedChannel::Input(0)) - (-2.0f)) < 0.2f);

    st.undo();
    AX_CHECK(std::fabs(st.channel_fader_db(SelectedChannel::Input(1)) - (-12.0f)) < 0.2f);
}

void test_automix_clip_unplug_and_ab() {
    Axios24State st(false);
    st.automix_enabled = true;
    st.automix_channels[0] = true;
    st.automix_channels[1] = true;
    st.channel_meters_db[0] = -10.0f;
    st.channel_meters_db[1] = -30.0f;
    st.demo_running = false;
    st.tick(0.05f);
    AX_CHECK(st.automix_atten_db[1] < st.automix_atten_db[0]);

    st.channel_meters_db[0] = 0.0f;
    st.set_channel_muted(SelectedChannel::Input(0), false);
    st.tick(0.02f);
    AX_CHECK(st.channel_clip_hold[0]);
    st.clear_all_clips();
    AX_CHECK(!st.channel_clip_hold[0]);

    st.set_channel_fader_db(SelectedChannel::Input(0), -6.0f);
    st.set_channel_fader_db(SelectedChannel::Input(1), -3.0f);
    st.toggle_safe_unplug(0);
    AX_CHECK(st.is_safe_unplugged(0));
    AX_CHECK(!st.all_safe_unplugged());
    st.toggle_safe_unplug_all();
    AX_CHECK(st.all_safe_unplugged());
    st.toggle_safe_unplug_all();
    AX_CHECK(!st.all_safe_unplugged());
    AX_CHECK(std::fabs(st.channel_fader_db(SelectedChannel::Input(0)) - (-6.0f)) < 0.2f);
    AX_CHECK(std::fabs(st.channel_fader_db(SelectedChannel::Input(1)) - (-3.0f)) < 0.2f);

    SelectedChannel ch0 = SelectedChannel::Input(0);
    if (st.is_hpf_active(ch0)) st.toggle_quick_hpf_100hz(ch0);
    st.toggle_quick_hpf_100hz(ch0);
    AX_CHECK(st.is_hpf_active(ch0));
    AX_CHECK(std::fabs(st.hpf_freq_hz(1, 0) - 100.0f) < 1.0f);

    st.toggle_ab_compare(ch0);
    AX_CHECK(st.is_ab_b_active(ch0));
    st.toggle_quick_hpf_100hz(ch0);
    AX_CHECK(!st.is_hpf_active(ch0));
    st.toggle_ab_compare(ch0);
    AX_CHECK(!st.is_ab_b_active(ch0));
    AX_CHECK(st.is_hpf_active(ch0));

    st.clean_fx_return_eq(0);
    AX_CHECK(st.eq_enabled(2, 0));
    AX_CHECK(std::fabs(st.hpf_freq_hz(2, 0) - 180.0f) < 1.0f);
    AX_CHECK(std::fabs(st.lpf_freq_hz(2, 0) - 7000.0f) < 10.0f);
}

void test_official_ax24e_register_contract() {
    Axios24State st(false);
    st.set_channel_muted(SelectedChannel::Input(0), true);
    AX_CHECK(st.get_reg(map_reg(1, 0, 0xEB)) == 0);
    AX_CHECK(st.channel_muted(SelectedChannel::Input(0)));
    st.set_channel_muted(SelectedChannel::Input(0), false);
    AX_CHECK(st.get_reg(map_reg(1, 0, 0xEB)) == 1);
    AX_CHECK(!st.channel_muted(SelectedChannel::Input(0)));

    st.set_channel_muted(SelectedChannel::Output(8), true);
    AX_CHECK(st.get_reg(0x09F6) == 0);
    AX_CHECK(st.get_reg(0x0A63) == 0);
    st.set_channel_muted(SelectedChannel::Output(8), false);
    AX_CHECK(st.get_reg(0x09F6) == 1);

    st.set_channel_solo(SelectedChannel::Input(0), true);
    AX_CHECK((st.get_reg(0x0057) & 0x3FFFu) == 0x04B0u);
    AX_CHECK((st.get_reg(0x0058) & 0x3FFFu) == 0x04B0u);
    AX_CHECK(st.channel_solo(SelectedChannel::Input(0)));
    st.set_channel_solo(SelectedChannel::Input(0), false);
    AX_CHECK((st.get_reg(0x0057) & 0x3FFFu) == 0u);
    AX_CHECK(!st.channel_solo(SelectedChannel::Input(0)));

    st.set_input_to_main_lr(0, false);
    AX_CHECK((st.get_reg(0x0055) & 0x3FFFu) == 0u);
    AX_CHECK((st.get_reg(0x0056) & 0x3FFFu) == 0u);
    AX_CHECK(!st.input_to_main_lr(0));
    st.set_input_to_main_lr(0, true);
    AX_CHECK((st.get_reg(0x0055) & 0x3FFFu) == 0x04B0u);
    AX_CHECK((st.get_reg(0x0056) & 0x3FFFu) == 0x04B0u);
    AX_CHECK(st.input_to_main_lr(0));

    uint16_t old_patch = st.get_reg(0x0ADF);
    st.set_input_phantom_48v(0, true);
    AX_CHECK(st.get_reg(0x0041) == 1);
    AX_CHECK(st.get_reg(0x0ADF) == old_patch);
    AX_CHECK(st.input_phantom_48v(0));

    AX_CHECK(!st.input_phase_invert(0));
    st.set_input_phase_invert(0, true);
    AX_CHECK(st.get_reg(0x0049) == 0);
    AX_CHECK(st.input_phase_invert(0));
    AX_CHECK(!st.output_phase_invert(0));
    st.set_output_phase_invert(0, true);
    AX_CHECK(st.get_reg(0x068D) == 0);
    AX_CHECK(st.output_phase_invert(0));

    st.set_input_hiz(0, true);
    AX_CHECK((st.get_reg(0x0040) & 1u) == 1u);
    AX_CHECK(st.input_hiz(0));

    st.set_input_aux_pre_fader(0, 0, true);
    AX_CHECK((st.get_reg(0x004D) & 0x8000u) == 0x8000u);
    AX_CHECK(st.input_aux_pre_fader(0, 0));
    st.set_input_aux_pre_fader(0, 0, false);
    AX_CHECK((st.get_reg(0x004D) & 0x8000u) == 0u);
    AX_CHECK(!st.input_aux_pre_fader(0, 0));
}

void test_multitrack_wav_loader() {
    wchar_t tmp_dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp_dir);
    int ulen = WideCharToMultiByte(CP_UTF8, 0, tmp_dir, -1, nullptr, 0, nullptr, nullptr);
    std::string dir(ulen > 1 ? static_cast<size_t>(ulen - 1) : 0, '\0');
    if (ulen > 1) WideCharToMultiByte(CP_UTF8, 0, tmp_dir, -1, dir.data(), ulen, nullptr, nullptr);
    std::string wav_path = dir + "01_Voz_Lider.wav";

    uint32_t num_samples = 480;
    uint32_t data_bytes = num_samples * 2;
    uint32_t riff_sz = 36 + data_bytes;
    uint32_t fmt_sz = 16;
    uint16_t pcm_tag = 1, mono = 1, align = 2, bits = 16;
    uint32_t sr = static_cast<uint32_t>(MT_SAMPLE_RATE);
    uint32_t byte_rate = sr * 2;

    std::vector<unsigned char> buf;
    auto push_bytes = [&](const void* ptr, size_t n) {
        const auto* p = static_cast<const unsigned char*>(ptr);
        buf.insert(buf.end(), p, p + n);
    };
    push_bytes("RIFF", 4);
    push_bytes(&riff_sz, 4);
    push_bytes("WAVEfmt ", 8);
    push_bytes(&fmt_sz, 4);
    push_bytes(&pcm_tag, 2);
    push_bytes(&mono, 2);
    push_bytes(&sr, 4);
    push_bytes(&byte_rate, 4);
    push_bytes(&align, 2);
    push_bytes(&bits, 2);
    push_bytes("data", 4);
    push_bytes(&data_bytes, 4);
    for (uint32_t i = 0; i < num_samples; ++i) {
        int16_t s = static_cast<int16_t>(std::sin(static_cast<float>(i) * 440.0f * 2.0f * 3.14159265f / static_cast<float>(sr)) * 16000.0f);
        push_bytes(&s, 2);
    }
    AX_CHECK(write_binary_file_utf8(wav_path, buf));
    AX_CHECK(clean_track_name(wav_path) == "Voz Lider");

    MultitrackEngine eng;
    size_t cnt = 0;
    std::string err;
    AX_CHECK(eng.load_wav_paths({wav_path}, cnt, err));
    AX_CHECK(cnt == 1);
    AX_CHECK(eng.shared->total_samples.load() == 480);

    std::wstring wwav = std::wstring(tmp_dir) + L"01_Voz_Lider.wav";
    DeleteFileW(wwav.c_str());
}

} // namespace

int run_all_tests() {
    g_failed = 0;
    g_passed = 0;

    test_default_startup_has_demo_off();
    test_scene_block_roundtrip_and_crc();
    test_import_igreja_scn_and_official_roundtrip();
    test_frame_build_and_parse();
    test_peq_and_hpf_lpf_biquad_response();
    test_real_fft_rta_1000hz_sine_detection();
    test_updater_semver_and_release_json();
    test_channel_links_preserve_pan();
    test_recall_safe_and_undo();
    test_automix_clip_unplug_and_ab();
    test_official_ax24e_register_contract();
    test_multitrack_wav_loader();

    std::printf("axios24_cpp self-test: %d assertions passed, %d failed.\n", g_passed, g_failed);
    std::fflush(stdout);
    return (g_failed == 0) ? 0 : 1;
}

} // namespace axios24
