#pragma once
#include "default_scene.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace axios24 {

constexpr size_t SCENE_BLOCK_SIZE = 0x3000;
constexpr size_t PRESET_BIN_SIZE = SCENE_BLOCK_SIZE * 16; // 0x30000 = 196,608 bytes
constexpr uint16_t UDP_LOCAL_PORT = 1080;
constexpr uint16_t UDP_REMOTE_PORT = 8086;
constexpr uint16_t TCP_REMOTE_PORT = 8087;
constexpr uint32_t SERIAL_BAUD = 115200;
constexpr size_t AX24E_NUM_REGS = 0x0DBE; // 3518

inline constexpr std::array<uint16_t, 20> VU_METER_REGS = {
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
    0x29, 0x2A,
    0x2B, 0x2C, 0x2D, 0x2E, 0x2F
};

struct FactoryIpInfo {
    const char* ip;
    const char* label;
};

inline constexpr std::array<FactoryIpInfo, 4> DUONN_FACTORY_IPS = {{
    {"172.14.10.1", "Axios 24 (Padrão Novo)"},
    {"192.168.4.1", "Axios 24 (AP Legado)"},
    {"172.14.11.1", "Axios 16"},
    {"172.14.30.1", "Axios 32"},
}};

inline constexpr uint16_t EXT_REG_BASE = 0x2000;
inline constexpr uint16_t EXT_REG_END = 0x3837;
inline constexpr uint16_t REG_RD_LOCK_STATUS = 0x0CE6;
inline constexpr uint16_t REG_RD_LIMITER_GLOBAL = 0x2001;
inline constexpr uint16_t REG_RD_SOLO_MODE = 0x2008;
inline constexpr uint16_t REG_RD_CLEAR_SOLO = 0x2009;

enum class FirmwareLayout : int {
    Legacy = 0,
    Ax24e2511 = 1,
    DuonnRd103 = 2
};

inline bool firmware_is_duonn_rd(FirmwareLayout layout) {
    return layout == FirmwareLayout::DuonnRd103;
}

const char* firmware_layout_label(FirmwareLayout layout);
size_t firmware_layout_num_regs(FirmwareLayout layout);
uint16_t firmware_to_device(FirmwareLayout layout, uint16_t reg);
std::optional<uint16_t> firmware_from_device(FirmwareLayout layout, uint16_t reg);
std::optional<FirmwareLayout> firmware_detect(const std::string& dev_name, const std::string& fw_version);

uint16_t crc16_axios(const uint8_t* data, size_t len);
inline uint16_t crc16_axios(const std::vector<uint8_t>& data) {
    return crc16_axios(data.data(), data.size());
}

std::vector<uint8_t> build_frame(uint8_t cmd, const uint8_t* payload, size_t payload_len);
inline std::vector<uint8_t> build_frame(uint8_t cmd, const std::vector<uint8_t>& payload) {
    return build_frame(cmd, payload.data(), payload.size());
}

struct ParsedFrame {
    uint8_t cmd = 0;
    const uint8_t* payload = nullptr;
    size_t payload_len = 0;
};

std::optional<ParsedFrame> parse_frame(const uint8_t* frame, size_t len);
inline std::optional<ParsedFrame> parse_frame(const std::vector<uint8_t>& frame) {
    return parse_frame(frame.data(), frame.size());
}

std::vector<uint8_t> build_param_write_frame(const std::pair<uint16_t, uint16_t>* pairs, size_t count);
inline std::vector<uint8_t> build_param_write_frame(const std::vector<std::pair<uint16_t, uint16_t>>& pairs) {
    return build_param_write_frame(pairs.data(), pairs.size());
}

std::vector<uint8_t> build_param_read_frame(const uint16_t* regs, size_t count);
inline std::vector<uint8_t> build_param_read_frame(const std::vector<uint16_t>& regs) {
    return build_param_read_frame(regs.data(), regs.size());
}

std::vector<uint8_t> build_demo_cmd_frame(bool start);
std::vector<uint8_t> build_scene_op_frame(uint8_t scene_1based, bool save);
std::vector<uint8_t> build_kv_frame(const std::string& kv_text, bool is_set);
std::vector<uint8_t> build_media_source_frame(uint8_t source_id);

std::vector<uint8_t> encode_scene_block(const std::array<uint16_t, NUM_REGS>& regs);
std::optional<std::array<uint16_t, NUM_REGS>> decode_scene_block(const uint8_t* block, size_t len);

