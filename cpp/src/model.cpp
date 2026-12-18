#include "model.hpp"
#include "file_dialogs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>
#include <tuple>

namespace axios24 {

size_t map_reg(uint8_t group, size_t ch, size_t param) {
    if (param == 0xEC) {
        switch (group) {
            case 1: return 0x57 + 0x3E * ch;
            case 2: return 0xB3B + 0x2D * ch;
            case 3: return 0x698 + 0x6D * ch;
            case 4: return 0xBAA + 9 * ch;
            case 5: return 0xAEB + 5 * ch + param;
            case 6: return 0xAFB + 3 * ch + param;
            default: return 0xC0F;
        }
    } else if (param == 0xEB) {
        switch (group) {
            case 1: return 0x4A + 0x3E * ch;
            case 2: return 0xB30 + 0x2D * ch;
            case 3: return 0x68E + 0x6D * ch;
            case 4: return 0xBA9 + 9 * ch;
            case 5: return 0xAEB + 5 * ch + param;
            case 6: return 0xAFB + 3 * ch + param;
            default: return 0xC0F;
        }
    } else if (param == 0xEA) {
        switch (group) {
            case 1: return 0x4C + 0x3E * ch;
            case 2: return 0xB2F + 0x2D * ch;
            case 3: return 0x68C + 0x6D * ch;
            case 4: return 0xBA8 + 9 * ch;
            case 5: return 0xAEB + 5 * ch + param;
            case 6: return 0xAFB + 3 * ch + param;
            default: return 0xC0F;
        }
    }

    switch (group) {
        case 1: return ch * 0x3E + param + 0x40;
        case 2:
            if (param == 0xD8) return ch + 0xBF5;
            if (param >= 0xAB && param < 0xD8) return ch * 0x2D + param + 0xA84;
            return 0xC0F;
        case 3: return ch * 0x6D + param + 0x64E;
        case 4: return ch * 9 + param + 0xACE;
        case 5: return ch * 5 + param + 0xAEB;
        case 6: return ch * 3 + param + 0xAFB;
        default: return 0xC0F;
    }
}

const char* view_mode_label(ViewMode m) {
    return (m == ViewMode::Normal) ? "Modo Normal" : "Modo Analógico";
}

const std::array<FxAlgoSpec, 32> FX_ALGORITHMS = {{
    {1,  "REVERB HALL",   "Rvb PreDly", "Rvb Durat.",  30},
    {2,  "REVERB ROOM",   "Rvb PreDly", "Rvb Durat.",  30},
    {3,  "REVERB PLATE",  "Rvb PreDly", "Rvb Durat.",  30},
    {4,  "REVERB VOCAL1", "Rvb PreDly", "Rvb Durat.",  30},
    {5,  "REVERB VOCAL2", "Rvb PreDly", "Rvb Durat.",  30},
    {6,  "VOCAL ECHO1",   "Echo Dly",   "Echo Repeat", 68},
    {7,  "VOCAL ECHO2",   "Echo Dly",   "Echo Repeat", 68},
    {8,  "DELAY1",        "Echo Dly",   "Echo Repeat", 135},
    {9,  "DELAY2",        "Echo Dly",   "Echo Repeat", 135},
    {10, "MOD.DELAY",     "Echo Dly",   "Echo Repeat", 135},
    {11, "REVERB GATE",   "Echo Dly",   "Echo Dly",    100},
    {12, "PITCH CHANGE",  "Slope",      "Depth",       63},
    {13, "CHORUS",        "Freq",       "Depth",       42},
    {14, "PHASER",        "Freq",       "Depth",       63},
    {15, "FLANGE",        "Freq",       "Depth",       63},
    {16, "TREMOLO",       "Freq",       "Depth",       127},
    {17, "REVERB HALL",   "Rvb PreDly", "Rvb Durat.",  30},
    {18, "REVERB ROOM",   "Rvb PreDly", "Rvb Durat.",  30},
    {19, "REVERB PLATE",  "Rvb PreDly", "Rvb Durat.",  30},
    {20, "REVERB VOCAL1", "Rvb PreDly", "Rvb Durat.",  30},
    {21, "REVERB VOCAL2", "Rvb PreDly", "Rvb Durat.",  30},
    {22, "VOCAL ECHO1",   "Echo Dly",   "Echo Repeat", 68},
    {23, "VOCAL ECHO2",   "Echo Dly",   "Echo Repeat", 68},
    {24, "DELAY1",        "Echo Dly",   "Echo Repeat", 135},
    {25, "DELAY2",        "Echo Dly",   "Echo Repeat", 135},
    {26, "EARLY REF.",    "Rvb Dly",    "Echo Repeat", 100},
    {27, "GATE REVERB",   "Rvb Dly",    "Echo Repeat", 100},
    {28, "VOCAL DOUBLER", "Freq",       "Rvb Ratio",   42},
    {29, "FLANGE",        "Freq",       "Rvb Ratio",   63},
    {30, "SYMPHONIC",     "Echo Dly",   "Echo Repeat", 42},
    {31, "DISTORTION",    "Freq",       "Depth",       63},
    {32, "TAP DELAY",     "Echo Dly",   "Echo Repeat", 135},
}};

std::string format_fx_param1(uint16_t algo_1based, uint16_t raw) {
    char buf[32];
    if ((algo_1based >= 1 && algo_1based <= 5) || (algo_1based >= 17 && algo_1based <= 21)) {
        std::snprintf(buf, sizeof(buf), "%u ms", raw);
    } else if (algo_1based == 11 || algo_1based == 26 || algo_1based == 27) {
        std::snprintf(buf, sizeof(buf), "%u.%u s", raw / 10, raw % 10);
    } else if (algo_1based == 12) {
        std::snprintf(buf, sizeof(buf), "%u", raw);
    } else if ((algo_1based >= 13 && algo_1based <= 16) || algo_1based == 28 || algo_1based == 29 || algo_1based == 31) {
        std::snprintf(buf, sizeof(buf), "%u Hz", raw);
    } else {
        std::snprintf(buf, sizeof(buf), "%u ms", static_cast<unsigned>(raw) * 5u);
    }
    return buf;
}

std::string format_fx_param2(uint16_t algo_1based, uint16_t raw) {
    char buf[32];
    if ((algo_1based >= 1 && algo_1based <= 5) || (algo_1based >= 17 && algo_1based <= 21)) {
        std::snprintf(buf, sizeof(buf), "%u.%u s", raw / 10, raw % 10);
    } else {
        std::snprintf(buf, sizeof(buf), "%u %%", raw);
    }
    return buf;
}

const char* media_source_label(MediaSource s) {
    switch (s) {
        case MediaSource::UsbMusic:  return "USB Music";
        case MediaSource::Bluetooth: return "Bluetooth";
        case MediaSource::Optical:   return "Optical";
        case MediaSource::Coaxial:   return "Coaxial";
    }
    return "USB Music";
}

const char* repeat_mode_label(RepeatMode r) {
    switch (r) {
        case RepeatMode::RepeatAll: return "Repetir Tudo";
        case RepeatMode::RepeatOne: return "Repetir Uma";
        case RepeatMode::Random:    return "Aleatório";
    }
    return "Repetir Tudo";
}

std::string SendsOnFaderTarget::label() const {
    switch (kind) {
        case SendsOnFaderKind::MainLR: return "MAIN L/R";
        case SendsOnFaderKind::Aux:    return "AUX " + std::to_string(idx + 1);
        case SendsOnFaderKind::Fx:     return "FX " + std::to_string(idx + 1);
    }
    return "MAIN L/R";
}

const char* channel_preset_label(ChannelPreset p) {
    switch (p) {
        case ChannelPreset::VocalMasculino:   return "Voz Masculina (Lead)";
        case ChannelPreset::VocalFeminino:    return "Voz Feminina (Lead)";
        case ChannelPreset::LocucaoPastor:    return "Locução / Pastor (Clareza)";
        case ChannelPreset::BumboKick:        return "Bumbo (Kick Punch)";
        case ChannelPreset::CaixaSnare:       return "Caixa (Snare Snap)";
        case ChannelPreset::TonsSurdo:        return "Tons / Surdo";
        case ChannelPreset::OverheadsPratos:  return "Overheads / Pratos";
        case ChannelPreset::BaixoEletrico:    return "Contrabaixo (Bass)";
        case ChannelPreset::ViolaoAco:        return "Violão Aço / Nylon";
        case ChannelPreset::GuitarraEletrica: return "Guitarra Elétrica";
        case ChannelPreset::TecladoPiano:     return "Teclado / Piano";
        case ChannelPreset::FlatReset:        return "Flat / Resetar Canal";
    }
    return "Flat / Resetar Canal";
}

MediaPlayerState::MediaPlayerState() {
    tracks = {
        {"ROOT", "01 - Duonn Axios 24 Demo Track.wav", 215},
        {"ROOT", "02 - Acoustic Guitar Reference.wav", 184},
        {"ROOT", "03 - Full Band Soundcheck 48kHz.wav", 248},
        {"LIVE_SHOW", "04 - Vocal & Horns Stem.wav", 196},
        {"LIVE_SHOW", "05 - Pink Noise Calibration.wav", 120},
    };
}

namespace {

std::tuple<size_t, size_t, size_t, size_t, size_t, size_t> comp_base_offsets(uint8_t group) {
    if (group == 3) {
        return {0x44, 0x48, 0x45, 0x46, 0x47, 0x49};
    }
    return {0x1D, 0x21, 0x1E, 0x1F, 0x20, 0x23};
}

std::tuple<size_t, size_t, size_t, size_t, size_t, size_t> eq_offsets(uint8_t group) {
    switch (group) {
        case 2:  return {0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBF};
        case 3:  return {0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x53};
        default: return {0x24, 0x25, 0x26, 0x27, 0x28, 0x2A};
    }
}

std::vector<size_t> channel_eq_dyn_regs(SelectedChannel sel) {
    auto [group, ch] = sel.group_and_index();
    std::vector<size_t> regs;
    if (group == 1) {
        for (size_t p = 0x02; p <= 0x07; ++p) regs.push_back(map_reg(1, ch, p));
        for (size_t p = 0x1D; p <= 0x23; ++p) regs.push_back(map_reg(1, ch, p));
        for (size_t p = 0x24; p <= 0x3D; ++p) regs.push_back(map_reg(1, ch, p));
    } else if (group == 2) {
        for (size_t p = 0xB9; p <= 0xD2; ++p) regs.push_back(map_reg(2, ch, p));
    } else if (group == 3) {
        for (size_t p = 0x44; p <= 0x73; ++p) regs.push_back(map_reg(3, ch, p));
    }
    return regs;
}

std::string trim_ini(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

} // namespace

Axios24State::Axios24State(bool auto_network_init) {
    scenes = load_or_create_preset_bin(preset_bin_path);
    regs = scenes.empty() ? DEFAULT_REGS : scenes.front();
    if (regs[0xBCC] == 0) {
        regs[0xBCC] |= static_cast<uint16_t>(1u << 4);
    }

    for (size_t i = 0; i < 16; ++i) {
        scene_names[i] = "Scene" + std::to_string(i + 1);
    }
    for (size_t i = 0; i < 24; ++i) {
        channel_names[i] = "CH" + std::to_string(i + 1);
    }
    channel_names[24] = "DIGI L";
    channel_names[25] = "DIGI R";
    channel_names[26] = "FX1";
    channel_names[27] = "FX2";
    for (size_t i = 0; i < 8; ++i) {
        channel_names[28 + i] = "AUX" + std::to_string(i + 1);
    }
    channel_names[36] = "LEFT";
    channel_names[37] = "RIGHT";
    for (size_t i = 0; i < 4; ++i) {
        channel_names[38 + i] = "DCA" + std::to_string(i + 1);
    }

    for (size_t i = 0; i < 60; ++i) {
        if (i <= 7) channel_colors[i] = 0;
        else if (i <= 15) channel_colors[i] = 1;
        else if (i <= 23) channel_colors[i] = 2;
        else if (i <= 25) channel_colors[i] = 3;
        else if (i <= 27) channel_colors[i] = 4;
        else if (i <= 35) channel_colors[i] = 5;
        else if (i <= 37) channel_colors[i] = 6;
        else channel_colors[i] = 7;
    }

    for (auto& g : output_geq_db) g.fill(0.0f);
    output_geq_enabled.fill(true);
    demo_running = false;
    channel_meters_db.fill(-90.0f);
    rta_bins_db.fill(-85.0f);
    matrix_sends_db[0] = {0.0f, -120.0f, -120.0f, -120.0f};
    matrix_sends_db[1] = {0.0f, -120.0f, -120.0f, -120.0f};
    ab_slots.resize(42);

    available_serial_ports = list_serial_ports();
    connect_serial_port = available_serial_ports.empty() ? "COM8" : available_serial_ports.front();
    fw_version = std::string("v") + CURRENT_VERSION + " (C++)";
    update_status = std::string("Versão atual: v") + CURRENT_VERSION;

    if (auto_network_init) {
        local_pc_ip = detect_local_ipv4();
        load_user_prefs();
        refresh_discovery();
        check_for_updates();
    }
}

void Axios24State::toast(std::string msg) {
    status_toast = std::make_pair(std::move(msg), sim_time + 3.0);
}

uint16_t Axios24State::get_reg(size_t reg) const {
    return (reg < NUM_REGS) ? regs[reg] : 0;
}

void Axios24State::set_reg(size_t reg, uint16_t val) {
    if (reg < NUM_REGS && regs[reg] != val) {
        regs[reg] = val;
        hw_link.send_param(static_cast<uint16_t>(reg), val);
    }
}

void Axios24State::set_group_param(uint8_t group, size_t ch, size_t param, uint16_t val) {
    size_t reg = map_reg(group, ch, param);
    set_reg(reg, val);

    if (group == 1 && ch < 24 && param != 0x0B) {
        std::optional<size_t> stereo_partner;
        if (is_input_stereo_linked(ch)) {
            size_t p = ch ^ 1u;
            set_reg(map_reg(1, p, param), val);
            stereo_partner = p;
        }
        uint8_t custom_grp = custom_link_groups[ch];
        if (custom_grp != 0) {
            for (size_t other = 0; other < 24; ++other) {
                if (other != ch && (!stereo_partner || other != *stereo_partner) &&
                    custom_link_groups[other] == custom_grp) {
                    set_reg(map_reg(1, other, param), val);
                }
            }
        }
    } else if (group == 1 && ch == 24) {
        set_reg(map_reg(1, 25, param), val);
    } else if (group == 3 && ch < 10 && is_output_stereo_linked(ch)) {
        set_reg(map_reg(3, ch ^ 1u, param), val);
    }
}

const std::string& Axios24State::channel_name(SelectedChannel ch) const {
    return channel_names[ch.flat_id()];
}

void Axios24State::set_channel_name(SelectedChannel ch, std::string name) {
    size_t id = ch.flat_id();
    channel_names[id] = name;
    if (!hw_link.mode.is_demo() && id < 60) {
        std::vector<uint8_t> p;
        p.reserve(1 + name.size());
        p.push_back(static_cast<uint8_t>(id));
        p.insert(p.end(), name.begin(), name.end());
        hw_link.send_frame(build_frame(0x2F, p));
    }
}

uint8_t Axios24State::channel_color_idx(SelectedChannel ch) const {
    return channel_colors[ch.flat_id()];
}

void Axios24State::set_channel_color_idx(SelectedChannel ch, uint8_t color_idx) {
    uint8_t c = color_idx % 32;
    channel_colors[ch.flat_id()] = c;
    if (ch.kind == SelectedKind::Input && ch.idx < 24) {
        if (is_input_stereo_linked(ch.idx)) {
            channel_colors[SelectedChannel::Input(ch.idx ^ 1u).flat_id()] = c;
        }
        uint8_t grp = custom_link_groups[ch.idx];
        if (grp != 0) {
            for (size_t other = 0; other < 24; ++other) {
                if (custom_link_groups[other] == grp) {
                    channel_colors[SelectedChannel::Input(other).flat_id()] = c;
                }
            }
        }
    } else if (ch.kind == SelectedKind::Output && ch.idx < 10 && is_output_stereo_linked(ch.idx)) {
        channel_colors[SelectedChannel::Output(ch.idx ^ 1u).flat_id()] = c;
    }
}

bool Axios24State::is_input_stereo_linked(size_t ch) const {
    if (ch >= 24) return true;
    size_t pair = ch / 2;
    return ((get_reg(0xBCB) >> pair) & 1u) != 0;
}

void Axios24State::set_input_stereo_linked(size_t ch, bool linked) {
    if (ch >= 24) return;
    size_t pair = ch / 2;
    uint16_t cur = get_reg(0xBCB);
    uint16_t next = linked ? static_cast<uint16_t>(cur | (1u << pair)) : static_cast<uint16_t>(cur & ~(1u << pair));
    set_reg(0xBCB, next);
}

bool Axios24State::is_output_stereo_linked(size_t ch) const {
    size_t pair = ch / 2;
    return ((get_reg(0xBCC) >> pair) & 1u) != 0;
}

void Axios24State::set_output_stereo_linked(size_t ch, bool linked) {
    size_t pair = ch / 2;
    uint16_t cur = get_reg(0xBCC);
    uint16_t next = linked ? static_cast<uint16_t>(cur | (1u << pair)) : static_cast<uint16_t>(cur & ~(1u << pair));
    set_reg(0xBCC, next);
}

uint8_t Axios24State::input_custom_link_group(size_t ch) const {
    return (ch < 24) ? custom_link_groups[ch] : 0;
}

void Axios24State::set_input_custom_link_group(size_t ch, uint8_t grp) {
    if (ch < 24) custom_link_groups[ch] = std::min<uint8_t>(grp, 4);
}

const char* Axios24State::custom_link_group_label(uint8_t grp) {
    switch (grp) {
        case 1: return "LNK A";
        case 2: return "LNK B";
        case 3: return "LNK C";
        case 4: return "LNK D";
        default: return "—";
    }
}

std::optional<std::string> Axios24State::channel_link_badge(SelectedChannel sel) const {
    if (sel.kind == SelectedKind::Input && sel.idx < 24) {
        bool st = is_input_stereo_linked(sel.idx);
        uint8_t cg = input_custom_link_group(sel.idx);
        if (st && cg == 0) return std::string("LNK");
        if (!st && cg > 0) return std::string(custom_link_group_label(cg));
        if (st && cg > 0) return std::string("LNK+") + static_cast<char>('A' + cg - 1);
    } else if (sel.kind == SelectedKind::Output && sel.idx < 10 && is_output_stereo_linked(sel.idx)) {
        return std::string("LNK");
    }
    return std::nullopt;
}

void Axios24State::ctrl_link_channel(SelectedChannel clicked) {
    SelectedChannel sel = selected_channel;
    if (sel.kind == SelectedKind::Input && clicked.kind == SelectedKind::Input && sel.idx < 24 && clicked.idx < 24) {
        size_t a = sel.idx;
        size_t b = clicked.idx;
        if (a == b) {
            if (custom_link_groups[a] != 0) {
                custom_link_groups[a] = 0;
                toast(channel_name(clicked) + " removido do link");
            }
            return;
        }
        uint8_t grp = custom_link_groups[a];
        if (grp == 0) {
            grp = 1;
            for (uint8_t g = 1; g <= 4; ++g) {
                if (std::find(custom_link_groups.begin(), custom_link_groups.end(), g) == custom_link_groups.end()) {
                    grp = g;
                    break;
                }
            }
        }
        custom_link_groups[a] = grp;
        char grp_ch = static_cast<char>('A' + grp - 1);
        if (custom_link_groups[b] == grp) {
            custom_link_groups[b] = 0;
            std::vector<size_t> remaining;
            for (size_t i = 0; i < 24; ++i) {
                if (custom_link_groups[i] == grp) remaining.push_back(i);
            }
            if (remaining.size() <= 1) {
                for (size_t i : remaining) custom_link_groups[i] = 0;
                toast(std::string("Link Grupo ") + grp_ch + " desfeito (menos de 2 canais)");
            } else {
                toast(channel_name(clicked) + " removido do Grupo " + grp_ch);
            }
        } else {
            custom_link_groups[b] = grp;
            std::string joined;
            for (size_t i = 0; i < 24; ++i) {
                if (custom_link_groups[i] == grp) {
                    if (!joined.empty()) joined += " + ";
                    joined += channel_name(SelectedChannel::Input(i));
                }
            }
            toast(std::string("Grupo ") + grp_ch + " (Sem Pan): " + joined);
        }
    } else if (sel.kind == SelectedKind::Output && clicked.kind == SelectedKind::Output &&
               sel.idx < 10 && clicked.idx < 10 && (sel.idx ^ 1u) == clicked.idx) {
        bool next = !is_output_stereo_linked(sel.idx);
        set_output_stereo_linked(sel.idx, next);
        toast(next ? "Par de saída linkado!" : "Par de saída deslinkado!");
    } else {
        selected_channel = clicked;
    }
}

float Axios24State::input_preamp_gain_db(size_t ch) const {
    return static_cast<float>(get_reg(map_reg(1, ch, 0x08)) & 0xFFu);
}

void Axios24State::set_input_preamp_gain_db(size_t ch, float db) {
    uint16_t v = static_cast<uint16_t>(std::clamp(std::round(db), 0.0f, 60.0f));
    set_group_param(1, ch, 0x08, v);
}

bool Axios24State::input_phantom_48v(size_t ch) const {
    if (ch >= 24) return false;
    return get_reg(map_reg(1, ch, 0x01)) != 0;
}

void Axios24State::set_input_phantom_48v(size_t ch, bool on) {
    if (ch < 24) {
        if (phantom_safe_mute && !channel_muted(SelectedChannel::Input(ch))) {
            set_channel_muted(SelectedChannel::Input(ch), true);
            toast("Proteção Anti-Estalo: CH" + std::to_string(ch + 1) + " mutado automaticamente ao alternar +48V!");
        }
        set_reg(map_reg(1, ch, 0x01), on ? 1 : 0);
    }
}

bool Axios24State::input_phase_invert(size_t ch) const {
    return get_reg(map_reg(1, ch, 0x09)) == 0;
}

void Axios24State::set_input_phase_invert(size_t ch, bool inv) {
    set_group_param(1, ch, 0x09, inv ? 0 : 1);
}

bool Axios24State::input_hiz(size_t ch) const {
    if (ch >= 2) return false;
    return (get_reg(map_reg(1, ch, 0x00)) & 1u) != 0;
}

void Axios24State::set_input_hiz(size_t ch, bool on) {
    if (ch < 2) {
        size_t reg = map_reg(1, ch, 0x00);
        uint16_t cur = static_cast<uint16_t>(get_reg(reg) & ~1u);
        uint16_t next = on ? static_cast<uint16_t>(cur | 1u) : cur;
        set_group_param(1, ch, 0x00, next);
    }
}

float Axios24State::input_delay_ms(size_t ch) const {
    return static_cast<float>(get_reg(map_reg(1, ch, 0x1C))) / 10.0f;
}

void Axios24State::set_input_delay_ms(size_t ch, float ms) {
    uint16_t v = static_cast<uint16_t>(std::clamp(std::round(ms * 10.0f), 0.0f, 100.0f));
    set_group_param(1, ch, 0x1C, v);
}

int Axios24State::input_pan(size_t ch) const {
    int raw = static_cast<int>(get_reg(map_reg(1, ch, 0x0B)));
    return std::clamp(raw - 100, -100, 100);
}

void Axios24State::set_input_pan(size_t ch, int pan) {
    uint16_t v = static_cast<uint16_t>(std::clamp(pan, -100, 100) + 100);
    set_group_param(1, ch, 0x0B, v);
}

bool Axios24State::input_gate_enabled(size_t ch) const {
    return get_reg(map_reg(1, ch, 0x02)) != 0;
}

void Axios24State::set_input_gate_enabled(size_t ch, bool en) {
    set_group_param(1, ch, 0x02, en ? 1 : 0);
}

float Axios24State::input_gate_threshold_db(size_t ch) const {
    int16_t raw = static_cast<int16_t>(get_reg(map_reg(1, ch, 0x03)));
    float db = (raw <= 0) ? static_cast<float>(raw) : -static_cast<float>(raw);
    return std::clamp(db, -80.0f, 0.0f);
}

void Axios24State::set_input_gate_threshold_db(size_t ch, float db) {
    int16_t clamped = static_cast<int16_t>(std::clamp(std::round(db), -80.0f, 0.0f));
    uint16_t raw = static_cast<uint16_t>(-clamped);
    set_group_param(1, ch, 0x03, raw);
}

float Axios24State::input_gate_attack_ms(size_t ch) const {
    return std::clamp(static_cast<float>(get_reg(map_reg(1, ch, 0x05))), 3.0f, 200.0f);
}

void Axios24State::set_input_gate_attack_ms(size_t ch, float ms) {
    uint16_t v = static_cast<uint16_t>(std::clamp(std::round(ms), 3.0f, 200.0f));
    set_group_param(1, ch, 0x05, v);
}

float Axios24State::input_gate_hold_ms(size_t ch) const {
    switch (get_reg(map_reg(1, ch, 0x06))) {
        case 0: return 2.0f;
        case 1: return 4.0f;
        case 2: return 6.0f;
        case 3: return 8.0f;
        case 4: return 16.0f;
        default: return 32.0f;
    }
}

void Axios24State::set_input_gate_hold_ms(size_t ch, float ms) {
    uint16_t idx = 5;
    if (ms < 3.0f) idx = 0;
    else if (ms < 5.0f) idx = 1;
    else if (ms < 7.0f) idx = 2;
    else if (ms < 12.0f) idx = 3;
    else if (ms < 24.0f) idx = 4;
    set_group_param(1, ch, 0x06, idx);
}

float Axios24State::input_gate_release_ms(size_t ch) const {
    return std::clamp(static_cast<float>(get_reg(map_reg(1, ch, 0x07))), 0.0f, 2000.0f);
}

void Axios24State::set_input_gate_release_ms(size_t ch, float ms) {
    uint16_t v = static_cast<uint16_t>(std::clamp(std::round(ms), 0.0f, 2000.0f));
    set_group_param(1, ch, 0x07, v);
}

bool Axios24State::comp_enabled(uint8_t group, size_t ch) const {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)th_p; (void)rt_p; (void)at_p; (void)rl_p; (void)gn_p;
    return get_reg(map_reg(group, ch, en_p)) != 0;
}

void Axios24State::set_comp_enabled(uint8_t group, size_t ch, bool en) {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)th_p; (void)rt_p; (void)at_p; (void)rl_p; (void)gn_p;
    set_group_param(group, ch, en_p, en ? 1 : 0);
}

