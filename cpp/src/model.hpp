#pragma once
#include "audio_rta.hpp"
#include "default_scene.hpp"
#include "dsp.hpp"
#include "midi.hpp"
#include "multitrack.hpp"
#include "protocol.hpp"
#include "updater.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace axios24 {

size_t map_reg(uint8_t group, size_t ch, size_t param);

enum class ViewMode : int {
    Normal = 0,
    Analog = 1
};
const char* view_mode_label(ViewMode m);

enum class FaderLayer : int {
    Ch1_8 = 0,
    Ch9_16 = 1,
    Ch17_24 = 2,
    DigiFx = 3,
    Aux1_8 = 4,
    Dca1_4 = 5,
    AllInputs = 6
};

enum class TopNavTab : int {
    Mixer = 0,
    EditChannel = 1,
    PeqGeq = 2,
    Effects = 3,
    MediaRecord = 4,
    Settings = 5
};

enum class SettingsSubTab : int {
    Scene = 0,
    CopyPaste = 1,
    MuteGroup = 2,
    DcaGroup = 3,
    PhantomGroup = 4,
    Record = 5,
    PhonesMonitor = 6,
    MoreMeMatrix = 7,
    SignalGen = 8,
    Network = 9,
    Midi = 10,
    Shortcuts = 11,
    System = 12
};

enum class SelectedKind : uint8_t {
    Input = 1,
    Fx = 2,
    Output = 3,
    Dca = 4
};

struct SelectedChannel {
    SelectedKind kind = SelectedKind::Input;
    size_t idx = 0;

    static SelectedChannel Input(size_t i) { return {SelectedKind::Input, i}; }
    static SelectedChannel Fx(size_t i) { return {SelectedKind::Fx, i}; }
    static SelectedChannel Output(size_t i) { return {SelectedKind::Output, i}; }
    static SelectedChannel Dca(size_t i) { return {SelectedKind::Dca, i}; }

    std::pair<uint8_t, size_t> group_and_index() const {
        return {static_cast<uint8_t>(kind), idx};
    }

    size_t flat_id() const {
        switch (kind) {
            case SelectedKind::Input:  return idx > 25 ? 25 : idx;
            case SelectedKind::Fx:     return 26 + (idx > 1 ? 1 : idx);
            case SelectedKind::Output: return 28 + (idx > 9 ? 9 : idx);
            case SelectedKind::Dca:    return 38 + (idx > 3 ? 3 : idx);
        }
        return 0;
    }

    static SelectedChannel from_flat_id(size_t id) {
        if (id <= 25) return Input(id);
        if (id <= 27) return Fx(id - 26);
        if (id <= 37) return Output(id - 28);
        size_t d = (id >= 38) ? (id - 38) : 0;
        return Dca(d > 3 ? 3 : d);
    }

    bool operator==(const SelectedChannel& o) const {
        return kind == o.kind && idx == o.idx;
    }
    bool operator!=(const SelectedChannel& o) const {
        return !(*this == o);
    }
};

struct PeqBandData {
    PeqBandMode mode = PeqBandMode::Peaking;
    float freq_hz = 1000.0f;
    float gain_db = 0.0f;
    float q = 1.0f;
};

struct FxAlgoSpec {
    uint16_t id_1based;
    const char* name;
    const char* param1_name;
    const char* param2_name;
    uint16_t param1_max;
};

extern const std::array<FxAlgoSpec, 32> FX_ALGORITHMS;
std::string format_fx_param1(uint16_t algo_1based, uint16_t raw);
std::string format_fx_param2(uint16_t algo_1based, uint16_t raw);

enum class MediaSource : uint8_t {
    UsbMusic = 0,
    Bluetooth = 1,
    Optical = 2,
    Coaxial = 3
};
const char* media_source_label(MediaSource s);

enum class RepeatMode : int {
    RepeatAll = 0,
    RepeatOne = 1,
    Random = 2
};
const char* repeat_mode_label(RepeatMode r);