std::vector<std::array<uint16_t, NUM_REGS>> load_or_create_preset_bin(const std::string& path);
bool save_preset_bin(const std::string& path, const std::vector<std::array<uint16_t, NUM_REGS>>& scenes);

struct OfficialSceneFile {
    std::string name;
    std::vector<std::string> text;
    std::array<uint16_t, NUM_REGS> regs{};
    std::vector<std::pair<uint16_t, uint16_t>> ext_regs;
    FirmwareLayout detected_layout = FirmwareLayout::Legacy;
};

std::optional<OfficialSceneFile> decode_official_scn(const std::vector<uint8_t>& bytes);
std::vector<uint8_t> encode_official_scn(
    size_t scene_num,
    const std::string& scene_name,
    const std::array<std::string, 60>& channel_names,
    const std::array<uint16_t, NUM_REGS>& regs,
    FirmwareLayout layout
);

enum class ConnectionKind : int {
    Demo = 0,
    Udp = 1,
    Tcp = 2,
    Serial = 3
};

struct ConnectionMode {
    ConnectionKind kind = ConnectionKind::Demo;
    std::string ip = "172.14.10.1";
    uint16_t port = UDP_REMOTE_PORT;
    std::string port_name = "COM3";
    uint32_t baud = SERIAL_BAUD;

    static ConnectionMode Demo() {
        return ConnectionMode{};
    }
    static ConnectionMode Udp(std::string ip_addr, uint16_t p) {
        ConnectionMode m;
        m.kind = ConnectionKind::Udp;
        m.ip = std::move(ip_addr);
        m.port = p;
        return m;
    }
    static ConnectionMode Tcp(std::string ip_addr, uint16_t p) {
        ConnectionMode m;
        m.kind = ConnectionKind::Tcp;
        m.ip = std::move(ip_addr);
        m.port = p;
        return m;
    }
    static ConnectionMode Serial(std::string com, uint32_t b) {
        ConnectionMode m;
        m.kind = ConnectionKind::Serial;
        m.port_name = std::move(com);
        m.baud = b;
        return m;
    }

    bool is_demo() const { return kind == ConnectionKind::Demo; }
    std::string label() const;
};

struct DiscoveredDevice {
    std::string name;
    std::string ip;
    std::string fw_version;
};

enum class NetEventKind {
    ParamUpdates,
    ChannelName,
    SceneName,
    RtaLevels,
    KvReply,
    DeviceDiscovered,
    Connected,
    Error
};

struct NetEvent {
    NetEventKind kind = NetEventKind::Connected;
    std::vector<std::pair<uint16_t, uint16_t>> param_updates;
    size_t index = 0; // ch or slot
    std::string text;
    std::vector<uint8_t> rta_levels;
    DiscoveredDevice device;
};

class HardwareLink {
public:
    ConnectionMode mode = ConnectionMode::Demo();
    FirmwareLayout firmware_layout = FirmwareLayout::Ax24e2511;

    HardwareLink();
    ~HardwareLink();

    void connect(const ConnectionMode& new_mode);
    void disconnect();

    void send_frame(std::vector<uint8_t> frame);
    void send_param(uint16_t reg, uint16_t val);
    void send_raw_device_reg(uint16_t dev_reg, uint16_t val);
    void read_raw_device_regs(const std::vector<uint16_t>& regs);
    void send_kv(const std::string& kv_text, bool is_set);
    void sync_all_registers(const std::array<uint16_t, NUM_REGS>& regs);
    void read_all_registers();
    void read_duonn_rd_status();

    std::vector<NetEvent> poll_events();

private:
    struct SharedSession {
        std::atomic<bool> stop{false};
        std::mutex out_mtx;
        std::deque<std::vector<uint8_t>> out_q;
        std::mutex in_mtx;
        std::deque<NetEvent> in_q;

        void push_event(NetEvent ev) {
            std::lock_guard<std::mutex> lk(in_mtx);
            in_q.push_back(std::move(ev));
        }
    };

    std::shared_ptr<SharedSession> session_;
    std::thread worker_;
};

std::optional<std::string> detect_local_ipv4();
std::vector<DiscoveredDevice> probe_udp_devices();
std::vector<std::string> list_serial_ports();
void ensure_winsock_initialized();

} // namespace axios24