float Axios24State::comp_threshold_db(uint8_t group, size_t ch) const {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)rt_p; (void)at_p; (void)rl_p; (void)gn_p;
    uint16_t raw = get_reg(map_reg(group, ch, th_p));
    float val = ((raw & 0x8000u) != 0)
        ? -static_cast<float>(raw & 0x7FFFu) / 10.0f
        : -static_cast<float>(raw) / 10.0f;
    return std::clamp(val, -80.0f, 0.0f);
}

void Axios24State::set_comp_threshold_db(uint8_t group, size_t ch, float db) {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)rt_p; (void)at_p; (void)rl_p; (void)gn_p;
    uint16_t mag = static_cast<uint16_t>(std::round(-std::clamp(db, -80.0f, 0.0f) * 10.0f));
    uint16_t raw = (mag > 0) ? static_cast<uint16_t>(mag | 0x8000u) : 0;
    set_group_param(group, ch, th_p, raw);
}

float Axios24State::comp_ratio(uint8_t group, size_t ch) const {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)at_p; (void)rl_p; (void)gn_p;
    float raw = static_cast<float>(get_reg(map_reg(group, ch, rt_p)));
    float ratio = (raw >= 50.0f) ? (raw / 100.0f) : (raw / 10.0f);
    return std::clamp(ratio, 1.0f, 20.0f);
}

void Axios24State::set_comp_ratio(uint8_t group, size_t ch, float ratio) {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)at_p; (void)rl_p; (void)gn_p;
    float scale = (hw_link.firmware_layout == FirmwareLayout::Legacy) ? 10.0f : 100.0f;
    uint16_t raw = static_cast<uint16_t>(std::round(std::clamp(ratio, 1.0f, 20.0f) * scale));
    set_group_param(group, ch, rt_p, raw);
}

float Axios24State::comp_attack_ms(uint8_t group, size_t ch) const {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)rt_p; (void)rl_p; (void)gn_p;
    return std::clamp(static_cast<float>(get_reg(map_reg(group, ch, at_p))) / 10.0f, 3.0f, 1000.0f);
}

void Axios24State::set_comp_attack_ms(uint8_t group, size_t ch, float ms) {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)rt_p; (void)rl_p; (void)gn_p;
    uint16_t raw = static_cast<uint16_t>(std::round(std::clamp(ms, 3.0f, 1000.0f) * 10.0f));
    set_group_param(group, ch, at_p, raw);
}

float Axios24State::comp_release_ms(uint8_t group, size_t ch) const {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)rt_p; (void)at_p; (void)gn_p;
    return std::clamp(static_cast<float>(get_reg(map_reg(group, ch, rl_p))) / 10.0f, 10.0f, 5000.0f);
}

void Axios24State::set_comp_release_ms(uint8_t group, size_t ch, float ms) {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)rt_p; (void)at_p; (void)gn_p;
    uint16_t raw = static_cast<uint16_t>(std::round(std::clamp(ms, 10.0f, 5000.0f) * 10.0f));
    set_group_param(group, ch, rl_p, raw);
}

float Axios24State::comp_gain_db(uint8_t group, size_t ch) const {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)rt_p; (void)at_p; (void)rl_p;
    int raw = static_cast<int>(get_reg(map_reg(group, ch, gn_p)) & 0x3FFFu);
    return std::clamp(static_cast<float>(raw - 0x4B0) / 10.0f, 0.0f, 20.0f);
}

void Axios24State::set_comp_gain_db(uint8_t group, size_t ch, float db) {
    auto [en_p, th_p, rt_p, at_p, rl_p, gn_p] = comp_base_offsets(group);
    (void)en_p; (void)th_p; (void)rt_p; (void)at_p; (void)rl_p;
    uint16_t raw = static_cast<uint16_t>(static_cast<int>(std::round(std::clamp(db, 0.0f, 20.0f) * 10.0f)) + 0x4B0);
    set_group_param(group, ch, gn_p, raw);
}

size_t Axios24State::peq_band_count(uint8_t group) {
    return (group == 3) ? 7 : 4;
}

bool Axios24State::eq_enabled(uint8_t group, size_t ch) const {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)lpf_t; (void)b0;
    return get_reg(map_reg(group, ch, eq_en)) != 0;
}

void Axios24State::set_eq_enabled(uint8_t group, size_t ch, bool en) {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)lpf_t; (void)b0;
    set_group_param(group, ch, eq_en, en ? 1 : 0);
}

float Axios24State::decode_freq_reg(uint16_t raw) {
    if ((raw & 0x8000u) != 0) {
        return static_cast<float>(raw & 0x7FFFu) / 10.0f;
    }
    return static_cast<float>(raw);
}

uint16_t Axios24State::encode_freq_reg(float freq_hz) {
    float f = std::clamp(freq_hz, 19.6f, 20600.0f);
    if (f < 100.0f) {
        return static_cast<uint16_t>(static_cast<uint16_t>(std::round(f * 10.0f)) | 0x8000u);
    }
    return static_cast<uint16_t>(std::round(f));
}

float Axios24State::hpf_freq_hz(uint8_t group, size_t ch) const {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)lpf_t; (void)b0;
    return std::clamp(decode_freq_reg(get_reg(map_reg(group, ch, hpf_f))), 19.6f, 20000.0f);
}

void Axios24State::set_hpf_freq_hz(uint8_t group, size_t ch, float freq_hz) {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)lpf_t; (void)b0;
    set_group_param(group, ch, hpf_f, encode_freq_reg(std::clamp(freq_hz, 19.6f, 20000.0f)));
}