enum class SendsOnFaderKind : uint8_t {
    MainLR = 0,
    Aux = 1,
    Fx = 2
};

struct SendsOnFaderTarget {
    SendsOnFaderKind kind = SendsOnFaderKind::MainLR;
    size_t idx = 0;

    static SendsOnFaderTarget MainLR() { return {SendsOnFaderKind::MainLR, 0}; }
    static SendsOnFaderTarget Aux(size_t i) { return {SendsOnFaderKind::Aux, i}; }
    static SendsOnFaderTarget Fx(size_t i) { return {SendsOnFaderKind::Fx, i}; }

    bool is_main() const { return kind == SendsOnFaderKind::MainLR; }
    bool operator==(const SendsOnFaderTarget& o) const {
        return kind == o.kind && (kind == SendsOnFaderKind::MainLR || idx == o.idx);
    }
    bool operator!=(const SendsOnFaderTarget& o) const { return !(*this == o); }
    std::string label() const;
};

enum class ChannelPreset : int {
    VocalMasculino = 0,
    VocalFeminino = 1,
    LocucaoPastor = 2,
    BumboKick = 3,
    CaixaSnare = 4,
    TonsSurdo = 5,
    OverheadsPratos = 6,
    BaixoEletrico = 7,
    ViolaoAco = 8,
    GuitarraEletrica = 9,
    TecladoPiano = 10,
    FlatReset = 11
};

inline constexpr std::array<ChannelPreset, 12> ALL_CHANNEL_PRESETS = {
    ChannelPreset::VocalMasculino,
    ChannelPreset::VocalFeminino,
    ChannelPreset::LocucaoPastor,
    ChannelPreset::BumboKick,
    ChannelPreset::CaixaSnare,
    ChannelPreset::TonsSurdo,
    ChannelPreset::OverheadsPratos,
    ChannelPreset::BaixoEletrico,
    ChannelPreset::ViolaoAco,
    ChannelPreset::GuitarraEletrica,
    ChannelPreset::TecladoPiano,
    ChannelPreset::FlatReset
};
const char* channel_preset_label(ChannelPreset p);

struct MediaTrack {
    std::string folder;
    std::string title;
    uint32_t duration_secs = 0;
};

struct MediaPlayerState {
    MediaSource source = MediaSource::UsbMusic;
    bool usb_inserted = true;
    bool playing = false;
    RepeatMode repeat_mode = RepeatMode::RepeatAll;
    size_t current_track = 0;
    float position_secs = 42.0f;
    std::vector<MediaTrack> tracks;
    bool recording = false;
    float rec_seconds = 0.0f;

    MediaPlayerState();
};

struct NetworkConfig {
    bool wifi_mode_sta = false;
    std::string ap_ssid = "AXIOS24-AP";
    std::string ap_key = "12345678";
    std::string ap_ip = "192.168.4.1";
    std::string domain = "axios24.local";
    std::string sta_ssid = "Estudio_WiFi_5G";
    std::string sta_key;
    bool wifi_dhcp = true;
    std::string wifi_ip = "192.168.1.124";
    std::string wifi_netmask = "255.255.255.0";
    std::string wifi_gateway = "192.168.1.1";
    std::string wifi_dns = "8.8.8.8";
    bool eth_dhcp = true;
    std::string eth_ip = "192.168.1.200";
    std::string eth_netmask = "255.255.255.0";
    std::string eth_gateway = "192.168.1.1";
    std::string eth_dns = "8.8.8.8";
};

struct AbSlot {
    std::vector<std::pair<size_t, uint16_t>> slot_a;
    std::vector<std::pair<size_t, uint16_t>> slot_b;
    bool is_b = false;
};

template <typename T>
struct AsyncResultBox {
    std::mutex mtx;
    bool ready = false;
    T value{};
};

class Axios24State {
public:
    std::array<uint16_t, NUM_REGS> regs{};
    std::vector<std::array<uint16_t, NUM_REGS>> scenes;
    std::string preset_bin_path = "preset.bin";
    size_t active_scene_idx = 0;
    std::array<std::string, 16> scene_names;
    std::array<std::string, 60> channel_names;
    std::array<uint8_t, 60> channel_colors{};
    std::array<uint8_t, 24> custom_link_groups{};
    std::array<std::array<float, 31>, 10> output_geq_db{};
    std::array<bool, 10> output_geq_enabled{};

    ViewMode view_mode = ViewMode::Normal;
    FaderLayer layer = FaderLayer::Ch1_8;
    TopNavTab top_tab = TopNavTab::Mixer;
    SettingsSubTab settings_tab = SettingsSubTab::Scene;
    SelectedChannel selected_channel = SelectedChannel::Input(0);
    size_t selected_eq_band = 1;
    bool show_rta_on_eq = true;
    bool show_band_fills = true;
    bool show_connect_modal = true;
    bool dark_theme = true;
    std::optional<SelectedChannel> renaming_channel;
    std::string rename_buffer;
    bool console_locked = false;
    std::string lock_password_input;
    std::string stored_password = "1234";
    std::string current_pwd_input;
    std::string new_pwd_input;
    std::string confirm_pwd_input;
    bool scene_key_lock = false;
    size_t language_idx = 0;
    std::string device_name = "AXIOS24";
    std::string fw_version;

    std::optional<SelectedChannel> clipboard_channel;
    std::optional<std::pair<std::string, double>> status_toast;

    SendsOnFaderTarget sends_on_fader = SendsOnFaderTarget::MainLR();
    std::array<bool, 25> safe_unplugged_inputs{};
    std::array<float, 25> saved_fader_before_unplug{};
    bool phantom_safe_mute = true;
    std::string channel_search_query;
    bool show_search_bar = false;
    bool hide_unused_channels = false;
    bool show_stream_deck_macros = false;
    bool master_dim_active = false;
    std::pair<float, float> saved_master_lr_before_dim{0.0f, 0.0f};

    LiveAudioRtaEngine live_rta;
    float rta_peak_freq_hz = 1000.0f;
    float rta_peak_db = -85.0f;
    bool demo_running = false;
    double sim_time = 0.0;
    std::array<float, 60> channel_meters_db{};
    std::array<float, 64> rta_bins_db{};
    MediaPlayerState media;
    NetworkConfig net_cfg;
    HardwareLink hw_link;
    std::vector<DiscoveredDevice> discovered_devices;
    bool discovery_scanning = false;
    std::optional<std::string> local_pc_ip;
    std::string connect_ip = "172.14.10.1";
    std::string connect_serial_port = "COM3";
    std::vector<std::string> available_serial_ports;

    float tap_tempo_bpm = 120.0f;
    double tap_last_time = 0.0;
    size_t tap_subdivision = 0;
    bool virtual_soundcheck = false;
    bool afs2_live_active = false;
    double afs2_last_run = 0.0;
    size_t more_me_channel = 0;
    size_t more_me_aux = 0;
    std::array<std::array<float, 4>, 2> matrix_sends_db{};
    std::array<bool, 2> matrix_muted{false, false};

    std::array<bool, 42> recall_safe_channels{};
    std::vector<std::pair<std::array<uint16_t, NUM_REGS>, std::string>> undo_stack;
    std::array<float, 60> comp_gr_db{};
    double last_net_rx_time = 0.0;
    uint32_t net_ping_ms = 0;
    bool net_link_lost = false;
    MidiControllerEngine midi;

    bool automix_enabled = false;
    std::array<bool, 24> automix_channels{};
    std::array<float, 24> automix_atten_db{};
    std::optional<size_t> dca_spill;
    std::array<bool, 60> channel_clip_hold{};
    bool show_soundcheck_wizard = false;
    size_t soundcheck_step = 0;
    bool personal_monitor_locked = false;
    std::vector<std::optional<AbSlot>> ab_slots;
    MultitrackEngine multitrack;
    bool multitrack_auto_name = true;

    std::optional<ReleaseUpdateInfo> update_info;
    std::string update_status;
    bool update_checking = false;
    bool update_downloading = false;
    bool show_update_modal = false;