std::pair<FilterFamily, FilterSlope> Axios24State::hpf_family_slope(uint8_t group, size_t ch) const {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_f; (void)lpf_t; (void)b0;
    return decode_hpf_lpf_id(get_reg(map_reg(group, ch, hpf_t)), false);
}

void Axios24State::set_hpf_family_slope(uint8_t group, size_t ch, FilterFamily fam, FilterSlope slope) {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_f; (void)lpf_t; (void)b0;
    set_group_param(group, ch, hpf_t, encode_hpf_lpf_id(fam, slope, false));
}

float Axios24State::lpf_freq_hz(uint8_t group, size_t ch) const {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)b0;
    return std::clamp(decode_freq_reg(get_reg(map_reg(group, ch, lpf_t + 1))), 19.7f, 20600.0f);
}

void Axios24State::set_lpf_freq_hz(uint8_t group, size_t ch, float freq_hz) {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)b0;
    set_group_param(group, ch, lpf_t + 1, encode_freq_reg(std::clamp(freq_hz, 19.7f, 20600.0f)));
}

std::pair<FilterFamily, FilterSlope> Axios24State::lpf_family_slope(uint8_t group, size_t ch) const {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)b0;
    return decode_hpf_lpf_id(get_reg(map_reg(group, ch, lpf_t)), true);
}

void Axios24State::set_lpf_family_slope(uint8_t group, size_t ch, FilterFamily fam, FilterSlope slope) {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)b0;
    set_group_param(group, ch, lpf_t, encode_hpf_lpf_id(fam, slope, true));
}

PeqBandData Axios24State::peq_band(uint8_t group, size_t ch, size_t band_idx) const {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, base] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)lpf_t;
    size_t b_off = base + band_idx * 4;
    PeqBandData d;
    d.mode = peq_mode_from_reg(get_reg(map_reg(group, ch, b_off)));
    d.freq_hz = std::clamp(decode_freq_reg(get_reg(map_reg(group, ch, b_off + 1))), 20.0f, 20000.0f);
    int gain_raw = static_cast<int>(get_reg(map_reg(group, ch, b_off + 2)));
    d.gain_db = std::clamp(static_cast<float>(gain_raw - 500) / 10.0f, -12.0f, 12.0f);
    float q_raw = static_cast<float>(get_reg(map_reg(group, ch, b_off + 3)));
    d.q = std::clamp(q_raw / 100.0f, 0.60f, 28.08f);
    return d;
}

void Axios24State::set_peq_band(uint8_t group, size_t ch, size_t band_idx, PeqBandData data) {
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, base] = eq_offsets(group);
    (void)eq_en; (void)hpf_en; (void)hpf_t; (void)hpf_f; (void)lpf_t;
    size_t b_off = base + band_idx * 4;
    set_group_param(group, ch, b_off, peq_mode_to_reg(data.mode));
    set_group_param(group, ch, b_off + 1, encode_freq_reg(std::clamp(data.freq_hz, 20.0f, 20000.0f)));
    int g_int = std::max(0, static_cast<int>(std::round(std::clamp(data.gain_db, -12.0f, 12.0f) * 10.0f)) + 500);
    set_group_param(group, ch, b_off + 2, static_cast<uint16_t>(g_int));
    uint16_t q_reg = static_cast<uint16_t>(std::round(std::clamp(data.q, 0.60f, 28.08f) * 100.0f));
    set_group_param(group, ch, b_off + 3, q_reg);
}

void Axios24State::reset_peq(uint8_t group, size_t ch) {
    set_hpf_freq_hz(group, ch, 19.6f);
    set_lpf_freq_hz(group, ch, 20600.0f);
    constexpr float default_freqs_4[4] = {100.0f, 400.0f, 1600.0f, 6300.0f};
    constexpr float default_freqs_7[7] = {63.0f, 150.0f, 400.0f, 1000.0f, 2500.0f, 6300.0f, 16000.0f};
    size_t count = peq_band_count(group);
    for (size_t b = 0; b < count; ++b) {
        float f = (count == 7) ? default_freqs_7[b] : default_freqs_4[b];
        set_peq_band(group, ch, b, {PeqBandMode::Peaking, f, 0.0f, 1.0f});
    }
}

float Axios24State::decode_fader_db(uint16_t raw) {
    int mag = static_cast<int>(raw & 0x3FFFu);
    if (mag == 0) return -120.0f;
    return std::clamp(static_cast<float>(mag - 0x4B0) / 10.0f, -120.0f, 10.0f);
}

uint16_t Axios24State::encode_fader_db(float db, float max_db) {
    if (db <= -119.5f) return 0;
    int v = std::max(0, static_cast<int>(std::round(std::clamp(db, -120.0f, max_db) * 10.0f)) + 0x4B0);
    return static_cast<uint16_t>(v);
}

float Axios24State::channel_fader_db(SelectedChannel sel) const {
    auto [group, ch] = sel.group_and_index();
    return decode_fader_db(get_reg(map_reg(group, ch, 0xEA)));
}

void Axios24State::set_channel_fader_db(SelectedChannel sel, float db) {
    auto [group, ch] = sel.group_and_index();
    set_group_param(group, ch, 0xEA, encode_fader_db(db, 10.0f));
}

bool Axios24State::channel_muted(SelectedChannel sel) const {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) {
        return get_reg(map_reg(4, ch, 0xD9)) != 0;
    }
    return get_reg(map_reg(group, ch, 0xEB)) == 0;
}

void Axios24State::set_single_channel_muted(SelectedChannel sel, bool muted) {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) {
        set_reg(map_reg(4, ch, 0xD9), muted ? 1 : 0);
        return;
    }
    uint16_t val = muted ? 0 : 1;
    set_reg(map_reg(group, ch, 0xEB), val);
    if (group == 1 && ch == 24) {
        set_reg(map_reg(1, 25, 0xEB), val);
    }
}

void Axios24State::set_channel_muted(SelectedChannel sel, bool muted) {
    set_single_channel_muted(sel, muted);
    auto [group, ch] = sel.group_and_index();
    if (group == 1 && ch < 24) {
        std::optional<size_t> stereo_partner;
        if (is_input_stereo_linked(ch)) {
            size_t p = ch ^ 1u;
            set_single_channel_muted(SelectedChannel::Input(p), muted);
            stereo_partner = p;
        }
        uint8_t custom_grp = custom_link_groups[ch];
        if (custom_grp != 0) {
            for (size_t other = 0; other < 24; ++other) {
                if (other != ch && (!stereo_partner || other != *stereo_partner) &&
                    custom_link_groups[other] == custom_grp) {
                    set_single_channel_muted(SelectedChannel::Input(other), muted);
                }
            }
        }
    } else if (group == 3 && ch < 10 && is_output_stereo_linked(ch)) {
        set_single_channel_muted(SelectedChannel::Output(ch ^ 1u), muted);
    }
}

void Axios24State::set_output_geq_enabled(size_t out_idx, bool en) {
    size_t idx = std::min<size_t>(out_idx, 9);
    output_geq_enabled[idx] = en;
    if (is_output_stereo_linked(idx)) {
        output_geq_enabled[std::min<size_t>(idx ^ 1u, 9)] = en;
    }
}

void Axios24State::set_output_geq_db(size_t out_idx, size_t band, float db) {
    size_t idx = std::min<size_t>(out_idx, 9);
    size_t b = std::min<size_t>(band, 30);
    float clamped = std::round(std::clamp(db, -12.0f, 12.0f) * 10.0f) / 10.0f;
    output_geq_db[idx][b] = clamped;
    if (is_output_stereo_linked(idx)) {
        output_geq_db[std::min<size_t>(idx ^ 1u, 9)][b] = clamped;
    }
}

void Axios24State::reset_output_geq(size_t out_idx) {
    size_t idx = std::min<size_t>(out_idx, 9);
    output_geq_db[idx].fill(0.0f);
    if (is_output_stereo_linked(idx)) {
        output_geq_db[std::min<size_t>(idx ^ 1u, 9)].fill(0.0f);
    }
}

bool Axios24State::channel_solo(SelectedChannel sel) const {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) return false;
    size_t reg = (group == 3 && ch == 8) ? 0xA00 : ((group == 3 && ch == 9) ? 0xA6E : map_reg(group, ch, 0xEC));
    uint16_t v = get_reg(reg);
    return (v & 0x3FFFu) != 0 && (v & 0x4000u) == 0;
}

void Axios24State::set_channel_solo(SelectedChannel sel, bool solo) {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) return;
    if (solo && !solo_mode_mix && (hw_link.mode.is_demo() || !firmware_is_duonn_rd(hw_link.firmware_layout))) {
        for (size_t i = 0; i < 25; ++i) {
            SelectedChannel other = SelectedChannel::Input(i);
            if (!(other == sel) && channel_solo(other)) set_channel_solo_raw(other, false);
        }
        for (size_t i = 0; i < 2; ++i) {
            SelectedChannel other = SelectedChannel::Fx(i);
            if (!(other == sel) && channel_solo(other)) set_channel_solo_raw(other, false);
        }
        for (size_t i = 0; i < 10; ++i) {
            SelectedChannel other = SelectedChannel::Output(i);
            if (!(other == sel) && channel_solo(other)) set_channel_solo_raw(other, false);
        }
    }
    set_channel_solo_raw(sel, solo);
}

void Axios24State::set_channel_solo_raw(SelectedChannel sel, bool solo) {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) return;
    uint16_t level = solo ? 0x04B0u : 0u;
    if (group == 3 && ch == 8) {
        uint16_t next = static_cast<uint16_t>((get_reg(0xA00) & 0xC000u) | level);
        set_reg(0xA00, next);
        set_reg(0xA01, 0);
    } else if (group == 3 && ch == 9) {
        uint16_t next = static_cast<uint16_t>((get_reg(0xA6E) & 0xC000u) | level);
        set_reg(0xA6E, next);
        set_reg(0xA6D, 0);
    } else {
        size_t reg = map_reg(group, ch, 0xEC);
        uint16_t next = static_cast<uint16_t>((get_reg(reg) & 0xC000u) | level);
        set_reg(reg, next);
        set_reg(reg + 1, next);
        if (group == 1 && ch == 24) {
            size_t reg2 = map_reg(1, 25, 0xEC);
            uint16_t next2 = static_cast<uint16_t>((get_reg(reg2) & 0xC000u) | level);
            set_reg(reg2, next2);
            set_reg(reg2 + 1, next2);
        }
    }
}

float Axios24State::input_aux_send_db(size_t ch, size_t aux_idx) const {
    return decode_fader_db(get_reg(map_reg(1, ch, 0x0D + std::min<size_t>(aux_idx, 7))));
}

void Axios24State::set_input_aux_send_db(size_t ch, size_t aux_idx, float db) {
    size_t param = 0x0D + std::min<size_t>(aux_idx, 7);
    size_t reg = map_reg(1, ch, param);
    uint16_t flags = static_cast<uint16_t>(get_reg(reg) & 0xC000u);
    uint16_t raw = static_cast<uint16_t>((encode_fader_db(db, 0.0f) & 0x3FFFu) | flags);
    set_group_param(1, ch, param, raw);
}

bool Axios24State::input_aux_pre_fader(size_t ch, size_t aux_idx) const {
    size_t reg = map_reg(1, ch, 0x0D + std::min<size_t>(aux_idx, 7));
    return ((get_reg(reg) >> 15) & 1u) != 0;
}

void Axios24State::set_input_aux_pre_fader(size_t ch, size_t aux_idx, bool pre) {
    size_t param = 0x0D + std::min<size_t>(aux_idx, 7);
    size_t reg = map_reg(1, ch, param);
    uint16_t cur = get_reg(reg);
    uint16_t next = pre ? static_cast<uint16_t>(cur | 0x8000u) : static_cast<uint16_t>(cur & ~0x8000u);
    set_group_param(1, ch, param, next);
}

float Axios24State::input_fx_send_db(size_t ch, size_t fx_idx) const {
    return decode_fader_db(get_reg(map_reg(1, ch, 0x19 + std::min<size_t>(fx_idx, 1))));
}

void Axios24State::set_input_fx_send_db(size_t ch, size_t fx_idx, float db) {
    size_t param = 0x19 + std::min<size_t>(fx_idx, 1);
    uint16_t flags = static_cast<uint16_t>(get_reg(map_reg(1, ch, param)) & 0xC000u);
    uint16_t raw = static_cast<uint16_t>((encode_fader_db(db, 0.0f) & 0x3FFFu) | flags);
    set_group_param(1, ch, param, raw);
}

bool Axios24State::input_to_main_lr(size_t ch) const {
    uint16_t l = static_cast<uint16_t>(get_reg(map_reg(1, ch, 0x15)) & 0x3FFFu);
    uint16_t r = static_cast<uint16_t>(get_reg(map_reg(1, ch, 0x16)) & 0x3FFFu);
    return l != 0 || r != 0;
}

void Axios24State::set_input_to_main_lr(size_t ch, bool on) {
    uint16_t fl_l = static_cast<uint16_t>(get_reg(map_reg(1, ch, 0x15)) & 0xE000u);
    uint16_t fl_r = static_cast<uint16_t>(get_reg(map_reg(1, ch, 0x16)) & 0xE000u);
    uint16_t level = on ? 0x04B0u : 0u;
    set_group_param(1, ch, 0x15, static_cast<uint16_t>(fl_l | level));
    set_group_param(1, ch, 0x16, static_cast<uint16_t>(fl_r | level));
}

bool Axios24State::output_phase_invert(size_t ch) const {
    return get_reg(map_reg(3, ch, 0x3F)) == 0;
}

void Axios24State::set_output_phase_invert(size_t ch, bool inv) {
    set_group_param(3, ch, 0x3F, inv ? 0 : 1);
}

float Axios24State::output_delay_ms(size_t ch) const {
    return std::clamp(static_cast<float>(get_reg(map_reg(3, ch, 0x43))) / 10.0f, 0.0f, 40.0f);
}

void Axios24State::set_output_delay_ms(size_t ch, float ms) {
    uint16_t raw = static_cast<uint16_t>(std::round(std::clamp(ms, 0.0f, 40.0f) * 10.0f));
    set_group_param(3, ch, 0x43, raw);
}

uint16_t Axios24State::fx_algo_id(size_t fx_idx) const {
    uint16_t raw = get_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xD3));
    return (fx_idx == 0) ? std::clamp<uint16_t>(raw, 1, 16) : std::clamp<uint16_t>(raw, 17, 32);
}

void Axios24State::set_fx_algo_id(size_t fx_idx, uint16_t algo_1based) {
    uint16_t clamped = (fx_idx == 0)
        ? std::clamp<uint16_t>(algo_1based, 1, 16)
        : std::clamp<uint16_t>(algo_1based, 17, 32);
    set_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xD3), clamped);
}

uint16_t Axios24State::fx_param1(size_t fx_idx) const {
    return get_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xD4));
}

void Axios24State::set_fx_param1(size_t fx_idx, uint16_t val) {
    uint16_t algo = fx_algo_id(fx_idx);
    uint16_t max_v = FX_ALGORITHMS[algo - 1].param1_max;
    set_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xD4), std::min<uint16_t>(val, max_v));
}

uint16_t Axios24State::fx_param2(size_t fx_idx) const {
    return std::min<uint16_t>(get_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xD5)), 100);
}

void Axios24State::set_fx_param2(size_t fx_idx, uint16_t val) {
    set_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xD5), std::min<uint16_t>(val, 100));
}

float Axios24State::fx_aux_send_db(size_t fx_idx, size_t aux_idx) const {
    return decode_fader_db(get_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xAD + std::min<size_t>(aux_idx, 7))));
}

void Axios24State::set_fx_aux_send_db(size_t fx_idx, size_t aux_idx, float db) {
    set_reg(map_reg(2, std::min<size_t>(fx_idx, 1), 0xAD + std::min<size_t>(aux_idx, 7)), encode_fader_db(db, 0.0f));
}