    // Duonn RD 1.0.3 Extended Bank (`0x2000..=0x3837`) & Hardware System State
    std::unordered_map<uint16_t, uint16_t> ext_regs;
    bool solo_mode_mix = false;
    bool hw_wifi_enabled = true;
    bool hw_panel_locked = false;
    uint8_t hw_panel_lamp = 80;
    std::optional<size_t> pending_phantom_ch;

    explicit Axios24State(bool auto_network_init = true);

    void toast(std::string msg);
    uint16_t get_reg(size_t reg) const;
    void set_reg(size_t reg, uint16_t val);
    void set_group_param(uint8_t group, size_t ch, size_t param, uint16_t val);

    const std::string& channel_name(SelectedChannel ch) const;
    void set_channel_name(SelectedChannel ch, std::string name);
    uint8_t channel_color_idx(SelectedChannel ch) const;
    void set_channel_color_idx(SelectedChannel ch, uint8_t color_idx);

    bool is_input_stereo_linked(size_t ch) const;
    void set_input_stereo_linked(size_t ch, bool linked);
    bool is_output_stereo_linked(size_t ch) const;
    void set_output_stereo_linked(size_t ch, bool linked);
    uint8_t input_custom_link_group(size_t ch) const;
    void set_input_custom_link_group(size_t ch, uint8_t grp);
    static const char* custom_link_group_label(uint8_t grp);
    std::optional<std::string> channel_link_badge(SelectedChannel sel) const;
    void ctrl_link_channel(SelectedChannel clicked);

    float input_preamp_gain_db(size_t ch) const;
    void set_input_preamp_gain_db(size_t ch, float db);
    bool input_phantom_48v(size_t ch) const;
    void set_input_phantom_48v(size_t ch, bool on);
    bool input_phase_invert(size_t ch) const;
    void set_input_phase_invert(size_t ch, bool inv);
    bool input_hiz(size_t ch) const;
    void set_input_hiz(size_t ch, bool on);
    float input_delay_ms(size_t ch) const;
    void set_input_delay_ms(size_t ch, float ms);
    int input_pan(size_t ch) const;
    void set_input_pan(size_t ch, int pan);

    bool input_gate_enabled(size_t ch) const;
    void set_input_gate_enabled(size_t ch, bool en);
    float input_gate_threshold_db(size_t ch) const;
    void set_input_gate_threshold_db(size_t ch, float db);
    float input_gate_attack_ms(size_t ch) const;
    void set_input_gate_attack_ms(size_t ch, float ms);
    float input_gate_hold_ms(size_t ch) const;
    void set_input_gate_hold_ms(size_t ch, float ms);
    float input_gate_release_ms(size_t ch) const;
    void set_input_gate_release_ms(size_t ch, float ms);

    bool comp_enabled(uint8_t group, size_t ch) const;
    void set_comp_enabled(uint8_t group, size_t ch, bool en);
    float comp_threshold_db(uint8_t group, size_t ch) const;
    void set_comp_threshold_db(uint8_t group, size_t ch, float db);
    float comp_ratio(uint8_t group, size_t ch) const;
    void set_comp_ratio(uint8_t group, size_t ch, float ratio);
    float comp_attack_ms(uint8_t group, size_t ch) const;
    void set_comp_attack_ms(uint8_t group, size_t ch, float ms);
    float comp_release_ms(uint8_t group, size_t ch) const;
    void set_comp_release_ms(uint8_t group, size_t ch, float ms);
    float comp_gain_db(uint8_t group, size_t ch) const;
    void set_comp_gain_db(uint8_t group, size_t ch, float db);