bool Axios24State::is_in_dca_group(size_t dca_idx, size_t flat_ch) const {
    size_t base = map_reg(4, std::min<size_t>(dca_idx, 3), 0xDD);
    uint16_t word = get_reg(base + (flat_ch >> 4));
    return ((word >> (flat_ch & 0xFu)) & 1u) != 0;
}

void Axios24State::set_in_dca_group(size_t dca_idx, size_t flat_ch, bool member) {
    size_t base = map_reg(4, std::min<size_t>(dca_idx, 3), 0xDD);
    size_t reg = base + (flat_ch >> 4);
    uint16_t cur = get_reg(reg);
    uint16_t bit = static_cast<uint16_t>(1u << (flat_ch & 0xFu));
    set_reg(reg, member ? static_cast<uint16_t>(cur | bit) : static_cast<uint16_t>(cur & ~bit));
}

void Axios24State::clear_dca_group(size_t dca_idx) {
    for (size_t flat_ch = 0; flat_ch < 38; ++flat_ch) {
        set_in_dca_group(dca_idx, flat_ch, false);
    }
    toast("DCA " + std::to_string(dca_idx + 1) + " limpo!");
}

void Axios24State::tap_tempo_hit(size_t fx_idx) {
    double now = sim_time;
    double dt = now - tap_last_time;
    tap_last_time = now;
    if (dt >= 0.25 && dt <= 2.0) {
        float bpm = std::clamp(60.0f / static_cast<float>(dt), 40.0f, 240.0f);
        tap_tempo_bpm = std::round(bpm * 10.0f) / 10.0f;
    }
    apply_tap_tempo_to_fx(fx_idx);
}

void Axios24State::apply_tap_tempo_to_fx(size_t fx_idx) {
    float mult = 1.0f;
    switch (tap_subdivision) {
        case 1: mult = 0.5f; break;
        case 2: mult = 0.75f; break;
        case 3: mult = 0.25f; break;
        default: mult = 1.0f; break;
    }
    float delay_ms = (60000.0f / std::max(40.0f, tap_tempo_bpm)) * mult;
    uint16_t val = static_cast<uint16_t>(std::clamp(std::round(delay_ms), 10.0f, 1000.0f));
    set_fx_param1(fx_idx, val);
    char buf[96];
    std::snprintf(buf, sizeof(buf), "Tap Tempo FX%zu: %.1f BPM (%.0f ms)", fx_idx + 1, tap_tempo_bpm, delay_ms);
    toast(buf);
}

void Axios24State::run_afs2_feedback_hunt() {
    float peak_hz = std::clamp(rta_peak_freq_hz, 60.0f, 16000.0f);
    auto [grp, ch] = selected_channel.group_and_index();
    if (grp == 1 || grp == 3) {
        set_eq_enabled(grp, ch, true);
        size_t band = (grp == 1) ? 3 : 6;
        PeqBandData b = peq_band(grp, ch, band);
        b.mode = PeqBandMode::Peaking;
        b.freq_hz = peak_hz;
        b.gain_db = -9.0f;
        b.q = 18.0f;
        set_peq_band(grp, ch, band, b);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "AFS2 Notch aplicado em %.0f Hz (-9 dB, Q=18)", peak_hz);
        toast(buf);
    }
}

void Axios24State::toggle_virtual_soundcheck() {
    virtual_soundcheck = !virtual_soundcheck;
    if (virtual_soundcheck) {
        set_input_to_main_lr(24, true);
        set_channel_muted(SelectedChannel::Input(24), false);
    }
    toast(virtual_soundcheck
          ? "Virtual Soundcheck ATIVO: Retorno USB 16x16 habilitado para passagem de som!"
          : "Virtual Soundcheck DESATIVADO: Entradas em modo ao vivo XLR/P10");
}

void Axios24State::adjust_more_me_band(float delta_db) {
    size_t aux = std::min<size_t>(more_me_aux, 7);
    size_t my_ch = std::min<size_t>(more_me_channel, 24);
    for (size_t ch = 0; ch < 24; ++ch) {
        if (ch != my_ch) {
            float cur = input_aux_send_db(ch, aux);
            if (cur > -115.0f) {
                set_input_aux_send_db(ch, aux, std::clamp(cur + delta_db, -120.0f, 0.0f));
            }
        }
    }
}

bool Axios24State::is_in_mute_group(size_t mg_idx, size_t flat_ch) const {
    size_t base = map_reg(5, std::min<size_t>(mg_idx, 3), 0xE3);
    uint16_t word = get_reg(base + (flat_ch >> 4));
    return ((word >> (flat_ch & 0xFu)) & 1u) != 0;
}

void Axios24State::set_in_mute_group(size_t mg_idx, size_t flat_ch, bool member) {
    size_t base = map_reg(5, std::min<size_t>(mg_idx, 3), 0xE3);
    size_t reg = base + (flat_ch >> 4);
    uint16_t cur = get_reg(reg);
    uint16_t bit = static_cast<uint16_t>(1u << (flat_ch & 0xFu));
    set_reg(reg, member ? static_cast<uint16_t>(cur | bit) : static_cast<uint16_t>(cur & ~bit));
}

bool Axios24State::mute_group_active(size_t mg_idx) const {
    return get_reg(map_reg(5, std::min<size_t>(mg_idx, 3), 0xE2)) != 0;
}

void Axios24State::set_mute_group_active(size_t mg_idx, bool active) {
    size_t mg = std::min<size_t>(mg_idx, 3);
    set_reg(map_reg(5, mg, 0xE2), active ? 1 : 0);
    for (size_t flat_ch = 0; flat_ch < 38; ++flat_ch) {
        if (is_in_mute_group(mg, flat_ch)) {
            set_channel_muted(SelectedChannel::from_flat_id(flat_ch), active);
        }
    }
}

bool Axios24State::is_in_phantom_group(size_t pg_idx, size_t ch) const {
    if (ch >= 24) return false;
    size_t base = map_reg(6, std::min<size_t>(pg_idx, 3), 0xE8);
    uint16_t word = get_reg(base + (ch >> 4));
    return ((word >> (ch & 0xFu)) & 1u) != 0;
}

void Axios24State::set_in_phantom_group(size_t pg_idx, size_t ch, bool member) {
    if (ch >= 24) return;
    size_t base = map_reg(6, std::min<size_t>(pg_idx, 3), 0xE8);
    size_t reg = base + (ch >> 4);
    uint16_t cur = get_reg(reg);
    uint16_t bit = static_cast<uint16_t>(1u << (ch & 0xFu));
    set_reg(reg, member ? static_cast<uint16_t>(cur | bit) : static_cast<uint16_t>(cur & ~bit));
}

bool Axios24State::phantom_group_active(size_t pg_idx) const {
    return get_reg(map_reg(6, std::min<size_t>(pg_idx, 3), 0xE7)) != 0;
}

void Axios24State::set_phantom_group_active(size_t pg_idx, bool active) {
    size_t pg = std::min<size_t>(pg_idx, 3);
    set_reg(map_reg(6, pg, 0xE7), active ? 1 : 0);
    for (size_t ch = 0; ch < 24; ++ch) {
        if (is_in_phantom_group(pg, ch)) {
            set_input_phantom_48v(ch, active);
        }
    }
}

float Axios24State::phones_level_db() const {
    return decode_fader_db(get_reg(0xACF));
}

void Axios24State::set_phones_level_db(float db) {
    set_reg(0xACF, encode_fader_db(db, 0.0f));
}

bool Axios24State::signal_gen_enabled() const {
    return get_reg(0xAD1) != 0;
}

void Axios24State::set_signal_gen_enabled(bool en) {
    set_reg(0xAD1, en ? 1 : 0);
}

uint16_t Axios24State::signal_gen_type() const {
    return std::clamp<uint16_t>(get_reg(0xAD2), 1, 3);
}

void Axios24State::set_signal_gen_type(uint16_t t) {
    set_reg(0xAD2, std::clamp<uint16_t>(t, 1, 3));
}

float Axios24State::signal_gen_freq_hz() const {
    return std::clamp(decode_freq_reg(get_reg(0xAD3)), 20.0f, 20000.0f);
}

void Axios24State::set_signal_gen_freq_hz(float freq_hz) {
    set_reg(0xAD3, encode_freq_reg(std::clamp(freq_hz, 20.0f, 20000.0f)));
}

float Axios24State::signal_gen_level_db() const {
    return decode_fader_db(get_reg(0xAD4));
}

void Axios24State::set_signal_gen_level_db(float db) {
    set_reg(0xAD4, encode_fader_db(db, 0.0f));
}

bool Axios24State::signal_gen_dest(size_t out_idx) const {
    return get_reg(0xAD5 + std::min<size_t>(out_idx, 9)) != 0;
}

void Axios24State::set_signal_gen_dest(size_t out_idx, bool on) {
    set_reg(0xAD5 + std::min<size_t>(out_idx, 9), on ? 1 : 0);
}

void Axios24State::push_undo(std::string desc) {
    if (undo_stack.size() >= 25) {
        undo_stack.erase(undo_stack.begin());
    }
    undo_stack.emplace_back(regs, std::move(desc));
}

void Axios24State::undo() {
    if (!undo_stack.empty()) {
        auto [prev_regs, desc] = std::move(undo_stack.back());
        undo_stack.pop_back();
        regs = prev_regs;
        scenes[active_scene_idx] = prev_regs;
        save_preset_bin(preset_bin_path, scenes);
        if (!hw_link.mode.is_demo()) {
            hw_link.sync_all_registers(regs);
        }
        toast("Desfeito: " + desc);
    } else {
        toast("Nada para desfazer.");
    }
}

void Axios24State::save_auto_backup() const {
    save_preset_bin("preset_backup.bin", scenes);
}

void Axios24State::recall_scene(size_t idx) {
    if (idx >= 16) return;
    push_undo("Troca para Cena " + std::to_string(idx + 1));
    save_auto_backup();
    auto prev_regs = regs;
    active_scene_idx = idx;
    regs = scenes[idx];

    for (size_t flat_id = 0; flat_id < 42; ++flat_id) {
        if (recall_safe_channels[flat_id]) {
            auto sel = SelectedChannel::from_flat_id(flat_id);
            auto [grp, ch] = sel.group_and_index();
            size_t p_start = (grp == 2) ? 0xAB : 0;
            size_t p_end = (grp == 1) ? 0x3E : ((grp == 2) ? 0xD8 : ((grp == 3) ? 0x6D : 9));
            for (size_t p = p_start; p < p_end; ++p) {
                size_t r = map_reg(grp, ch, p);
                if (r < NUM_REGS) regs[r] = prev_regs[r];
            }
        }
    }

    hw_link.send_frame(build_scene_op_frame(static_cast<uint8_t>(idx + 1), false));
    hw_link.read_all_registers();

    size_t safe_cnt = 0;
    for (bool s : recall_safe_channels) if (s) ++safe_cnt;
    if (safe_cnt > 0) {
        toast("Cena " + std::to_string(idx + 1) + " (" + scene_names[idx] + ") carregada (" +
              std::to_string(safe_cnt) + " canal(is) em Recall Safe mantidos)!");
    } else {
        toast("Cena " + std::to_string(idx + 1) + " (" + scene_names[idx] + ") carregada!");
    }
}

void Axios24State::save_scene(size_t idx) {
    if (idx >= 16) return;
    active_scene_idx = idx;
    scenes[idx] = regs;
    save_preset_bin(preset_bin_path, scenes);
    uint8_t slot = static_cast<uint8_t>(idx + 1);
    std::vector<uint8_t> p10;
    p10.push_back(slot);
    p10.insert(p10.end(), scene_names[idx].begin(), scene_names[idx].end());
    hw_link.send_frame(build_frame(0x10, p10));
    hw_link.send_frame(build_scene_op_frame(slot, true));
    toast("Cena " + std::to_string(idx + 1) + " (" + scene_names[idx] + ") salva na mesa e em preset.bin!");
}

void Axios24State::reset_scene_to_default(size_t idx) {
    if (idx >= 16) return;
    push_undo("Reset Cena " + std::to_string(idx + 1));
    save_auto_backup();
    scenes[idx] = DEFAULT_REGS;
    if (active_scene_idx == idx) {
        regs = DEFAULT_REGS;
    }
    save_preset_bin(preset_bin_path, scenes);
    toast("Cena " + std::to_string(idx + 1) + " restaurada para o padrão de fábrica!");
}

void Axios24State::export_scn_file(const std::string& path) {
    size_t idx = active_scene_idx;
    auto bytes = encode_official_scn(idx + 1, scene_names[idx], channel_names, regs, hw_link.firmware_layout);
    if (write_binary_file_utf8(path, bytes)) {
        toast("Cena exportada (.scn oficial): " + path);
    } else {
        toast("Erro ao salvar arquivo .scn");
    }
}

void Axios24State::import_scn_file(const std::string& path) {
    std::vector<uint8_t> bytes;
    if (!read_binary_file_utf8(path, bytes)) {
        toast("Erro ao ler arquivo: " + path);
        return;
    }

    if (auto scn = decode_official_scn(bytes)) {
        push_undo("Importar " + scn->name);
        save_auto_backup();
        regs = scn->regs;
        for (const auto& [er, ev] : scn->ext_regs) {
            ext_regs[er] = ev;
        }
        size_t idx = active_scene_idx;
        scenes[idx] = scn->regs;
        std::string nm_trim = trim_ini(scn->name);
        if (!nm_trim.empty()) {
            scene_names[idx] = nm_trim;
        }
        for (size_t i = 0; i < std::min<size_t>(scn->text.size(), 60); ++i) {
            std::string trimmed = trim_ini(scn->text[i]);
            if (!trimmed.empty()) {
                channel_names[i] = trimmed;
            } else if (i < 24) {
                channel_names[i] = "CH" + std::to_string(i + 1);
            }
        }
        save_preset_bin(preset_bin_path, scenes);
        if (!hw_link.mode.is_demo()) hw_link.sync_all_registers(regs);
        toast("Cena '" + scn->name + "' importada com sucesso!");
    } else if (auto blk = decode_scene_block(bytes.data(), bytes.size())) {
        regs = *blk;
        scenes[active_scene_idx] = *blk;
        save_preset_bin(preset_bin_path, scenes);
        if (!hw_link.mode.is_demo()) hw_link.sync_all_registers(regs);
        toast("Cena importada (bloco): " + path);
    } else {
        toast("Erro: arquivo .scn inválido ou corrompido!");
    }
}

void Axios24State::paste_channel_from(SelectedChannel src, SelectedChannel dst) {
    push_undo("Colar canal em " + channel_name(dst));
    if (src.kind == SelectedKind::Input && dst.kind == SelectedKind::Input && src.idx < 24 && dst.idx < 24) {
        for (size_t p = 0; p < 0x3E; ++p) {
            uint16_t v = get_reg(map_reg(1, src.idx, p));
            set_group_param(1, dst.idx, p, v);
        }
        toast("Copiado CH" + std::to_string(src.idx + 1) + " -> CH" + std::to_string(dst.idx + 1) + "!");
    } else if (src.kind == SelectedKind::Output && dst.kind == SelectedKind::Output) {
        for (size_t p = 0x3E; p < 0x7C; ++p) {
            uint16_t v = get_reg(map_reg(3, src.idx, p));
            set_group_param(3, dst.idx, p, v);
        }
        output_geq_db[dst.idx] = output_geq_db[src.idx];
        toast("Configurações de saída coladas!");
    } else {
        toast("Copie apenas entre canais do mesmo tipo (Entrada->Entrada ou Saída->Saída).");
    }
}

void Axios24State::apply_dynamics_preset(SelectedChannel sel, size_t preset_idx) {
    push_undo("Preset Dinâmica");
    auto [group, ch] = sel.group_and_index();
    uint8_t c_grp = (group == 3) ? 3 : 1;
    size_t c_ch = (group == 3) ? ch : std::min<size_t>(ch, 25);
    switch (preset_idx) {
        case 0:
            if (c_grp == 1) {
                set_input_gate_enabled(c_ch, true);
                set_input_gate_threshold_db(c_ch, -48.0f);
                set_input_gate_attack_ms(c_ch, 5.0f);
                set_input_gate_release_ms(c_ch, 180.0f);
            }
            set_comp_enabled(c_grp, c_ch, true);
            set_comp_threshold_db(c_grp, c_ch, -18.0f);
            set_comp_ratio(c_grp, c_ch, 3.0f);
            set_comp_attack_ms(c_grp, c_ch, 12.0f);
            set_comp_release_ms(c_grp, c_ch, 140.0f);
            toast("Dinâmica: Voz Suave aplicada!");
            break;
        case 1:
            if (c_grp == 1) {
                set_input_gate_enabled(c_ch, true);
                set_input_gate_threshold_db(c_ch, -34.0f);
                set_input_gate_attack_ms(c_ch, 3.0f);
                set_input_gate_release_ms(c_ch, 90.0f);
            }
            set_comp_enabled(c_grp, c_ch, true);
            set_comp_threshold_db(c_grp, c_ch, -16.0f);
            set_comp_ratio(c_grp, c_ch, 4.5f);
            set_comp_attack_ms(c_grp, c_ch, 15.0f);
            set_comp_release_ms(c_grp, c_ch, 80.0f);
            toast("Dinâmica: Bumbo Seco aplicada!");
            break;
        case 2:
            if (c_grp == 1) {
                set_input_gate_enabled(c_ch, true);
                set_input_gate_threshold_db(c_ch, -52.0f);
                set_input_gate_attack_ms(c_ch, 8.0f);
                set_input_gate_release_ms(c_ch, 240.0f);
            }
            set_comp_enabled(c_grp, c_ch, true);
            set_comp_threshold_db(c_grp, c_ch, -22.0f);
            set_comp_ratio(c_grp, c_ch, 4.0f);
            set_comp_attack_ms(c_grp, c_ch, 6.0f);
            set_comp_release_ms(c_grp, c_ch, 160.0f);
            toast("Dinâmica: Locução / Pastor aplicada!");
            break;
        default:
            if (c_grp == 1) set_input_gate_enabled(c_ch, false);
            set_comp_enabled(c_grp, c_ch, false);
            toast("Dinâmica em Bypass!");
            break;
    }
}

void Axios24State::reconnect_last_hardware() {
    auto mode = hw_link.mode;
    hw_link.connect(mode);
    last_net_rx_time = sim_time;
    net_link_lost = false;
    toast("Reconectando à mesa...");
}

void Axios24State::clear_all_clips() {
    channel_clip_hold.fill(false);
}

void Axios24State::set_media_source(MediaSource src) {
    media.source = src;
    if (!hw_link.mode.is_demo()) {
        hw_link.send_frame(build_media_source_frame(static_cast<uint8_t>(src)));
    }
    toast(std::string("Fonte Digital selecionada: ") + media_source_label(src) + " (canal DIGI)");
}

bool Axios24State::is_ab_b_active(SelectedChannel sel) const {
    size_t id = sel.flat_id();
    return id < ab_slots.size() && ab_slots[id].has_value() && ab_slots[id]->is_b;
}

void Axios24State::toggle_ab_compare(SelectedChannel sel) {
    size_t id = sel.flat_id();
    if (id >= ab_slots.size()) return;
    auto reg_ids = channel_eq_dyn_regs(sel);
    if (reg_ids.empty()) return;
    std::vector<std::pair<size_t, uint16_t>> current;
    current.reserve(reg_ids.size());
    for (size_t r : reg_ids) current.emplace_back(r, get_reg(r));

    if (!ab_slots[id].has_value()) {
        ab_slots[id] = AbSlot{current, current, true};
        toast("Comparação A/B: Editando B em " + channel_name(sel) + " (A salvo)");
    } else {
        AbSlot slot = std::move(*ab_slots[id]);
        if (slot.is_b) {
            slot.slot_b = std::move(current);
            for (const auto& [r, v] : slot.slot_a) set_reg(r, v);
            slot.is_b = false;
            ab_slots[id] = std::move(slot);
            toast("A/B: Ouvindo [A] (Original) em " + channel_name(sel));
        } else {
            slot.slot_a = std::move(current);
            for (const auto& [r, v] : slot.slot_b) set_reg(r, v);
            slot.is_b = true;
            ab_slots[id] = std::move(slot);
            toast("A/B: Ouvindo [B] (Editado) em " + channel_name(sel));
        }
    }
}

void Axios24State::copy_a_to_b(SelectedChannel sel) {
    size_t id = sel.flat_id();
    if (id >= ab_slots.size()) return;
    auto reg_ids = channel_eq_dyn_regs(sel);
    if (reg_ids.empty()) return;
    std::vector<std::pair<size_t, uint16_t>> current;
    current.reserve(reg_ids.size());
    for (size_t r : reg_ids) current.emplace_back(r, get_reg(r));
    ab_slots[id] = AbSlot{current, current, false};
    toast("A/B sincronizado em " + channel_name(sel) + " (A = B)");
}

bool Axios24State::is_hpf_active(SelectedChannel sel) const {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) return false;
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_t; (void)hpf_f; (void)lpf_t; (void)b0;
    return eq_enabled(group, ch) && get_reg(map_reg(group, ch, hpf_en)) != 0 && hpf_freq_hz(group, ch) >= 45.0f;
}

void Axios24State::toggle_quick_hpf_100hz(SelectedChannel sel) {
    auto [group, ch] = sel.group_and_index();
    if (group == 4) return;
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(group);
    (void)eq_en; (void)hpf_t; (void)hpf_f; (void)lpf_t; (void)b0;
    if (is_hpf_active(sel)) {
        set_group_param(group, ch, hpf_en, 0);
        set_hpf_freq_hz(group, ch, 20.0f);
        toast("HPF desligado em " + channel_name(sel));
    } else {
        set_eq_enabled(group, ch, true);
        set_group_param(group, ch, hpf_en, 1);
        set_hpf_family_slope(group, ch, FilterFamily::Butterworth, FilterSlope::Slope18dB);
        set_hpf_freq_hz(group, ch, 100.0f);
        toast("HPF 100 Hz (18dB/oct) ativo em " + channel_name(sel) + "!");
    }
}

void Axios24State::clean_fx_return_eq(size_t fx_idx) {
    size_t fx = std::min<size_t>(fx_idx, 1);
    auto [eq_en, hpf_en, hpf_t, hpf_f, lpf_t, b0] = eq_offsets(2);
    (void)eq_en; (void)hpf_t; (void)hpf_f; (void)lpf_t; (void)b0;
    set_eq_enabled(2, fx, true);
    set_group_param(2, fx, hpf_en, 1);
    set_hpf_family_slope(2, fx, FilterFamily::Butterworth, FilterSlope::Slope18dB);
    set_hpf_freq_hz(2, fx, 180.0f);
    set_lpf_family_slope(2, fx, FilterFamily::Butterworth, FilterSlope::Slope12dB);
    set_lpf_freq_hz(2, fx, 7000.0f);
    toast("Volta FX" + std::to_string(fx + 1) + " limpa: HPF 180 Hz + LPF 7.0 kHz aplicados!");
}

void Axios24State::load_multitrack_files(const std::vector<std::string>& paths) {
    size_t count = 0;
    std::string err;
    if (multitrack.load_wav_paths(paths, count, err)) {
        if (multitrack_auto_name) {
            std::vector<LoadedTrack> tracks;
            {
                std::lock_guard<std::mutex> lk(multitrack.shared->tracks_mtx);
                tracks = multitrack.shared->tracks;
            }
            for (const auto& tr : tracks) {
                if (tr.channel_idx < 24) {
                    set_channel_name(SelectedChannel::Input(tr.channel_idx), tr.name);
                }
            }
        }
        toast("Multitrack carregado: " + std::to_string(count) + " faixas prontas para mixar!");
    } else {
        toast(err);
    }
}

void Axios24State::sync_multitrack_dsp() {
    ConsoleDspSnapshot snap;
    auto [eq_en1, hpf_en1, hpf_t1, hpf_f1, lpf_t1, b01] = eq_offsets(1);
    (void)eq_en1; (void)hpf_t1; (void)hpf_f1; (void)lpf_t1; (void)b01;

    for (size_t ch = 0; ch < MT_MAX_CHANNELS; ++ch) {
        SelectedChannel sel = SelectedChannel::Input(ch);
        auto [hpf_fam, hpf_slp] = hpf_family_slope(1, ch);
        auto [lpf_fam, lpf_slp] = lpf_family_slope(1, ch);
        auto& p = snap.channels[ch];
        p.gain_db = input_preamp_gain_db(ch);
        p.fader_db = channel_fader_db(sel);
        p.muted = channel_muted(sel);
        p.solo = channel_solo(sel);
        p.pan = input_pan(ch);
        p.phase_invert = input_phase_invert(ch);
        p.to_main_lr = input_to_main_lr(ch);
        p.gate_enabled = input_gate_enabled(ch);
        p.gate_threshold_db = input_gate_threshold_db(ch);
        p.comp_enabled = comp_enabled(1, ch);
        p.comp_threshold_db = comp_threshold_db(1, ch);
        p.comp_ratio = comp_ratio(1, ch);
        p.comp_gain_db = comp_gain_db(1, ch);
        p.eq_enabled = eq_enabled(1, ch);
        p.hpf_enabled = get_reg(map_reg(1, ch, hpf_en1)) != 0;
        p.hpf_freq = hpf_freq_hz(1, ch);
        p.hpf_family = hpf_fam;
        p.hpf_slope = hpf_slp;
        p.lpf_enabled = lpf_freq_hz(1, ch) < 19900.0f;
        p.lpf_freq = lpf_freq_hz(1, ch);
        p.lpf_family = lpf_fam;
        p.lpf_slope = lpf_slp;
        p.peq_count = 4;
        p.is_output = false;
        for (size_t b_i = 0; b_i < 4; ++b_i) {
            auto b = peq_band(1, ch, b_i);
            p.peq[b_i] = {b.mode, b.freq_hz, b.gain_db, b.q};
        }
    }

    auto build_out = [&](size_t out_ch) {
        auto [eq_en3, hpf_en3, hpf_t3, hpf_f3, lpf_t3, b03] = eq_offsets(3);
        (void)eq_en3; (void)hpf_t3; (void)hpf_f3; (void)lpf_t3; (void)b03;
        auto [hpf_fam, hpf_slp] = hpf_family_slope(3, out_ch);
        auto [lpf_fam, lpf_slp] = lpf_family_slope(3, out_ch);
        ChannelDspParams p;
        p.is_output = true;
        p.peq_count = 7;
        p.comp_enabled = comp_enabled(3, out_ch);
        p.comp_threshold_db = comp_threshold_db(3, out_ch);
        p.comp_ratio = comp_ratio(3, out_ch);
        p.comp_gain_db = comp_gain_db(3, out_ch);
        p.eq_enabled = eq_enabled(3, out_ch);
        p.hpf_enabled = get_reg(map_reg(3, out_ch, hpf_en3)) != 0;
        p.hpf_freq = hpf_freq_hz(3, out_ch);
        p.hpf_family = hpf_fam;
        p.hpf_slope = hpf_slp;
        p.lpf_enabled = lpf_freq_hz(3, out_ch) < 19900.0f;
        p.lpf_freq = lpf_freq_hz(3, out_ch);
        p.lpf_family = lpf_fam;
        p.lpf_slope = lpf_slp;
        for (size_t b_i = 0; b_i < 7; ++b_i) {
            auto b = peq_band(3, out_ch, b_i);
            p.peq[b_i] = {b.mode, b.freq_hz, b.gain_db, b.q};
        }
        return p;
    };

    snap.main_l = build_out(8);
    snap.main_r = build_out(9);
    snap.main_l_db = channel_fader_db(SelectedChannel::Output(8));
    snap.main_r_db = channel_fader_db(SelectedChannel::Output(9));
    snap.main_l_muted = channel_muted(SelectedChannel::Output(8));
    snap.main_r_muted = channel_muted(SelectedChannel::Output(9));
    {
        std::lock_guard<std::mutex> lk(multitrack.shared->snap_mtx);
        multitrack.shared->snapshot = snap;
    }
}

void Axios24State::save_user_prefs() const {
    std::ostringstream oss;
    oss << "DARK_THEME=" << (dark_theme ? 1 : 0) << "\n";
    oss << "AUTOMIX_ON=" << (automix_enabled ? 1 : 0) << "\n";
    oss << "FW_LAYOUT="
        << (hw_link.firmware_layout == FirmwareLayout::Legacy
                ? "LEGACY"
                : (hw_link.firmware_layout == FirmwareLayout::DuonnRd103 ? "DUONN_RD" : "AX24E"))
        << "\n";
    for (size_t i = 0; i < 60; ++i) {
        if (!channel_names[i].empty()) {
            std::string clean = channel_names[i];
            for (char& c : clean) {
                if (c == '\n' || c == '\r') c = ' ';
            }
            oss << "NAME_" << i << "=" << clean << "\n";
        }
        oss << "COLOR_" << i << "=" << static_cast<unsigned>(channel_colors[i]) << "\n";
    }
    for (size_t i = 0; i < 24; ++i) {
        if (custom_link_groups[i] != 0) {
            oss << "LINK_" << i << "=" << static_cast<unsigned>(custom_link_groups[i]) << "\n";
        }
        if (automix_channels[i]) {
            oss << "AUTOMIX_CH_" << i << "=1\n";
        }
    }
    for (size_t i = 0; i < 42; ++i) {
        if (recall_safe_channels[i]) {
            oss << "SAFE_" << i << "=1\n";
        }
    }
    for (const auto& b : midi.bindings) {
        oss << "MIDI=" << static_cast<unsigned>(b.channel) << ","
            << (b.is_note ? 1 : 0) << ","
            << static_cast<unsigned>(b.number) << ","
            << b.target_flat_id << ","
            << (b.is_mute ? 1 : 0) << "\n";
    }
    std::ofstream ofs("axios24_prefs.ini", std::ios::binary | std::ios::trunc);
    if (ofs) {
        std::string txt = oss.str();
        ofs.write(txt.data(), static_cast<std::streamsize>(txt.size()));
    }
}