    static size_t peq_band_count(uint8_t group);
    bool eq_enabled(uint8_t group, size_t ch) const;
    void set_eq_enabled(uint8_t group, size_t ch, bool en);
    static float decode_freq_reg(uint16_t raw);
    static uint16_t encode_freq_reg(float freq_hz);
    float hpf_freq_hz(uint8_t group, size_t ch) const;
    void set_hpf_freq_hz(uint8_t group, size_t ch, float freq_hz);
    std::pair<FilterFamily, FilterSlope> hpf_family_slope(uint8_t group, size_t ch) const;
    void set_hpf_family_slope(uint8_t group, size_t ch, FilterFamily fam, FilterSlope slope);
    float lpf_freq_hz(uint8_t group, size_t ch) const;
    void set_lpf_freq_hz(uint8_t group, size_t ch, float freq_hz);
    std::pair<FilterFamily, FilterSlope> lpf_family_slope(uint8_t group, size_t ch) const;
    void set_lpf_family_slope(uint8_t group, size_t ch, FilterFamily fam, FilterSlope slope);
    PeqBandData peq_band(uint8_t group, size_t ch, size_t band_idx) const;
    void set_peq_band(uint8_t group, size_t ch, size_t band_idx, PeqBandData data);
    void reset_peq(uint8_t group, size_t ch);

    static float decode_fader_db(uint16_t raw);
    static uint16_t encode_fader_db(float db, float max_db);
    float channel_fader_db(SelectedChannel sel) const;
    void set_channel_fader_db(SelectedChannel sel, float db);
    bool channel_muted(SelectedChannel sel) const;
    void set_channel_muted(SelectedChannel sel, bool muted);
    void set_output_geq_enabled(size_t out_idx, bool en);
    void set_output_geq_db(size_t out_idx, size_t band, float db);
    void reset_output_geq(size_t out_idx);
    bool channel_solo(SelectedChannel sel) const;
    void set_channel_solo(SelectedChannel sel, bool solo);

    float input_aux_send_db(size_t ch, size_t aux_idx) const;
    void set_input_aux_send_db(size_t ch, size_t aux_idx, float db);
    bool input_aux_pre_fader(size_t ch, size_t aux_idx) const;
    void set_input_aux_pre_fader(size_t ch, size_t aux_idx, bool pre);
    float input_fx_send_db(size_t ch, size_t fx_idx) const;
    void set_input_fx_send_db(size_t ch, size_t fx_idx, float db);
    bool input_to_main_lr(size_t ch) const;
    void set_input_to_main_lr(size_t ch, bool on);

    bool output_phase_invert(size_t ch) const;
    void set_output_phase_invert(size_t ch, bool inv);
    float output_delay_ms(size_t ch) const;
    void set_output_delay_ms(size_t ch, float ms);

    uint16_t fx_algo_id(size_t fx_idx) const;
    void set_fx_algo_id(size_t fx_idx, uint16_t algo_1based);
    uint16_t fx_param1(size_t fx_idx) const;
    void set_fx_param1(size_t fx_idx, uint16_t val);
    uint16_t fx_param2(size_t fx_idx) const;
    void set_fx_param2(size_t fx_idx, uint16_t val);
    float fx_aux_send_db(size_t fx_idx, size_t aux_idx) const;
    void set_fx_aux_send_db(size_t fx_idx, size_t aux_idx, float db);

    bool is_in_dca_group(size_t dca_idx, size_t flat_ch) const;
    void set_in_dca_group(size_t dca_idx, size_t flat_ch, bool member);
    void clear_dca_group(size_t dca_idx);

    void tap_tempo_hit(size_t fx_idx);
    void apply_tap_tempo_to_fx(size_t fx_idx);
    void run_afs2_feedback_hunt();
    void toggle_virtual_soundcheck();
    void adjust_more_me_band(float delta_db);

    bool is_in_mute_group(size_t mg_idx, size_t flat_ch) const;
    void set_in_mute_group(size_t mg_idx, size_t flat_ch, bool member);
    bool mute_group_active(size_t mg_idx) const;
    void set_mute_group_active(size_t mg_idx, bool active);

    bool is_in_phantom_group(size_t pg_idx, size_t ch) const;
    void set_in_phantom_group(size_t pg_idx, size_t ch, bool member);
    bool phantom_group_active(size_t pg_idx) const;
    void set_phantom_group_active(size_t pg_idx, bool active);