void Axios24State::load_user_prefs() {
    std::ifstream ifs("axios24_prefs.ini");
    if (!ifs) return;
    std::string line;
    while (std::getline(ifs, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim_ini(line.substr(0, eq));
        std::string v = trim_ini(line.substr(eq + 1));

        if (k == "DARK_THEME") {
            dark_theme = (v != "0");
        } else if (k == "AUTOMIX_ON") {
            automix_enabled = (v == "1");
        } else if (k == "FW_LAYOUT") {
            std::string up = v;
            for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            hw_link.firmware_layout = (up == "LEGACY")
                ? FirmwareLayout::Legacy
                : ((up == "DUONN_RD") ? FirmwareLayout::DuonnRd103 : FirmwareLayout::Ax24e2511);
        } else if (k.rfind("NAME_", 0) == 0) {
            int idx = std::atoi(k.c_str() + 5);
            if (idx >= 0 && idx < 60 && !v.empty()) channel_names[idx] = v;
        } else if (k.rfind("COLOR_", 0) == 0) {
            int idx = std::atoi(k.c_str() + 6);
            int c = std::atoi(v.c_str());
            if (idx >= 0 && idx < 60 && c >= 0) channel_colors[idx] = static_cast<uint8_t>(c % 32);
        } else if (k.rfind("LINK_", 0) == 0) {
            int idx = std::atoi(k.c_str() + 5);
            int g = std::atoi(v.c_str());
            if (idx >= 0 && idx < 24 && g >= 0) custom_link_groups[idx] = static_cast<uint8_t>(std::min(g, 4));
        } else if (k.rfind("AUTOMIX_CH_", 0) == 0) {
            int idx = std::atoi(k.c_str() + 11);
            if (idx >= 0 && idx < 24) automix_channels[idx] = (v == "1");
        } else if (k.rfind("SAFE_", 0) == 0) {
            int idx = std::atoi(k.c_str() + 5);
            if (idx >= 0 && idx < 42) recall_safe_channels[idx] = (v == "1");
        } else if (k == "MIDI") {
            unsigned ch = 0, note = 0, num = 0, id = 0, mute = 0;
            if (std::sscanf(v.c_str(), "%u,%u,%u,%u,%u", &ch, &note, &num, &id, &mute) == 5) {
                MidiBinding mb;
                mb.channel = static_cast<uint8_t>(std::min(ch, 15u));
                mb.is_note = (note != 0);
                mb.number = static_cast<uint8_t>(std::min(num, 127u));
                mb.target_flat_id = std::min<size_t>(id, 41);
                mb.is_mute = (mute != 0);
                midi.bindings.push_back(mb);
            }
        }
    }
}

void Axios24State::set_demo_running(bool run) {
    demo_running = run;
    hw_link.send_frame(build_demo_cmd_frame(run));
    toast(run ? "Modo Demo Ativo (Medidores e RTA simulados)" : "Modo Demo Pausado");
}

void Axios24State::refresh_discovery() {
    available_serial_ports = list_serial_ports();
    local_pc_ip = detect_local_ipv4();
    discovery_scanning = true;
    auto box = std::make_shared<AsyncResultBox<std::vector<DiscoveredDevice>>>();
    discovery_box_ = box;
    std::thread([box]() {
        auto devs = probe_udp_devices();
        std::lock_guard<std::mutex> lk(box->mtx);
        box->value = std::move(devs);
        box->ready = true;
    }).detach();
}

void Axios24State::apply_network_config() {
    std::string kv = net_cfg.wifi_mode_sta
        ? ("WIFI_MODE=sta\nSTA_SSID=" + net_cfg.sta_ssid + "\nSTA_KEY=" + net_cfg.sta_key + "\n")
        : ("WIFI_MODE=ap\nAP_SSID=" + net_cfg.ap_ssid + "\nAP_KEY=" + net_cfg.ap_key + "\n");
    hw_link.send_frame(build_kv_frame(kv, true));
    toast("Configuração de rede enviada! Reinicie o equipamento para aplicar.");
}

void Axios24State::check_for_updates() {
    if (update_checking) return;
    update_checking = true;
    update_status = "Verificando atualizações no GitHub...";
    auto box = std::make_shared<AsyncResultBox<UpdateCheckRes>>();
    update_check_box_ = box;
    std::thread([box]() {
        UpdateCheckRes r;
        r.ok = fetch_latest_release(r.info, r.err);
        std::lock_guard<std::mutex> lk(box->mtx);
        box->value = std::move(r);
        box->ready = true;
    }).detach();
}

void Axios24State::start_hot_update() {
    if (update_downloading || !update_info.has_value()) return;
    update_downloading = true;
    update_status = "Baixando e aplicando v" + update_info->version + "...";
    std::string url = update_info->download_url;
    auto box = std::make_shared<AsyncResultBox<UpdateApplyRes>>();
    update_apply_box_ = box;
    std::thread([box, url]() {
        UpdateApplyRes r;
        r.ok = download_and_hot_update(url, r.err);
        std::lock_guard<std::mutex> lk(box->mtx);
        box->value = std::move(r);
        box->ready = true;
    }).detach();
}

void Axios24State::tick(float dt) {
    sim_time += static_cast<double>(dt);

    if (update_check_box_) {
        std::lock_guard<std::mutex> lk(update_check_box_->mtx);
        if (update_check_box_->ready) {
            update_checking = false;
            auto res = std::move(update_check_box_->value);
            update_check_box_.reset();
            if (!res.ok) {
                update_status = "Erro ao verificar atualização: " + res.err;
            } else if (res.info.has_value()) {
                update_status = "Nova atualização disponível: v" + res.info->version + "!";
                update_info = res.info;
                show_update_modal = true;
            } else {
                update_status = std::string("Você já está na última versão (v") + CURRENT_VERSION + ").";
            }
        }
    }

    if (update_apply_box_) {
        std::lock_guard<std::mutex> lk(update_apply_box_->mtx);
        if (update_apply_box_->ready) {
            update_downloading = false;
            auto res = std::move(update_apply_box_->value);
            update_apply_box_.reset();
            if (!res.ok) {
                update_status = res.err;
                toast(res.err);
            }
        }
    }

    if (discovery_box_) {
        std::lock_guard<std::mutex> lk(discovery_box_->mtx);
        if (discovery_box_->ready) {
            discovery_scanning = false;
            auto devs = std::move(discovery_box_->value);
            discovery_box_.reset();
            if (!devs.empty()) {
                connect_ip = devs.front().ip;
            }
            discovered_devices = std::move(devs);
        }
    }

    bool got_hw_packet = false;
    for (auto& ev : hw_link.poll_events()) {
        switch (ev.kind) {
            case NetEventKind::ParamUpdates: {
                got_hw_packet = true;
                for (const auto& [r, _] : ev.param_updates) {
                    if (r >= EXT_REG_BASE) {
                        hw_link.firmware_layout = FirmwareLayout::DuonnRd103;
                        break;
                    }
                    if (static_cast<size_t>(r) >= NUM_REGS && hw_link.firmware_layout == FirmwareLayout::Legacy) {
                        hw_link.firmware_layout = FirmwareLayout::Ax24e2511;
                    }
                }
                FirmwareLayout layout = hw_link.firmware_layout;
                for (const auto& [reg, val] : ev.param_updates) {
                    if (reg >= EXT_REG_BASE) {
                        ext_regs[reg] = val;
                        if (reg == REG_RD_SOLO_MODE) {
                            solo_mode_mix = (val != 0);
                        }
                        continue;
                    }
                    // Only treat 0x0CE6 as lock status on DUONN-RD 1.0.3! On Legacy / AX24E 25.11, 0x0CE6 is a regular DSP register.
                    if (firmware_is_duonn_rd(layout) && reg == REG_RD_LOCK_STATUS) {
                        hw_panel_locked = (val != 0);
                    }
                    if ((reg >= 0x02 && reg <= 0x0E) || (reg >= 0x29 && reg <= 0x2F)) {
                        if (val != 0) {
                            float lo_db = std::clamp(static_cast<float>(static_cast<int8_t>(val & 0xFFu)), -90.0f, 3.0f);
                            float hi_db = std::clamp(static_cast<float>(static_cast<int8_t>((val >> 8) & 0xFFu)), -90.0f, 3.0f);
                            auto apply = [&](size_t flat_id, float db) {
                                if (flat_id < channel_meters_db.size()) {
                                    float prev = channel_meters_db[flat_id];
                                    channel_meters_db[flat_id] = (db >= prev) ? db : std::max(prev - 4.5f, db);
                                    if (db >= -0.5f) channel_clip_hold[flat_id] = true;
                                }
                            };
                            if (reg >= 0x02 && reg <= 0x0E) {
                                size_t ch0 = static_cast<size_t>((reg - 0x02) * 2);
                                apply(ch0, lo_db);
                                if (ch0 + 1 <= 25) apply(ch0 + 1, hi_db);
                            } else if (reg == 0x29 || reg == 0x2A) {
                                apply(26 + static_cast<size_t>(reg - 0x29), lo_db);
                            } else if (reg >= 0x2B && reg <= 0x2F) {
                                size_t out0 = static_cast<size_t>((reg - 0x2B) * 2);
                                apply(28 + out0, lo_db);
                                if (out0 + 1 <= 9) apply(28 + out0 + 1, hi_db);
                            }
                        }
                        continue;
                    }
                    if (auto r = firmware_from_device(layout, reg)) {
                        regs[*r] = val;
                    }
                }
                break;
            }
            case NetEventKind::ChannelName: {
                got_hw_packet = true;
                if (ev.index < channel_names.size()) {
                    channel_names[ev.index] = ev.text;
                }
                break;
            }
            case NetEventKind::SceneName: {
                got_hw_packet = true;
                if (ev.index >= 1 && ev.index <= 16) {
                    scene_names[ev.index - 1] = ev.text;
                }
                break;
            }
            case NetEventKind::RtaLevels: {
                got_hw_packet = true;
                uint8_t peak_hw = 0;
                for (size_t i = 0; i < ev.rta_levels.size(); ++i) {
                    uint8_t b = ev.rta_levels[i];
                    if (b > peak_hw) peak_hw = b;
                    float db = -85.0f + (static_cast<float>(b) / 100.0f) * 85.0f;
                    size_t idx1 = std::min<size_t>(i * 2, rta_bins_db.size() - 1);
                    size_t idx2 = std::min<size_t>(i * 2 + 1, rta_bins_db.size() - 1);
                    rta_bins_db[idx1] = db;
                    rta_bins_db[idx2] = db;
                }
                float master_db = (peak_hw <= 1)
                    ? -90.0f
                    : std::clamp(-60.0f + (static_cast<float>(peak_hw) / 100.0f) * 60.0f, -90.0f, 2.0f);
                if (channel_meters_db[36] <= -89.0f && master_db > -89.0f) channel_meters_db[36] = master_db;
                if (channel_meters_db[37] <= -89.0f && master_db > -89.0f) channel_meters_db[37] = master_db;
                break;
            }
            case NetEventKind::KvReply: {
                got_hw_packet = true;
                FirmwareLayout prev_layout = hw_link.firmware_layout;
                std::istringstream iss(ev.text);
                std::string line;
                while (std::getline(iss, line)) {
                    size_t eq = line.find('=');
                    if (eq == std::string::npos) continue;
                    std::string k = trim_ini(line.substr(0, eq));
                    std::string v = trim_ini(line.substr(eq + 1));
                    std::string ku = k, vu = v;
                    for (char& c : ku) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    for (char& c : vu) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    if (ku == "FW_VER" && !v.empty()) {
                        fw_version = v;
                        if (auto layout = firmware_detect(device_name, fw_version)) {
                            hw_link.firmware_layout = *layout;
                        }
                    } else if (ku == "DEVNAME" && !v.empty()) {
                        device_name = v;
                        if (auto layout = firmware_detect(device_name, fw_version)) {
                            hw_link.firmware_layout = *layout;
                        }
                    } else if (ku == "WIFI_EN") {
                        hw_wifi_enabled = (vu == "ON" || vu == "1" || vu == "TRUE");
                    } else if (ku == "LOCK") {
                        hw_panel_locked = (vu == "ON" || vu == "1" || vu == "TRUE");
                    } else if (ku == "SCENEKEYLOCK") {
                        scene_key_lock = (vu == "ON" || vu == "1" || vu == "TRUE");
                    } else if (ku == "LAMP") {
                        int b = std::atoi(v.c_str());
                        if (b >= 0 && b <= 100) hw_panel_lamp = static_cast<uint8_t>(b);
                    }
                }
                if (!firmware_is_duonn_rd(prev_layout) && firmware_is_duonn_rd(hw_link.firmware_layout)) {
                    hw_link.read_duonn_rd_status();
                }
                if (!firmware_is_duonn_rd(hw_link.firmware_layout)) {
                    hw_panel_locked = false;
                }
                break;
            }
            case NetEventKind::DeviceDiscovered: {
                got_hw_packet = true;
                if (auto layout = firmware_detect(ev.device.name, ev.device.fw_version)) {
                    hw_link.firmware_layout = *layout;
                }
                bool dup = false;
                for (const auto& d : discovered_devices) {
                    if (d.ip == ev.device.ip) { dup = true; break; }
                }
                if (!dup) discovered_devices.push_back(ev.device);
                break;
            }
            case NetEventKind::Connected: {
                got_hw_packet = true;
                demo_running = false;
                channel_meters_db.fill(-90.0f);
                rta_bins_db.fill(-85.0f);
                hw_link.read_all_registers();
                toast("Conectado: " + ev.text + " (lendo cena atual da mesa...)");
                break;
            }
            case NetEventKind::Error: {
                net_link_lost = true;
                toast(ev.text);
                break;
            }
        }
    }

    if (got_hw_packet) {
        uint32_t gap = static_cast<uint32_t>(std::round((sim_time - last_net_rx_time) * 1000.0));
        net_ping_ms = std::clamp<uint32_t>(gap, 1, 999);
        last_net_rx_time = sim_time;
        net_link_lost = false;
    } else if (!hw_link.mode.is_demo()) {
        if (sim_time - last_net_rx_time > 4.5) {
            net_link_lost = true;
        }
    } else {
        net_link_lost = false;
        net_ping_ms = 0;
    }

    // MIDI polling
    for (const auto& msg : midi.poll_messages()) {
        uint8_t kind = msg.kind();
        bool is_cc = (kind == 0xB0);
        bool is_note = (kind == 0x90 && msg.data2 > 0);
        if (!is_cc && !is_note) continue;
        uint8_t ch = msg.channel();
        char lbl[64];
        std::snprintf(lbl, sizeof(lbl), "Ch%u %s #%u Val %u", ch + 1u, is_note ? "Note" : "CC", msg.data1, msg.data2);
        midi.last_event_label = lbl;

        if (midi.learn_target.has_value()) {
            auto [target_id, is_mute] = *midi.learn_target;
            midi.learn_target.reset();
            midi.bindings.erase(
                std::remove_if(midi.bindings.begin(), midi.bindings.end(), [&](const MidiBinding& b) {
                    return b.channel == ch && b.is_note == is_note && b.number == msg.data1;
                }),
                midi.bindings.end()
            );
            midi.bindings.push_back(MidiBinding{ch, is_note, msg.data1, target_id, is_mute});
            toast("MIDI Learn gravado: " + midi.last_event_label);
            continue;
        }

        std::vector<std::pair<size_t, bool>> matched;
        for (const auto& b : midi.bindings) {
            if (b.channel == ch && b.is_note == is_note && b.number == msg.data1) {
                matched.emplace_back(b.target_flat_id, b.is_mute);
            }
        }
        if (!matched.empty()) {
            for (const auto& [flat_id, is_mute] : matched) {
                SelectedChannel target_sel = SelectedChannel::from_flat_id(flat_id);
                if (is_mute) {
                    set_channel_muted(target_sel, !channel_muted(target_sel));
                } else if (is_cc) {
                    float norm = static_cast<float>(msg.data2) / 127.0f;
                    float db = (norm <= 0.01f) ? -120.0f : std::clamp(-60.0f + norm * 70.0f, -120.0f, 10.0f);
                    set_effective_fader_db(target_sel, std::round(db * 10.0f) / 10.0f);
                }
            }
        } else if (is_cc && msg.data1 >= 1 && msg.data1 <= 8) {
            size_t base_offset = (layer == FaderLayer::Ch9_16) ? 8 : ((layer == FaderLayer::Ch17_24) ? 16 : 0);
            SelectedChannel target_sel = SelectedChannel::Input(base_offset + (msg.data1 - 1));
            float norm = static_cast<float>(msg.data2) / 127.0f;
            float db = (norm <= 0.01f) ? -120.0f : std::clamp(-60.0f + norm * 70.0f, -120.0f, 10.0f);
            set_effective_fader_db(target_sel, std::round(db * 10.0f) / 10.0f);
        } else if (is_cc && msg.data1 == 9) {
            float norm = static_cast<float>(msg.data2) / 127.0f;
            float db = (norm <= 0.01f) ? -120.0f : std::clamp(-60.0f + norm * 70.0f, -120.0f, 10.0f);
            set_channel_fader_db(SelectedChannel::Output(8), std::round(db * 10.0f) / 10.0f);
        }
    }

    if (media.playing && !media.tracks.empty()) {
        media.position_secs += dt;
        float dur = static_cast<float>(media.tracks[media.current_track].duration_secs);
        if (media.position_secs >= dur) {
            media.position_secs = 0.0f;
            if (media.repeat_mode == RepeatMode::RepeatAll) {
                media.current_track = (media.current_track + 1) % media.tracks.size();
            } else if (media.repeat_mode == RepeatMode::Random) {
                media.current_track = static_cast<size_t>(sim_time * 97.0) % media.tracks.size();
            }
        }
    }
    if (media.recording) {
        media.rec_seconds += dt;
    }

    bool mt_playing = multitrack.shared->playing.load(std::memory_order_relaxed);
    if (mt_playing) {
        sync_multitrack_dsp();
        std::array<float, MT_MAX_CHANNELS + 2> mt_m;
        {
            std::lock_guard<std::mutex> lk(multitrack.shared->meters_mtx);
            mt_m = multitrack.shared->channel_meters_db;
        }
        for (size_t ch = 0; ch < 24; ++ch) {
            float prev = channel_meters_db[ch];
            channel_meters_db[ch] = (mt_m[ch] > prev) ? mt_m[ch] : std::max(prev - dt * 28.0f, mt_m[ch]);
        }
        channel_meters_db[36] = mt_m[24];
        channel_meters_db[37] = mt_m[25];
    } else if (demo_running) {
        float t = static_cast<float>(sim_time);
        for (size_t i = 0; i < 60; ++i) {
            SelectedChannel sel = (i < 42) ? SelectedChannel::from_flat_id(i) : SelectedChannel::Input(0);
            if (channel_muted(sel)) {
                channel_meters_db[i] = -90.0f;
                continue;
            }
            float fader = channel_fader_db(sel);
            float phase = static_cast<float>(i) * 0.73f;
            float wave = std::sin(t * (2.4f + static_cast<float>(i % 5) * 0.35f) + phase) * 0.5f
                       + std::cos(t * 6.1f + phase * 1.7f) * 0.3f
                       + std::sin(t * 11.3f + phase * 0.4f) * 0.2f;
            float base_signal = -18.0f + wave * 14.0f;
            float level = (fader <= -110.0f && i < 28)
                ? (base_signal - 12.0f)
                : std::clamp(base_signal + fader * 0.65f, -85.0f, 3.0f);
            float prev = channel_meters_db[i];
            channel_meters_db[i] = (level > prev) ? level : std::max(prev - dt * 28.0f, level);
        }

        auto [grp_raw, ch] = selected_channel.group_and_index();
        uint8_t grp = std::max<uint8_t>(grp_raw, 1);
        bool eq_on = eq_enabled(grp, ch);
        size_t band_count = peq_band_count(grp);
        for (size_t b = 0; b < 64; ++b) {
            float norm_x = static_cast<float>(b) / 63.0f;
            float freq = norm_x_to_freq(norm_x);
            float pink_slope = -3.0f * std::fabs(std::log2(freq / 200.0f));
            float harmonic = std::sin(t * 4.2f + static_cast<float>(b) * 0.31f) * 5.5f
                           + std::cos(t * 9.7f - static_cast<float>(b) * 0.53f) * 3.5f;
            float eq_boost = 0.0f;
            if (eq_on) {
                for (size_t idx = 0; idx < band_count; ++idx) {
                    auto pb = peq_band(grp, ch, idx);
                    auto bq = peq_band_biquad(pb.mode, pb.freq_hz, pb.gain_db, pb.q);
                    eq_boost += static_cast<float>(bq.eval_db(static_cast<double>(freq)));
                }
            }
            float target = std::clamp(-24.0f + pink_slope + harmonic + eq_boost, -78.0f, -1.0f);
            float prev = rta_bins_db[b];
            rta_bins_db[b] = (target > prev) ? (prev * 0.4f + target * 0.6f) : std::max(prev - dt * 24.0f, target);
        }
        if (!live_rta.active) {
            size_t best_b = 32;
            float best_v = -90.0f;
            for (size_t b = 6; b < 64; ++b) {
                if (rta_bins_db[b] > best_v) {
                    best_v = rta_bins_db[b];
                    best_b = b;
                }
            }
            rta_peak_freq_hz = norm_x_to_freq(static_cast<float>(best_b) / 63.0f);
            rta_peak_db = best_v;
        }
    } else {
        for (size_t i = 0; i < 42; ++i) {
            SelectedChannel sel = SelectedChannel::from_flat_id(i);
            if (channel_meters_db[i] >= -0.5f && !channel_muted(sel)) {
                channel_clip_hold[i] = true;
            }
        }
        for (float& m : channel_meters_db) m = std::max(m - dt * 40.0f, -90.0f);
        if (!live_rta.active) {
            for (float& r : rta_bins_db) r = std::max(r - dt * 40.0f, -85.0f);
        }
    }

    if (live_rta.active) {
        RtaSnapshot snap = live_rta.latest_snapshot();
        for (size_t b = 0; b < 64; ++b) {
            float target = snap.bins_db[b];
            float prev = rta_bins_db[b];
            rta_bins_db[b] = (target > prev) ? (prev * 0.35f + target * 0.65f) : std::max(prev - dt * 32.0f, target);
        }
        rta_peak_freq_hz = snap.peak_freq_hz;
        rta_peak_db = snap.peak_db;
        if (!demo_running && snap.input_rms_db > -85.0f) {
            channel_meters_db[selected_channel.flat_id()] = snap.input_rms_db;
        }
    }

    for (size_t i = 0; i < 42; ++i) {
        SelectedChannel sel = SelectedChannel::from_flat_id(i);
        if (channel_meters_db[i] >= -0.5f && !channel_muted(sel)) {
            channel_clip_hold[i] = true;
        }
        auto [c_grp, c_ch] = sel.group_and_index();
        if ((c_grp == 1 || c_grp == 3) && comp_enabled(c_grp, c_ch)) {
            float th = comp_threshold_db(c_grp, c_ch);
            float ratio = std::max(1.0f, comp_ratio(c_grp, c_ch));
            float over = std::max(0.0f, channel_meters_db[i] - th);
            float gr = over * (1.0f - 1.0f / ratio);
            comp_gr_db[i] = std::clamp(gr, 0.0f, 24.0f);
        } else {
            comp_gr_db[i] = 0.0f;
        }
    }

    if (automix_enabled) {
        std::vector<size_t> active_chs;
        for (size_t c = 0; c < 24; ++c) {
            if (automix_channels[c] && !channel_muted(SelectedChannel::Input(c))) {
                active_chs.push_back(c);
            }
        }
        if (active_chs.size() >= 2) {
            float sum_lin = 0.0f;
            for (size_t c : active_chs) sum_lin += std::pow(10.0f, channel_meters_db[c] / 20.0f);
            sum_lin = std::max(sum_lin, 1e-6f);
            for (size_t c = 0; c < 24; ++c) {
                if (automix_channels[c]) {
                    float ch_lin = std::pow(10.0f, channel_meters_db[c] / 20.0f);
                    float ratio = std::clamp(ch_lin / sum_lin, 0.25f, 1.0f);
                    float atten = std::clamp(20.0f * std::log10(ratio), -12.0f, 0.0f);
                    automix_atten_db[c] = automix_atten_db[c] * 0.8f + atten * 0.2f;
                } else {
                    automix_atten_db[c] = 0.0f;
                }
            }
        } else {
            automix_atten_db.fill(0.0f);
        }
    } else {
        automix_atten_db.fill(0.0f);
    }
}

float Axios24State::effective_fader_db(SelectedChannel sel) const {
    if (sends_on_fader.kind == SendsOnFaderKind::MainLR) return channel_fader_db(sel);
    if (sends_on_fader.kind == SendsOnFaderKind::Aux) {
        if (sel.kind == SelectedKind::Input) return input_aux_send_db(sel.idx, sends_on_fader.idx);
        if (sel.kind == SelectedKind::Fx) return fx_aux_send_db(sel.idx, sends_on_fader.idx);
    } else if (sends_on_fader.kind == SendsOnFaderKind::Fx) {
        if (sel.kind == SelectedKind::Input) return input_fx_send_db(sel.idx, sends_on_fader.idx);
    }
    return channel_fader_db(sel);
}

void Axios24State::set_effective_fader_db(SelectedChannel sel, float db) {
    if (sends_on_fader.kind == SendsOnFaderKind::MainLR) {
        set_channel_fader_db(sel, db);
    } else if (sends_on_fader.kind == SendsOnFaderKind::Aux) {
        if (sel.kind == SelectedKind::Input) set_input_aux_send_db(sel.idx, sends_on_fader.idx, db);
        else if (sel.kind == SelectedKind::Fx) set_fx_aux_send_db(sel.idx, sends_on_fader.idx, db);
        else set_channel_fader_db(sel, db);
    } else if (sends_on_fader.kind == SendsOnFaderKind::Fx) {
        if (sel.kind == SelectedKind::Input) set_input_fx_send_db(sel.idx, sends_on_fader.idx, db);
        else set_channel_fader_db(sel, db);
    }
}

float Axios24State::effective_fader_max_db(SelectedChannel sel) const {
    if (sends_on_fader.kind == SendsOnFaderKind::MainLR) return 10.0f;
    if (sel.kind == SelectedKind::Output && (sel.idx == 8 || sel.idx == 9)) return 10.0f;
    if (sends_on_fader.kind == SendsOnFaderKind::Aux &&
        (sel.kind == SelectedKind::Input || sel.kind == SelectedKind::Fx)) {
        return 0.0f;
    }
    if (sends_on_fader.kind == SendsOnFaderKind::Fx && sel.kind == SelectedKind::Input) {
        return 0.0f;
    }
    return 10.0f;
}

bool Axios24State::is_safe_unplugged(size_t ch) const {
    return ch < 25 && safe_unplugged_inputs[ch];
}

bool Axios24State::all_safe_unplugged() const {
    for (size_t ch = 0; ch < 24; ++ch) {
        if (!safe_unplugged_inputs[ch]) return false;
    }
    return true;
}

void Axios24State::set_safe_unplug_state(size_t ch, bool active) {
    if (ch >= 25 || safe_unplugged_inputs[ch] == active) return;
    SelectedChannel sel = SelectedChannel::Input(ch);
    if (active) {
        saved_fader_before_unplug[ch] = channel_fader_db(sel);
        safe_unplugged_inputs[ch] = true;
        set_channel_muted(sel, true);
        set_channel_fader_db(sel, -120.0f);
    } else {
        safe_unplugged_inputs[ch] = false;
        set_channel_fader_db(sel, saved_fader_before_unplug[ch]);
        set_channel_muted(sel, false);
    }
}

void Axios24State::toggle_safe_unplug(size_t ch) {
    if (ch >= 25) return;
    SelectedChannel sel = SelectedChannel::Input(ch);
    bool next = !safe_unplugged_inputs[ch];
    set_safe_unplug_state(ch, next);
    if (next) {
        toast("Modo Desplugar ATIVO em " + channel_name(sel) + ": Pode desconectar o cabo sem estalo no PA!");
    } else {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "Cabo reconectado em %s: Volume restaurado para %+.1f dB!",
                      channel_name(sel).c_str(), saved_fader_before_unplug[ch]);
        toast(buf);
    }
}