    float phones_level_db() const;
    void set_phones_level_db(float db);
    bool signal_gen_enabled() const;
    void set_signal_gen_enabled(bool en);
    uint16_t signal_gen_type() const;
    void set_signal_gen_type(uint16_t t);
    float signal_gen_freq_hz() const;
    void set_signal_gen_freq_hz(float freq_hz);
    float signal_gen_level_db() const;
    void set_signal_gen_level_db(float db);
    bool signal_gen_dest(size_t out_idx) const;
    void set_signal_gen_dest(size_t out_idx, bool on);

    void push_undo(std::string desc);
    void undo();
    void recall_scene(size_t idx);
    void save_scene(size_t idx);
    void reset_scene_to_default(size_t idx);
    void export_scn_file(const std::string& path);
    void import_scn_file(const std::string& path);
    void paste_channel_from(SelectedChannel src, SelectedChannel dst);

    void apply_dynamics_preset(SelectedChannel sel, size_t preset_idx);
    void reconnect_last_hardware();
    void clear_all_clips();
    void set_media_source(MediaSource src);
    bool is_ab_b_active(SelectedChannel sel) const;
    void toggle_ab_compare(SelectedChannel sel);
    void copy_a_to_b(SelectedChannel sel);
    bool is_hpf_active(SelectedChannel sel) const;
    void toggle_quick_hpf_100hz(SelectedChannel sel);
    void clean_fx_return_eq(size_t fx_idx);

    void load_multitrack_files(const std::vector<std::string>& paths);
    void sync_multitrack_dsp();

    void save_user_prefs() const;
    void load_user_prefs();
    void set_demo_running(bool run);
    void refresh_discovery();
    void apply_network_config();
    void check_for_updates();
    void start_hot_update();
    void tick(float dt);

    float effective_fader_db(SelectedChannel sel) const;
    void set_effective_fader_db(SelectedChannel sel, float db);
    float effective_fader_max_db(SelectedChannel sel) const;

    bool is_safe_unplugged(size_t ch) const;
    bool all_safe_unplugged() const;
    void toggle_safe_unplug(size_t ch);
    void toggle_safe_unplug_all();
    std::vector<size_t> disconnected_lr_channels() const;
    void fix_all_routing_to_main_lr();
    void sync_full_console_to_hardware();
    void sync_from_hardware();
    static std::string sanitize_ascii_name(const std::string& input);
    void run_auto_gain(size_t ch);
    void apply_anti_feedback_notch(uint8_t group, size_t ch);
    void toggle_master_dim();
    bool any_channel_soloed() const;
    void clear_all_solos();
    uint16_t get_ext_reg(uint16_t dev_reg) const;
    void set_ext_reg(uint16_t dev_reg, uint16_t val);
    void set_solo_mode_mix(bool mix);
    void set_hw_wifi_enabled(bool on);
    void set_hw_panel_lock(bool locked, const std::string& pwd);
    void set_hw_scene_key_lock(bool locked);
    void set_hw_panel_lamp(uint8_t brightness);
    void trigger_stream_deck_macro(size_t idx);
    void apply_channel_preset(SelectedChannel sel, ChannelPreset preset);

private:
    void set_single_channel_muted(SelectedChannel sel, bool muted);
    void set_channel_solo_raw(SelectedChannel sel, bool solo);
    void set_safe_unplug_state(size_t ch, bool active);
    void save_auto_backup() const;

    struct UpdateCheckRes {
        bool ok = false;
        std::optional<ReleaseUpdateInfo> info;
        std::string err;
    };
    struct UpdateApplyRes {
        bool ok = false;
        std::string err;
    };

    std::shared_ptr<AsyncResultBox<std::vector<DiscoveredDevice>>> discovery_box_;
    std::shared_ptr<AsyncResultBox<UpdateCheckRes>> update_check_box_;
    std::shared_ptr<AsyncResultBox<UpdateApplyRes>> update_apply_box_;
};

} // namespace axios24