void Axios24State::toggle_safe_unplug_all() {
    bool activate = !all_safe_unplugged();
    for (size_t ch = 0; ch < 24; ++ch) {
        set_safe_unplug_state(ch, activate);
    }
    toast(activate
          ? "Desplugar TODOS ATIVO (CH1-24): Canais mutados em -120 dB para desligar com segurança!"
          : "Desplugar TODOS DESATIVADO (CH1-24): Volumes e mutes restaurados!");
}

std::vector<size_t> Axios24State::disconnected_lr_channels() const {
    std::vector<size_t> list;
    for (size_t ch = 0; ch < 25; ++ch) {
        if (!input_to_main_lr(ch)) list.push_back(ch);
    }
    return list;
}

void Axios24State::fix_all_routing_to_main_lr() {
    for (size_t ch = 0; ch < 25; ++ch) {
        set_input_to_main_lr(ch, true);
    }
    for (size_t mg = 0; mg < 4; ++mg) {
        if (mute_group_active(mg)) set_mute_group_active(mg, false);
    }
    set_channel_muted(SelectedChannel::Output(8), false);
    set_channel_muted(SelectedChannel::Output(9), false);
    toast("Roteamento L/R restaurado em todos os 24 canais + DIGI e Mute Groups liberados!");
}

void Axios24State::sync_full_console_to_hardware() {
    if (hw_link.mode.is_demo()) {
        toast("Conecte-se via UDP, TCP ou Serial primeiro para sincronizar com a mesa física.");
    } else {
        hw_link.sync_all_registers(regs);
        toast("Todos os registradores DSP foram enviados para a Axios 24!");
    }
}

void Axios24State::sync_from_hardware() {
    if (hw_link.mode.is_demo()) {
        toast("Conecte-se via UDP, TCP ou Serial primeiro para ler a cena da mesa.");
    } else {
        hw_link.read_all_registers();
        toast("Lendo cena atual da Axios 24...");
    }
}

std::string Axios24State::sanitize_ascii_name(const std::string& input) {
    std::string out;
    size_t i = 0;
    while (i < input.size() && out.size() < 14) {
        unsigned char b = static_cast<unsigned char>(input[i]);
        if (b < 0x80) {
            char c = static_cast<char>(b);
            if (std::isalnum(b) || c == ' ' || c == '-' || c == '_') out.push_back(c);
            else out.push_back('_');
            ++i;
        } else if (b == 0xC3 && i + 1 < input.size()) {
            unsigned char b2 = static_cast<unsigned char>(input[i + 1]);
            char mapped = '_';
            switch (b2) {
                case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: mapped = 'a'; break;
                case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: mapped = 'A'; break;
                case 0xA8: case 0xA9: case 0xAA: case 0xAB: mapped = 'e'; break;
                case 0x88: case 0x89: case 0x8A: case 0x8B: mapped = 'E'; break;
                case 0xAC: case 0xAD: case 0xAE: case 0xAF: mapped = 'i'; break;
                case 0x8C: case 0x8D: case 0x8E: case 0x8F: mapped = 'I'; break;
                case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: mapped = 'o'; break;
                case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: mapped = 'O'; break;
                case 0xB9: case 0xBA: case 0xBB: case 0xBC: mapped = 'u'; break;
                case 0x99: case 0x9A: case 0x9B: case 0x9C: mapped = 'U'; break;
                case 0xA7: mapped = 'c'; break;
                case 0x87: mapped = 'C'; break;
                case 0xB1: mapped = 'n'; break;
                case 0x91: mapped = 'N'; break;
                default: mapped = '_'; break;
            }
            out.push_back(mapped);
            i += 2;
        } else {
            size_t len = (b < 0xE0) ? 2 : ((b < 0xF0) ? 3 : 4);
            out.push_back('_');
            i += std::min<size_t>(len, input.size() - i);
        }
    }
    return out;
}

void Axios24State::run_auto_gain(size_t ch) {
    if (ch >= 24) return;
    float meter = channel_meters_db[ch];
    float cur_gain = input_preamp_gain_db(ch);
    float target_db = -18.0f;
    float new_gain = (meter <= -80.0f) ? 24.0f : std::round(std::clamp(cur_gain + (target_db - meter), 6.0f, 48.0f));
    set_input_preamp_gain_db(ch, new_gain);
    char buf[128];
    std::snprintf(buf, sizeof(buf), "Auto-Gain CH%zu: Ganho ajustado para +%.0f dB (Alvo nominal -18 dB)", ch + 1, new_gain);
    toast(buf);
}

void Axios24State::apply_anti_feedback_notch(uint8_t group, size_t ch) {
    uint8_t g = std::clamp<uint8_t>(group, 1, 3);
    size_t band_count = peq_band_count(g);
    float peak_freq = 1000.0f;
    if (live_rta.active) {
        peak_freq = std::clamp(rta_peak_freq_hz, 80.0f, 16000.0f);
    } else {
        size_t best_bin = 32;
        float best_val = -120.0f;
        for (size_t i = 10; i < 64; ++i) {
            if (rta_bins_db[i] > best_val) {
                best_val = rta_bins_db[i];
                best_bin = i;
            }
        }
        peak_freq = std::clamp(norm_x_to_freq(static_cast<float>(best_bin) / 63.0f), 120.0f, 12000.0f);
    }
    size_t target_band = band_count - 1;
    set_eq_enabled(g, ch, true);
    set_peq_band(g, ch, target_band, {PeqBandMode::Peaking, peak_freq, -9.0f, 18.0f});
    selected_eq_band = target_band + 1;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "Filtro Anti-Microfonia (Notch Q=18, -9dB) aplicado em %.0f Hz (Banda %zu)!",
                  peak_freq, target_band + 1);
    toast(buf);
}

void Axios24State::toggle_master_dim() {
    SelectedChannel l_sel = SelectedChannel::Output(8);
    SelectedChannel r_sel = SelectedChannel::Output(9);
    if (!master_dim_active) {
        float cur_l = channel_fader_db(l_sel);
        float cur_r = channel_fader_db(r_sel);
        saved_master_lr_before_dim = {cur_l, cur_r};
        master_dim_active = true;
        set_channel_fader_db(l_sel, std::max(cur_l - 20.0f, -120.0f));
        set_channel_fader_db(r_sel, std::max(cur_r - 20.0f, -120.0f));
        toast("DIM -20 dB ATIVO no Master L/R!");
    } else {
        master_dim_active = false;
        set_channel_fader_db(l_sel, saved_master_lr_before_dim.first);
        set_channel_fader_db(r_sel, saved_master_lr_before_dim.second);
        toast("Master L/R restaurado ao nível normal!");
    }
}

bool Axios24State::any_channel_soloed() const {
    for (size_t i = 0; i < 25; ++i) if (channel_solo(SelectedChannel::Input(i))) return true;
    for (size_t i = 0; i < 2; ++i) if (channel_solo(SelectedChannel::Fx(i))) return true;
    for (size_t i = 0; i < 10; ++i) if (channel_solo(SelectedChannel::Output(i))) return true;
    return false;
}

void Axios24State::clear_all_solos() {
    if (firmware_is_duonn_rd(hw_link.firmware_layout)) {
        hw_link.send_raw_device_reg(REG_RD_CLEAR_SOLO, 1);
    }
    for (size_t i = 0; i < 25; ++i) set_channel_solo(SelectedChannel::Input(i), false);
    for (size_t i = 0; i < 2; ++i) set_channel_solo(SelectedChannel::Fx(i), false);
    for (size_t i = 0; i < 10; ++i) set_channel_solo(SelectedChannel::Output(i), false);
    toast("Todos os Solos (S) foram desativados!");
}

uint16_t Axios24State::get_ext_reg(uint16_t dev_reg) const {
    auto it = ext_regs.find(dev_reg);
    return (it != ext_regs.end()) ? it->second : 0;
}

void Axios24State::set_ext_reg(uint16_t dev_reg, uint16_t val) {
    ext_regs[dev_reg] = val;
    if (firmware_is_duonn_rd(hw_link.firmware_layout)) {
        hw_link.send_raw_device_reg(dev_reg, val);
    }
}

void Axios24State::set_solo_mode_mix(bool mix) {
    solo_mode_mix = mix;
    if (firmware_is_duonn_rd(hw_link.firmware_layout)) {
        set_ext_reg(REG_RD_SOLO_MODE, mix ? 1 : 0);
    }
    toast(mix ? "Solo Mode: MIX SOLO (vários solos ao mesmo tempo)"
              : "Solo Mode: LAST SOLO (novo solo substitui o anterior)");
}

void Axios24State::set_hw_wifi_enabled(bool on) {
    if (!hw_link.mode.is_demo() && !firmware_is_duonn_rd(hw_link.firmware_layout)) {
        toast("Controle de rádio Wi-Fi exige firmware DUONN-RD 1.0.3 na mesa.");
        return;
    }
    hw_wifi_enabled = on;
    hw_link.send_kv(on ? "WIFI_EN=on\n" : "WIFI_EN=off\n", true);
    toast(on ? "Wi-Fi da mesa: LIGADO (WIFI_EN=on)" : "Wi-Fi da mesa: DESLIGADO (WIFI_EN=off)");
}

void Axios24State::set_hw_panel_lock(bool locked, const std::string& pwd) {
    if (!hw_link.mode.is_demo() && !firmware_is_duonn_rd(hw_link.firmware_layout)) {
        toast("Trava remota do painel físico exige firmware DUONN-RD 1.0.3 (use LOCK no topo p/ travar o App).");
        return;
    }
    hw_panel_locked = locked;
    if (locked) {
        hw_link.send_kv("CMD=FORCELOCK\nLOCK=ON\n", true);
    } else {
        hw_link.send_kv("CMD=CHGLOCK\nPWD=" + pwd + "\nLOCK=OFF\n", true);
    }
    hw_link.send_raw_device_reg(REG_RD_LOCK_STATUS, locked ? 1 : 0);
    toast(locked ? "Painel físico da mesa TRAVADO (LOCK=ON)" : "Painel físico da mesa DESTRAVADO (LOCK=OFF)");
}

void Axios24State::set_hw_scene_key_lock(bool locked) {
    scene_key_lock = locked;
    const char* cmd = firmware_is_duonn_rd(hw_link.firmware_layout)
        ? (locked ? "CMD=SCENEKEYLOCK\nSCENEKEYLOCK=ON\n" : "CMD=SCENEKEYLOCK\nSCENEKEYLOCK=OFF\n")
        : (locked ? "SCENEKEYLOCK=1\n" : "SCENEKEYLOCK=0\n");
    hw_link.send_kv(cmd, true);
    toast(locked ? "Tecla Física de Cenas TRAVADA" : "Tecla Física de Cenas LIBERADA");
}

void Axios24State::set_hw_panel_lamp(uint8_t brightness) {
    if (!hw_link.mode.is_demo() && !firmware_is_duonn_rd(hw_link.firmware_layout)) return;
    uint8_t b = std::min<uint8_t>(brightness, 100);
    hw_panel_lamp = b;
    hw_link.send_kv("LAMP=" + std::to_string(static_cast<unsigned>(b)) + "\n", true);
}

void Axios24State::trigger_stream_deck_macro(size_t idx) {
    switch (idx) {
        case 0: {
            set_channel_muted(SelectedChannel::Input(0), false);
            set_channel_fader_db(SelectedChannel::Input(0), 0.0f);
            apply_channel_preset(SelectedChannel::Input(0), ChannelPreset::LocucaoPastor);
            for (size_t ch = 1; ch < 16; ++ch) set_channel_muted(SelectedChannel::Input(ch), true);
            set_channel_muted(SelectedChannel::Fx(0), true);
            set_channel_muted(SelectedChannel::Fx(1), true);
            toast("Macro 1 [PALAVRA / PASTOR]: CH1 em 0dB c/ EQ Locução, Banda e Efeitos mutados!");
            break;
        }
        case 1: {
            for (size_t ch = 0; ch < 16; ++ch) set_channel_muted(SelectedChannel::Input(ch), false);
            set_channel_muted(SelectedChannel::Fx(0), false);
            set_channel_muted(SelectedChannel::Fx(1), false);
            set_channel_fader_db(SelectedChannel::Output(8), 0.0f);
            set_channel_fader_db(SelectedChannel::Output(9), 0.0f);
            master_dim_active = false;
            toast("Macro 2 [LOUVOR / BANDA FULL]: Canais 1-16 e Efeitos FX1/FX2 ativos!");
            break;
        }
        case 2: {
            bool fx_muted = channel_muted(SelectedChannel::Fx(0));
            set_channel_muted(SelectedChannel::Fx(0), !fx_muted);
            set_channel_muted(SelectedChannel::Fx(1), !fx_muted);
            toast(!fx_muted
                  ? "Macro 3 [FX MUTE]: Reverb/Delay mutados para fala limpa!"
                  : "Macro 3 [FX ON]: Efeitos FX1 e FX2 reativados!");
            break;
        }
        case 3: {
            for (size_t ch = 0; ch < 24; ++ch) set_channel_muted(SelectedChannel::Input(ch), true);
            set_channel_muted(SelectedChannel::Input(24), false);
            toast("Macro 4 [TROCA DE PALCO]: CH 1-24 mutados com segurança (apenas DIGI/USB aberto)!");
            break;
        }
        case 4: {
            set_channel_muted(SelectedChannel::Input(24), false);
            set_channel_fader_db(SelectedChannel::Input(24), -4.0f);
            media.playing = true;
            toast("Macro 5 [SOM AMBIENTE USB]: Canal DIGI em -4dB e Player reproduzindo!");
            break;
        }
        case 5: {
            auto [grp, ch] = selected_channel.group_and_index();
            apply_anti_feedback_notch(grp, ch);
            break;
        }
        case 6: {
            clear_all_solos();
            fix_all_routing_to_main_lr();
            break;
        }
        case 7: {
            save_scene(active_scene_idx);
            break;
        }
        default:
            break;
    }
}

void Axios24State::apply_channel_preset(SelectedChannel sel, ChannelPreset preset) {
    push_undo(std::string("Preset ") + channel_preset_label(preset));
    auto [group, ch] = sel.group_and_index();
    uint8_t g = std::clamp<uint8_t>(group, 1, 3);
    size_t c = (group == 4) ? 0 : ch;

    switch (preset) {
        case ChannelPreset::FlatReset:
            reset_peq(g, c);
            if (g == 1) {
                set_input_preamp_gain_db(c, 0.0f);
                set_input_gate_enabled(c, false);
                set_comp_enabled(1, c, false);
            }
            break;
        case ChannelPreset::VocalMasculino:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 95.0f);
            set_lpf_freq_hz(g, c, 18000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 220.0f, -3.5f, 2.2f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 480.0f, -2.0f, 2.5f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 3200.0f, 2.5f, 1.4f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 10500.0f, 2.0f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 26.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -54.0f);
                set_input_gate_attack_ms(c, 5.0f);
                set_input_gate_release_ms(c, 180.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -18.0f);
                set_comp_ratio(1, c, 3.2f);
                set_comp_attack_ms(1, c, 12.0f);
                set_comp_release_ms(1, c, 140.0f);
                set_comp_gain_db(1, c, 2.5f);
            }
            break;
        case ChannelPreset::VocalFeminino:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 120.0f);
            set_lpf_freq_hz(g, c, 18500.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 260.0f, -2.5f, 2.0f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 2400.0f, -1.5f, 2.8f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 4200.0f, 2.0f, 1.5f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 11500.0f, 3.0f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 26.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -55.0f);
                set_input_gate_attack_ms(c, 5.0f);
                set_input_gate_release_ms(c, 180.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -18.0f);
                set_comp_ratio(1, c, 3.0f);
                set_comp_attack_ms(1, c, 12.0f);
                set_comp_release_ms(1, c, 150.0f);
                set_comp_gain_db(1, c, 2.0f);
            }
            break;
        case ChannelPreset::LocucaoPastor:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 110.0f);
            set_lpf_freq_hz(g, c, 15000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 180.0f, -4.0f, 2.2f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 400.0f, -3.0f, 2.5f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 2800.0f, 3.0f, 1.4f});
            set_peq_band(g, c, 3, {PeqBandMode::Peaking, 6800.0f, -3.0f, 4.5f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 28.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -50.0f);
                set_input_gate_attack_ms(c, 8.0f);
                set_input_gate_release_ms(c, 240.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -20.0f);
                set_comp_ratio(1, c, 4.0f);
                set_comp_attack_ms(1, c, 8.0f);
                set_comp_release_ms(1, c, 160.0f);
                set_comp_gain_db(1, c, 3.0f);
            }
            break;
        case ChannelPreset::BumboKick:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 35.0f);
            set_lpf_freq_hz(g, c, 10000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 62.0f, 4.5f, 1.6f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 320.0f, -6.0f, 2.4f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 3800.0f, 4.0f, 1.8f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 8000.0f, -2.0f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 16.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -36.0f);
                set_input_gate_attack_ms(c, 3.0f);
                set_input_gate_release_ms(c, 90.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -16.0f);
                set_comp_ratio(1, c, 4.5f);
                set_comp_attack_ms(1, c, 15.0f);
                set_comp_release_ms(1, c, 80.0f);
                set_comp_gain_db(1, c, 3.0f);
            }
            break;
        case ChannelPreset::CaixaSnare:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 80.0f);
            set_lpf_freq_hz(g, c, 15000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 190.0f, 3.0f, 1.8f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 520.0f, -4.5f, 2.8f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 4500.0f, 3.5f, 1.4f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 9000.0f, 2.5f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 16.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -40.0f);
                set_input_gate_attack_ms(c, 3.0f);
                set_input_gate_release_ms(c, 110.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -16.0f);
                set_comp_ratio(1, c, 4.0f);
                set_comp_attack_ms(1, c, 12.0f);
                set_comp_release_ms(1, c, 100.0f);
                set_comp_gain_db(1, c, 2.5f);
            }
            break;
        case ChannelPreset::TonsSurdo:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 55.0f);
            set_lpf_freq_hz(g, c, 12000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 110.0f, 3.5f, 1.8f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 420.0f, -5.5f, 2.5f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 4200.0f, 3.0f, 1.6f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 10000.0f, 1.0f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 18.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -42.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -16.0f);
                set_comp_ratio(1, c, 3.5f);
            }
            break;
        case ChannelPreset::OverheadsPratos:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 320.0f);
            set_lpf_freq_hz(g, c, 20000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 480.0f, -3.5f, 2.0f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 2800.0f, -2.0f, 2.5f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 7500.0f, 1.5f, 1.4f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 12000.0f, 3.0f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 22.0f);
                set_input_gate_enabled(c, false);
                set_comp_enabled(1, c, false);
            }
            break;
        case ChannelPreset::BaixoEletrico:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 35.0f);
            set_lpf_freq_hz(g, c, 6000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 75.0f, 3.0f, 1.6f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 250.0f, -3.5f, 2.2f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 900.0f, 2.5f, 1.8f});
            set_peq_band(g, c, 3, {PeqBandMode::Peaking, 2200.0f, 1.5f, 1.6f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 12.0f);
                set_input_gate_enabled(c, false);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -18.0f);
                set_comp_ratio(1, c, 4.0f);
                set_comp_attack_ms(1, c, 30.0f);
                set_comp_release_ms(1, c, 100.0f);
                set_comp_gain_db(1, c, 3.0f);
            }
            break;
        case ChannelPreset::ViolaoAco:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 110.0f);
            set_lpf_freq_hz(g, c, 16000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 220.0f, -4.0f, 4.5f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 450.0f, -2.5f, 2.4f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 3800.0f, 2.0f, 1.5f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 10000.0f, 2.5f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 20.0f);
                set_input_gate_enabled(c, false);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -16.0f);
                set_comp_ratio(1, c, 2.5f);
                set_comp_attack_ms(1, c, 15.0f);
                set_comp_release_ms(1, c, 80.0f);
                set_comp_gain_db(1, c, 1.5f);
            }
            break;
        case ChannelPreset::GuitarraEletrica:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 90.0f);
            set_lpf_freq_hz(g, c, 7500.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 160.0f, 1.5f, 1.8f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 450.0f, -2.5f, 2.2f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 2200.0f, 2.0f, 1.6f});
            set_peq_band(g, c, 3, {PeqBandMode::Peaking, 3800.0f, -2.5f, 3.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 18.0f);
                set_input_gate_enabled(c, true);
                set_input_gate_threshold_db(c, -52.0f);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -14.0f);
                set_comp_ratio(1, c, 2.0f);
            }
            break;
        case ChannelPreset::TecladoPiano:
            set_eq_enabled(g, c, true);
            set_hpf_freq_hz(g, c, 70.0f);
            set_lpf_freq_hz(g, c, 18000.0f);
            set_peq_band(g, c, 0, {PeqBandMode::Peaking, 320.0f, -2.5f, 2.0f});
            set_peq_band(g, c, 1, {PeqBandMode::Peaking, 1400.0f, -1.5f, 2.0f});
            set_peq_band(g, c, 2, {PeqBandMode::Peaking, 3500.0f, 1.5f, 1.4f});
            set_peq_band(g, c, 3, {PeqBandMode::HighShelf, 8500.0f, 2.0f, 1.0f});
            if (g == 1) {
                set_input_preamp_gain_db(c, 10.0f);
                set_input_gate_enabled(c, false);
                set_comp_enabled(1, c, true);
                set_comp_threshold_db(1, c, -12.0f);
                set_comp_ratio(1, c, 2.0f);
                set_comp_attack_ms(1, c, 5.0f);
                set_comp_release_ms(1, c, 100.0f);
                set_comp_gain_db(1, c, 0.0f);
            }
            break;
    }

    toast(std::string("Preset '") + channel_preset_label(preset) + "' aplicado em " + channel_name(sel) + "!");
}

} // namespace axios24
