#include "protocol.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace axios24 {

namespace {

constexpr std::array<uint8_t, 128> SCN_XOR_KEY = {
    0x7d, 0x85, 0xe9, 0x07, 0xec, 0xf3, 0x32, 0xb9, 0x74, 0xa2, 0x37, 0x92, 0x1c, 0x37, 0x04, 0x2c,
    0x5c, 0x3e, 0xf2, 0xaf, 0x80, 0x83, 0xa0, 0xfa, 0xe1, 0x2d, 0x03, 0xcb, 0xaa, 0xae, 0x02, 0x8f,
    0x49, 0x4e, 0xe5, 0x42, 0x14, 0xec, 0xb8, 0xe2, 0xbe, 0x6b, 0x43, 0x15, 0x2e, 0x8b, 0x1d, 0x01,
    0x30, 0xb2, 0x89, 0x22, 0x3d, 0x8d, 0x9e, 0xd0, 0x14, 0xd1, 0xf8, 0x68, 0xc5, 0xec, 0x69, 0x67,
    0x39, 0xe6, 0x1c, 0xfe, 0x93, 0x48, 0x44, 0x02, 0xdd, 0x7b, 0x8c, 0x67, 0xc9, 0xcc, 0xb6, 0x56,
    0x62, 0x84, 0x69, 0x7f, 0x18, 0x28, 0xcb, 0xbd, 0xc3, 0x06, 0x32, 0x83, 0xfd, 0xa2, 0x8b, 0x9a,
    0xa4, 0x5e, 0x80, 0x6b, 0x36, 0x21, 0x5a, 0x82, 0x4e, 0xbf, 0x1d, 0x58, 0x46, 0xf2, 0xb8, 0x5e,
    0xb2, 0xe5, 0x5d, 0xeb, 0x69, 0x6c, 0x57, 0x04, 0xa4, 0x5f, 0x2a, 0x21, 0xa9, 0x11, 0x68, 0xa2,
};

std::string trim_str(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == '\0' || std::isspace(static_cast<unsigned char>(s[start])))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == '\0' || std::isspace(static_cast<unsigned char>(s[end - 1])))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string to_upper_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

std::optional<std::string> extract_json_string(const std::string& src, const std::string& key) {
    std::string pat = "\"" + key + "\":\"";
    size_t pos = src.find(pat);
    if (pos == std::string::npos) return std::nullopt;
    size_t start = pos + pat.size();
    std::string out;
    bool escaped = false;
    for (size_t i = start; i < src.size(); ++i) {
        char ch = src[i];
        if (escaped) {
            out.push_back(ch);
            escaped = false;
        } else if (ch == '\\') {
            escaped = true;
        } else if (ch == '"') {
            return out;
        } else {
            out.push_back(ch);
        }
    }
    return std::nullopt;
}

std::vector<std::string> extract_json_string_array(const std::string& src, const std::string& key) {
    std::vector<std::string> items;
    std::string pat = "\"" + key + "\":[";
    size_t pos = src.find(pat);
    if (pos == std::string::npos) return items;
    size_t i = pos + pat.size();
    while (i < src.size()) {
        char c = src[i];
        if (c == ']') break;
        if (c == '"') {
            ++i;
            std::string s;
            bool esc = false;
            while (i < src.size()) {
                char ch = src[i++];
                if (esc) {
                    s.push_back(ch);
                    esc = false;
                } else if (ch == '\\') {
                    esc = true;
                } else if (ch == '"') {
                    break;
                } else {
                    s.push_back(ch);
                }
            }
            items.push_back(std::move(s));
        } else {
            ++i;
        }
    }
    return items;
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::optional<uint16_t> parse_hex4(const char* p) {
    int n0 = hex_nibble(p[0]);
    int n1 = hex_nibble(p[1]);
    int n2 = hex_nibble(p[2]);
    int n3 = hex_nibble(p[3]);
    if (n0 < 0 || n1 < 0 || n2 < 0 || n3 < 0) return std::nullopt;
    return static_cast<uint16_t>((n0 << 12) | (n1 << 8) | (n2 << 4) | n3);
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    return out;
}

void disable_udp_connreset(SOCKET s) {
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
    BOOL new_behavior = FALSE;
    DWORD bytes_returned = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &new_behavior, sizeof(new_behavior), nullptr, 0, &bytes_returned, nullptr, nullptr);
}

void set_socket_recv_timeout_ms(SOCKET s, DWORD ms) {
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms));
}

void enable_socket_broadcast(SOCKET s) {
    BOOL bcast = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));
}

std::optional<std::pair<std::string, std::string>> parse_discovery_reply(uint8_t cmd, const uint8_t* payload, size_t len) {
    if (cmd == 0x00 && len >= 5) {
        uint16_t model = static_cast<uint16_t>((static_cast<uint16_t>(payload[1]) << 8) | payload[2]);
        const uint8_t* raw_name = payload + 5;
        size_t raw_len = len - 5;
        size_t end = 0;
        while (end < raw_len && raw_name[end] != 0) ++end;
        std::string name_str = trim_str(std::string(reinterpret_cast<const char*>(raw_name), end));
        std::string upper = to_upper_ascii(name_str);
        std::string name = (name_str.empty() || upper == "UNNAMED") ? "AXIOS24E" : name_str;
        std::string fw;
        if (model == 0xE001) {
            fw = "AX24E.25.11.01.001";
        } else {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "0x%04X", model);
            fw = buf;
        }
        return std::make_pair(name, fw);
    }
    if (cmd == 0x39 || cmd == 0x00) {
        std::string text(reinterpret_cast<const char*>(payload), len);
        std::string name = "AXIOS24";
        std::string fw = "V1.0";
        std::istringstream iss(text);
        std::string line;
        while (std::getline(iss, line)) {
            if (line.rfind("DEVNAME=", 0) == 0) {
                std::string v = trim_str(line.substr(8));
                if (!v.empty()) name = v;
            } else if (line.rfind("FW_VER=", 0) == 0) {
                fw = trim_str(line.substr(7));
            }
        }
        return std::make_pair(name, fw);
    }
    return std::nullopt;
}

template <typename PushFn>
void handle_incoming_bytes(const uint8_t* data, size_t len, const std::string* src_ip, PushFn&& push_ev) {
    auto parsed = parse_frame(data, len);
    if (!parsed) return;
    uint8_t cmd = parsed->cmd;
    const uint8_t* payload = parsed->payload;
    size_t plen = parsed->payload_len;

    switch (cmd) {
        case 0x03:
        case 0x06:
        case 0x25: {
            std::vector<std::pair<uint16_t, uint16_t>> pairs;
            pairs.reserve(plen / 4);
            for (size_t i = 0; i + 4 <= plen; i += 4) {
                uint16_t reg = static_cast<uint16_t>((static_cast<uint16_t>(payload[i]) << 8) | payload[i + 1]);
                uint16_t val = static_cast<uint16_t>((static_cast<uint16_t>(payload[i + 2]) << 8) | payload[i + 3]);
                pairs.emplace_back(reg, val);
            }
            if (!pairs.empty()) {
                NetEvent ev;
                ev.kind = NetEventKind::ParamUpdates;
                ev.param_updates = std::move(pairs);
                push_ev(std::move(ev));
            }
            break;
        }
        case 0x2E: {
            if (plen >= 1) {
                size_t ch = payload[0];
                std::string nm = trim_str(std::string(reinterpret_cast<const char*>(payload + 1), plen - 1));
                if (ch < 60 && !nm.empty()) {
                    NetEvent ev;
                    ev.kind = NetEventKind::ChannelName;
                    ev.index = ch;
                    ev.text = std::move(nm);
                    push_ev(std::move(ev));
                }
            }
            break;
        }
        case 0x04: {
            if (plen >= 1) {
                size_t slot = payload[0];
                std::string nm = trim_str(std::string(reinterpret_cast<const char*>(payload + 1), plen - 1));
                if (slot >= 1 && slot <= 16 && !nm.empty()) {
                    NetEvent ev;
                    ev.kind = NetEventKind::SceneName;
                    ev.index = slot;
                    ev.text = std::move(nm);
                    push_ev(std::move(ev));
                }
            }
            break;
        }
        case 0x46: {
            if (plen >= 3) {
                NetEvent ev;
                ev.kind = NetEventKind::RtaLevels;
                ev.rta_levels.assign(payload + 2, payload + plen);
                push_ev(std::move(ev));
            }
            break;
        }
        case 0x39:
        case 0x3A:
        case 0x00: {
            if (cmd == 0x39 || cmd == 0x3A) {
                std::string txt(reinterpret_cast<const char*>(payload), plen);
                if (!trim_str(txt).empty()) {
                    NetEvent ev;
                    ev.kind = NetEventKind::KvReply;
                    ev.text = std::move(txt);
                    push_ev(std::move(ev));
                }
            }
            if (cmd != 0x3A && src_ip != nullptr) {
                if (auto disc = parse_discovery_reply(cmd, payload, plen)) {
                    NetEvent ev;
                    ev.kind = NetEventKind::DeviceDiscovered;
                    ev.device.name = disc->first;
                    ev.device.ip = *src_ip;
                    ev.device.fw_version = disc->second;
                    push_ev(std::move(ev));
                }
            }
            break;
        }
        default:
            break;
    }
}

bool connect_tcp_with_timeout(SOCKET s, const sockaddr_in& addr, int timeout_ms) {
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
    int rc = ::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            return false;
        }
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(s, &wfds);
        FD_SET(s, &efds);
        timeval tv{};
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        int sel = ::select(0, nullptr, &wfds, &efds, &tv);
        if (sel <= 0 || FD_ISSET(s, &efds) || !FD_ISSET(s, &wfds)) {
            return false;
        }
        int so_err = 0;
        int optlen = sizeof(so_err);
        getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &optlen);
        if (so_err != 0) return false;
    }
    nonblock = 0;
    ioctlsocket(s, FIONBIO, &nonblock);
    return true;
}

bool send_all_tcp(SOCKET s, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = ::send(s, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

} // namespace

void ensure_winsock_initialized() {
    static std::once_flag once;
    std::call_once(once, []() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    });
}

const char* firmware_layout_label(FirmwareLayout layout) {
    switch (layout) {
        case FirmwareLayout::Legacy:     return "Legado v1.0.25.0328 (3413 regs)";
        case FirmwareLayout::Ax24e2511:  return "AX24E 25.11.01.001 (3518 regs)";
        case FirmwareLayout::DuonnRd103: return "AX24E DUONN-RD 1.0.3 (3518 + Ext 0x2000)";
    }
    return "AX24E 25.11.01.001 (3518 regs)";
}

size_t firmware_layout_num_regs(FirmwareLayout layout) {
    return (layout == FirmwareLayout::Legacy) ? NUM_REGS : AX24E_NUM_REGS;
}

uint16_t firmware_to_device(FirmwareLayout layout, uint16_t reg) {
    if (layout == FirmwareLayout::Legacy) return reg;
    if (reg < 0xB2F) return reg;
    if (reg <= 0xC00) return static_cast<uint16_t>(reg + 0x24);
    return static_cast<uint16_t>(reg + 0x69);
}

std::optional<uint16_t> firmware_from_device(FirmwareLayout layout, uint16_t reg) {
    if (reg >= EXT_REG_BASE) return std::nullopt;
    uint16_t r = reg;
    if (layout == FirmwareLayout::Ax24e2511 || layout == FirmwareLayout::DuonnRd103) {
        if (reg < 0xB2F) {
            r = reg;
        } else if (reg < 0xB53) {
            return std::nullopt;
        } else if (reg <= 0xC24) {
            r = static_cast<uint16_t>(reg - 0x24);
        } else if (reg < 0xC6A) {
            return std::nullopt;
        } else {
            r = static_cast<uint16_t>(reg - 0x69);
        }
    }
    if (static_cast<size_t>(r) < NUM_REGS) return r;
    return std::nullopt;
}

std::optional<FirmwareLayout> firmware_detect(const std::string& dev_name, const std::string& fw_version) {
    std::string s = to_upper_ascii(dev_name + " " + fw_version);
    if (s.find("DUONN-RD") != std::string::npos ||
        s.find("DUONN_RD") != std::string::npos ||
        s.find("RD 1.0") != std::string::npos ||
        s.find("RD-1.0") != std::string::npos) {
        return FirmwareLayout::DuonnRd103;
    }
    if (s.find("AX24E") != std::string::npos ||
        s.find("AXIOS24E") != std::string::npos ||
        s.find("25.11") != std::string::npos) {
        return FirmwareLayout::Ax24e2511;
    }
    if (s.find("1.0.25.0328") != std::string::npos) {
        return FirmwareLayout::Legacy;
    }
    return std::nullopt;
}

uint16_t crc16_axios(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            if ((crc & 1u) != 0) {
                crc = static_cast<uint16_t>((crc >> 1) ^ 0xA001u);
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

std::vector<uint8_t> build_frame(uint8_t cmd, const uint8_t* payload, size_t payload_len) {
    uint8_t len_field = static_cast<uint8_t>(payload_len + 3);
    std::vector<uint8_t> frame;
    frame.reserve(payload_len + 5);
    frame.push_back(0x80);
    frame.push_back(len_field);
    frame.push_back(cmd);
    if (payload && payload_len > 0) {
        frame.insert(frame.end(), payload, payload + payload_len);
    }
    uint16_t crc = crc16_axios(frame.data(), frame.size());
    frame.push_back(static_cast<uint8_t>(crc >> 8));
    frame.push_back(static_cast<uint8_t>(crc & 0xFF));
    return frame;
}

std::optional<ParsedFrame> parse_frame(const uint8_t* frame, size_t len) {
    if (!frame || len < 5 || frame[0] != 0x80) {
        return std::nullopt;
    }
    size_t crc_offset = (frame[1] == 0xFF && frame[2] == 0xFF) ? 0x106 : static_cast<size_t>(frame[1]);
    if (len < crc_offset + 2 || crc_offset < 3) {
        return std::nullopt;
    }
    uint16_t expected = crc16_axios(frame, crc_offset);
    uint16_t actual = static_cast<uint16_t>((static_cast<uint16_t>(frame[crc_offset]) << 8) | frame[crc_offset + 1]);
    if (expected != actual) {
        return std::nullopt;
    }
    ParsedFrame pf;
    pf.cmd = frame[2];
    pf.payload = frame + 3;
    pf.payload_len = crc_offset - 3;
    return pf;
}

std::vector<uint8_t> build_param_write_frame(const std::pair<uint16_t, uint16_t>* pairs, size_t count) {
    size_t n = std::min<size_t>(count, 0x3C);
    std::vector<uint8_t> payload;
    payload.reserve(n * 4);
    for (size_t i = 0; i < n; ++i) {
        uint16_t reg = pairs[i].first;
        uint16_t val = pairs[i].second;
        payload.push_back(static_cast<uint8_t>(reg >> 8));
        payload.push_back(static_cast<uint8_t>(reg & 0xFF));
        payload.push_back(static_cast<uint8_t>(val >> 8));
        payload.push_back(static_cast<uint8_t>(val & 0xFF));
    }
    return build_frame(0x03, payload);
}

std::vector<uint8_t> build_param_read_frame(const uint16_t* regs, size_t count) {
    size_t n = std::min<size_t>(count, 0x3C);
    std::vector<uint8_t> payload;
    payload.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        uint16_t reg = regs[i];
        payload.push_back(static_cast<uint8_t>(reg >> 8));
        payload.push_back(static_cast<uint8_t>(reg & 0xFF));
    }
    return build_frame(0x06, payload);
}

std::vector<uint8_t> build_demo_cmd_frame(bool start) {
    uint8_t payload[4] = {0x13, static_cast<uint8_t>(start ? 0x01 : 0x00), 0x00, 0x00};
    return build_frame(0x26, payload, 4);
}

std::vector<uint8_t> build_scene_op_frame(uint8_t scene_1based, bool save) {
    uint8_t cmd = save ? 0x11 : 0x01;
    return build_frame(cmd, &scene_1based, 1);
}

std::vector<uint8_t> build_kv_frame(const std::string& kv_text, bool is_set) {
    uint8_t cmd = is_set ? 0x3A : 0x39;
    return build_frame(cmd, reinterpret_cast<const uint8_t*>(kv_text.data()), kv_text.size());
}

std::vector<uint8_t> build_media_source_frame(uint8_t source_id) {
    uint8_t payload[3] = {0x00, 0x00, 0xB5};
    switch (source_id) {
        case 0: payload[0] = 0x00; payload[1] = 0x00; payload[2] = 0xA8; break; // USB Music / Player
        case 1: payload[0] = 0x00; payload[1] = 0x00; payload[2] = 0xC7; break; // Bluetooth
        case 2: payload[0] = 0x01; payload[1] = 0x00; payload[2] = 0xC3; break; // Optical
        case 3: payload[0] = 0x02; payload[1] = 0x00; payload[2] = 0xC3; break; // Coaxial
        default: payload[0] = 0x00; payload[1] = 0x00; payload[2] = 0xB5; break; // USB Audio
    }
    return build_frame(0x72, payload, 3);
}

std::vector<uint8_t> encode_scene_block(const std::array<uint16_t, NUM_REGS>& regs) {
    std::vector<uint8_t> block(SCENE_BLOCK_SIZE, 0);
    for (size_t i = 0; i < NUM_REGS; ++i) {
        uint16_t val = regs[i];
        block[i * 2] = static_cast<uint8_t>(val & 0xFF);
        block[i * 2 + 1] = static_cast<uint8_t>(val >> 8);
    }
    block[0x2FD8] = 0;
    uint16_t crc = crc16_axios(block.data(), 0x2FFE);
    block[0x2FFE] = static_cast<uint8_t>(crc & 0xFF);
    block[0x2FFF] = static_cast<uint8_t>(crc >> 8);
    return block;
}

std::optional<std::array<uint16_t, NUM_REGS>> decode_scene_block(const uint8_t* block, size_t len) {
    if (!block || len < SCENE_BLOCK_SIZE) return std::nullopt;
    std::array<uint16_t, NUM_REGS> regs{};
    for (size_t i = 0; i < NUM_REGS; ++i) {
        regs[i] = static_cast<uint16_t>(block[i * 2] | (static_cast<uint16_t>(block[i * 2 + 1]) << 8));
    }
    return regs;
}

std::vector<std::array<uint16_t, NUM_REGS>> load_or_create_preset_bin(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (ifs) {
        auto sz = ifs.tellg();
        if (sz == static_cast<std::streamoff>(PRESET_BIN_SIZE)) {
            ifs.seekg(0, std::ios::beg);
            std::vector<uint8_t> data(PRESET_BIN_SIZE);
            if (ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(PRESET_BIN_SIZE))) {
                std::vector<std::array<uint16_t, NUM_REGS>> scenes;
                scenes.reserve(16);
                for (size_t s = 0; s < 16; ++s) {
                    size_t start = s * SCENE_BLOCK_SIZE;
                    if (auto r = decode_scene_block(data.data() + start, SCENE_BLOCK_SIZE)) {
                        scenes.push_back(*r);
                    } else {
                        scenes.push_back(DEFAULT_REGS);
                    }
                }
                return scenes;
            }
        }
    }
    std::vector<std::array<uint16_t, NUM_REGS>> scenes(16, DEFAULT_REGS);
    save_preset_bin(path, scenes);
    return scenes;
}

bool save_preset_bin(const std::string& path, const std::vector<std::array<uint16_t, NUM_REGS>>& scenes) {
    std::vector<uint8_t> full;
    full.reserve(PRESET_BIN_SIZE);
    for (size_t i = 0; i < 16; ++i) {
        const auto& regs = (i < scenes.size()) ? scenes[i] : DEFAULT_REGS;
        auto blk = encode_scene_block(regs);
        full.insert(full.end(), blk.begin(), blk.end());
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(full.data()), static_cast<std::streamsize>(full.size()));
    return ofs.good();
}

std::optional<OfficialSceneFile> decode_official_scn(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return std::nullopt;
    std::string json_str(bytes.size(), '\0');
    for (size_t i = 0; i < bytes.size(); ++i) {
        json_str[i] = static_cast<char>(bytes[i] ^ SCN_XOR_KEY[i % SCN_XOR_KEY.size()]);
    }
    size_t first_non_ws = 0;
    while (first_non_ws < json_str.size() && std::isspace(static_cast<unsigned char>(json_str[first_non_ws]))) {
        ++first_non_ws;
    }
    if (first_non_ws >= json_str.size() || json_str[first_non_ws] != '{') {
        return std::nullopt;
    }

    auto data_hex = extract_json_string(json_str, "data");
    if (!data_hex || data_hex->size() < 8) return std::nullopt;

    std::vector<std::pair<uint16_t, uint16_t>> pairs;
    pairs.reserve(data_hex->size() / 8);
    for (size_t i = 0; i + 8 <= data_hex->size(); i += 8) {
        auto reg = parse_hex4(data_hex->data() + i);
        auto val = parse_hex4(data_hex->data() + i + 4);
        if (reg && val) {
            pairs.emplace_back(*reg, *val);
        }
    }

    bool has_rd_flag = (json_str.find("\"duonn_rd\"") != std::string::npos);
    for (const auto& kv : pairs) {
        if (kv.first >= EXT_REG_BASE) {
            has_rd_flag = true;
            break;
        }
    }
    FirmwareLayout layout = FirmwareLayout::Legacy;
    if (has_rd_flag) {
        layout = FirmwareLayout::DuonnRd103;
    } else {
        for (const auto& kv : pairs) {
            if (static_cast<size_t>(kv.first) >= NUM_REGS) {
                layout = FirmwareLayout::Ax24e2511;
                break;
            }
        }
    }

    OfficialSceneFile out;
    out.regs = DEFAULT_REGS;
    out.detected_layout = layout;
    size_t parsed_count = 0;
    for (const auto& kv : pairs) {
        if (kv.first >= EXT_REG_BASE) {
            out.ext_regs.push_back(kv);
        } else if (auto r = firmware_from_device(layout, kv.first)) {
            out.regs[*r] = kv.second;
            ++parsed_count;
        }
    }
    if (parsed_count < 100) return std::nullopt;

    out.name = extract_json_string(json_str, "name").value_or("Imported");
    out.text = extract_json_string_array(json_str, "text");
    return out;
}

std::vector<uint8_t> encode_official_scn(
    size_t scene_num,
    const std::string& scene_name,
    const std::array<std::string, 60>& channel_names,
    const std::array<uint16_t, NUM_REGS>& regs,
    FirmwareLayout layout
) {
    size_t n = firmware_layout_num_regs(layout);
    std::vector<uint16_t> dev(n, 0);
    if (layout == FirmwareLayout::Ax24e2511 || layout == FirmwareLayout::DuonnRd103) {
        for (size_t i = 0; i < 26; ++i) dev[0xB2F + i] = static_cast<uint16_t>(i + 1);
        for (size_t i = 0; i < 10; ++i) dev[0xB49 + i] = static_cast<uint16_t>(i + 1);
    }
    for (size_t r = 0; r < NUM_REGS; ++r) {
        size_t d = firmware_to_device(layout, static_cast<uint16_t>(r));
        if (d < n) dev[d] = regs[r];
    }

    static constexpr char HEX[] = "0123456789ABCDEF";
    std::string data_hex;
    data_hex.resize(n * 8);
    for (size_t r = 0; r < n; ++r) {
        uint16_t rv = static_cast<uint16_t>(r);
        uint16_t vv = dev[r];
        size_t o = r * 8;
        data_hex[o + 0] = HEX[(rv >> 12) & 0xF];
        data_hex[o + 1] = HEX[(rv >> 8) & 0xF];
        data_hex[o + 2] = HEX[(rv >> 4) & 0xF];
        data_hex[o + 3] = HEX[rv & 0xF];
        data_hex[o + 4] = HEX[(vv >> 12) & 0xF];
        data_hex[o + 5] = HEX[(vv >> 8) & 0xF];
        data_hex[o + 6] = HEX[(vv >> 4) & 0xF];
        data_hex[o + 7] = HEX[vv & 0xF];
    }

    std::string text_joined;
    text_joined.reserve(60 * 12);
    for (size_t i = 0; i < 60; ++i) {
        if (i > 0) text_joined.push_back(',');
        text_joined.push_back('"');
        text_joined += json_escape(channel_names[i]);
        text_joined.push_back('"');
    }

    std::ostringstream oss;
    oss << "{\"code\":\"0xE001\",\"type\":\"0x21\",\"magic\":28581,\"scenes\":[{\"num\":"
        << scene_num << ",\"name\":\"" << json_escape(scene_name)
        << "\",\"text\":[" << text_joined << "],\"data\":\"" << data_hex
        << "\",\"magic\":584}]"
        << (firmware_is_duonn_rd(layout) ? ",\"duonn_rd\":1" : "")
        << "}";

    std::string json = oss.str();
    std::vector<uint8_t> out(json.size());
    for (size_t i = 0; i < json.size(); ++i) {
        out[i] = static_cast<uint8_t>(static_cast<uint8_t>(json[i]) ^ SCN_XOR_KEY[i % SCN_XOR_KEY.size()]);
    }
    return out;
}

std::string ConnectionMode::label() const {
    char buf[128];
    switch (kind) {
        case ConnectionKind::Demo:
            return "MODO DEMO (Offline)";
        case ConnectionKind::Udp:
            std::snprintf(buf, sizeof(buf), "UDP %s:%u", ip.c_str(), static_cast<unsigned>(port));
            return buf;
        case ConnectionKind::Tcp:
            std::snprintf(buf, sizeof(buf), "TCP %s:%u", ip.c_str(), static_cast<unsigned>(port));
            return buf;
        case ConnectionKind::Serial:
            std::snprintf(buf, sizeof(buf), "SERIAL %s @ %u", port_name.c_str(), static_cast<unsigned>(baud));
            return buf;
    }
    return "MODO DEMO (Offline)";
}

HardwareLink::HardwareLink() {
    ensure_winsock_initialized();
}

HardwareLink::~HardwareLink() {
    disconnect();
}

void HardwareLink::disconnect() {
    if (session_) {
        session_->stop.store(true);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    session_.reset();
    mode = ConnectionMode::Demo();
}

void HardwareLink::connect(const ConnectionMode& new_mode) {
    disconnect();
    mode = new_mode;
    if (mode.is_demo()) {
        return;
    }

    ensure_winsock_initialized();
    auto sess = std::make_shared<SharedSession>();
    session_ = sess;

    if (mode.kind == ConnectionKind::Udp) {
        std::string ip_clean = trim_str(mode.ip);
        uint16_t port = mode.port;
        worker_ = std::thread([sess, ip_clean, port]() {
            SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (s == INVALID_SOCKET) {
                NetEvent ev;
                ev.kind = NetEventKind::Error;
                ev.text = "Erro ao criar socket UDP";
                sess->push_event(std::move(ev));
                return;
            }
            disable_udp_connreset(s);
            enable_socket_broadcast(s);

            sockaddr_in local_addr{};
            local_addr.sin_family = AF_INET;
            local_addr.sin_addr.s_addr = htonl(INADDR_ANY);
            local_addr.sin_port = htons(0);
            if (::bind(s, reinterpret_cast<const sockaddr*>(&local_addr), sizeof(local_addr)) == SOCKET_ERROR) {
                local_addr.sin_port = htons(UDP_LOCAL_PORT);
                if (::bind(s, reinterpret_cast<const sockaddr*>(&local_addr), sizeof(local_addr)) == SOCKET_ERROR) {
                    ::closesocket(s);
                    NetEvent ev;
                    ev.kind = NetEventKind::Error;
                    ev.text = "Erro ao vincular porta UDP";
                    sess->push_event(std::move(ev));
                    return;
                }
            }

            sockaddr_in target_addr{};
            target_addr.sin_family = AF_INET;
            target_addr.sin_port = htons(port);
            if (inet_pton(AF_INET, ip_clean.c_str(), &target_addr.sin_addr) != 1) {
                inet_pton(AF_INET, "172.14.10.1", &target_addr.sin_addr);
            }

            uint8_t zero = 0x00;
            auto discover_pkt = build_frame(0x00, &zero, 1);
            uint16_t reg0 = 0;
            auto keepalive = build_param_read_frame(&reg0, 1);
            auto vu_poll = build_param_read_frame(VU_METER_REGS.data(), VU_METER_REGS.size());
            uint8_t rta_args[2] = {0x00, 0x1F};
            auto rta_poll = build_frame(0x46, rta_args, 2);

            auto send_udp = [&](const std::vector<uint8_t>& pkt) {
                ::sendto(
                    s,
                    reinterpret_cast<const char*>(pkt.data()),
                    static_cast<int>(pkt.size()),
                    0,
                    reinterpret_cast<const sockaddr*>(&target_addr),
                    sizeof(target_addr)
                );
            };

            send_udp(discover_pkt);
            send_udp(keepalive);
            send_udp(vu_poll);

            {
                NetEvent ev;
                ev.kind = NetEventKind::Connected;
                ev.text = "UDP " + ip_clean + ":" + std::to_string(port) + " (Keep-Alive Ativo)";
                sess->push_event(std::move(ev));
            }

            uint8_t buf[2048];
            uint32_t ticks = 0;
            while (!sess->stop.load()) {
                size_t sent_this_tick = 0;
                while (sent_this_tick < 4) {
                    std::vector<uint8_t> pkt;
                    {
                        std::lock_guard<std::mutex> lk(sess->out_mtx);
                        if (sess->out_q.empty()) break;
                        pkt = std::move(sess->out_q.front());
                        sess->out_q.pop_front();
                    }
                    if (pkt.empty()) {
                        ::closesocket(s);
                        return;
                    }
                    send_udp(pkt);
                    ++sent_this_tick;
                }

                set_socket_recv_timeout_ms(s, sent_this_tick > 0 ? 6 : 15);
                bool got_any = false;
                for (int i = 0; i < 32 && !sess->stop.load(); ++i) {
                    sockaddr_in src_addr{};
                    int src_len = sizeof(src_addr);
                    int n = ::recvfrom(
                        s,
                        reinterpret_cast<char*>(buf),
                        sizeof(buf),
                        0,
                        reinterpret_cast<sockaddr*>(&src_addr),
                        &src_len
                    );
                    if (n > 0) {
                        char ip_buf[INET_ADDRSTRLEN] = {};
                        inet_ntop(AF_INET, &src_addr.sin_addr, ip_buf, sizeof(ip_buf));
                        std::string src_ip(ip_buf);
                        handle_incoming_bytes(buf, static_cast<size_t>(n), &src_ip, [&](NetEvent ev) {
                            sess->push_event(std::move(ev));
                        });
                        got_any = true;
                        set_socket_recv_timeout_ms(s, 1);
                    } else {
                        int err = WSAGetLastError();
                        if (err == WSAECONNRESET || err == WSAEINTR) continue;
                        break;
                    }
                }

                ++ticks;
                if (sent_this_tick == 0 && (ticks % 6 == 0)) {
                    send_udp(vu_poll);
                }
                if (sent_this_tick == 0 && !got_any && (ticks % 12 == 0)) {
                    send_udp(rta_poll);
                }
                if (ticks % 160 == 0) {
                    send_udp(keepalive);
                }
            }
            ::closesocket(s);
        });
    } else if (mode.kind == ConnectionKind::Tcp) {
        std::string ip_clean = trim_str(mode.ip);
        uint16_t port = mode.port;
        worker_ = std::thread([sess, ip_clean, port]() {
            sockaddr_in target_addr{};
            target_addr.sin_family = AF_INET;
            target_addr.sin_port = htons(port);
            if (inet_pton(AF_INET, ip_clean.c_str(), &target_addr.sin_addr) != 1) {
                inet_pton(AF_INET, "172.14.10.1", &target_addr.sin_addr);
            }
            std::string target_str = ip_clean + ":" + std::to_string(port);
            auto keepalive = build_kv_frame("DEVNAME=\nFW_VER=\n", false);
            auto vu_poll = build_param_read_frame(VU_METER_REGS.data(), VU_METER_REGS.size());

            while (!sess->stop.load()) {
                SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (s == INVALID_SOCKET) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    continue;
                }

                if (connect_tcp_with_timeout(s, target_addr, 2000)) {
                    BOOL nodelay = TRUE;
                    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
                    set_socket_recv_timeout_ms(s, 20);
                    send_all_tcp(s, keepalive.data(), keepalive.size());
                    send_all_tcp(s, vu_poll.data(), vu_poll.size());

                    {
                        NetEvent ev;
                        ev.kind = NetEventKind::Connected;
                        ev.text = "TCP " + target_str + " (Auto-Reconnect Ativo)";
                        sess->push_event(std::move(ev));
                    }

                    uint8_t buf[2048];
                    std::vector<uint8_t> acc;
                    acc.reserve(4096);
                    uint32_t ticks = 0;
                    bool link_dead = false;

                    while (!link_dead && !sess->stop.load()) {
                        bool sent_any = false;
                        for (;;) {
                            std::vector<uint8_t> pkt;
                            {
                                std::lock_guard<std::mutex> lk(sess->out_mtx);
                                if (sess->out_q.empty()) break;
                                pkt = std::move(sess->out_q.front());
                                sess->out_q.pop_front();
                            }
                            if (pkt.empty()) {
                                ::closesocket(s);
                                return;
                            }
                            if (!send_all_tcp(s, pkt.data(), pkt.size())) {
                                link_dead = true;
                                break;
                            }
                            sent_any = true;
                        }
                        if (link_dead) break;

                        int n = ::recv(s, reinterpret_cast<char*>(buf), sizeof(buf), 0);
                        if (n == 0) {
                            link_dead = true;
                        } else if (n > 0) {
                            acc.insert(acc.end(), buf, buf + n);
                            while (!acc.empty()) {
                                auto it = std::find(acc.begin(), acc.end(), static_cast<uint8_t>(0x80));
                                if (it == acc.end()) {
                                    acc.clear();
                                    break;
                                }
                                if (it != acc.begin()) {
                                    acc.erase(acc.begin(), it);
                                }
                                if (acc.size() < 5) break;
                                size_t crc_off = (acc[1] == 0xFF && acc[2] == 0xFF) ? 0x106 : static_cast<size_t>(acc[1]);
                                size_t total = crc_off + 2;
                                if (crc_off < 3 || total > 512) {
                                    acc.erase(acc.begin());
                                    continue;
                                }
                                if (acc.size() < total) break;
                                if (parse_frame(acc.data(), total).has_value()) {
                                    handle_incoming_bytes(acc.data(), total, &ip_clean, [&](NetEvent ev) {
                                        sess->push_event(std::move(ev));
                                    });
                                    acc.erase(acc.begin(), acc.begin() + static_cast<ptrdiff_t>(total));
                                } else {
                                    acc.erase(acc.begin());
                                }
                            }
                        } else {
                            int err = WSAGetLastError();
                            if (err != WSAETIMEDOUT && err != WSAEWOULDBLOCK && err != WSAEINTR) {
                                link_dead = true;
                            }
                        }

                        ++ticks;
                        if (!sent_any && (ticks % 6 == 0)) {
                            if (!send_all_tcp(s, vu_poll.data(), vu_poll.size())) {
                                link_dead = true;
                            }
                        }
                        if (ticks % 125 == 0) {
                            if (!send_all_tcp(s, keepalive.data(), keepalive.size())) {
                                link_dead = true;
                            }
                        }
                    }

                    ::closesocket(s);
                    if (sess->stop.load()) return;

                    NetEvent ev;
                    ev.kind = NetEventKind::Error;
                    ev.text = "Queda Wi-Fi/TCP em " + target_str + ". Reconectando automaticamente...";
                    sess->push_event(std::move(ev));
                    for (int w = 0; w < 8 && !sess->stop.load(); ++w) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                } else {
                    ::closesocket(s);
                    if (sess->stop.load()) return;
                    NetEvent ev;
                    ev.kind = NetEventKind::Error;
                    ev.text = "Sem resposta TCP " + target_str + ". Tentando novamente...";
                    sess->push_event(std::move(ev));
                    for (int w = 0; w < 15 && !sess->stop.load(); ++w) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                }
            }
        });
    } else if (mode.kind == ConnectionKind::Serial) {
        std::string port_name = trim_str(mode.port_name);
        uint32_t baud = mode.baud;
        worker_ = std::thread([sess, port_name, baud]() {
            std::string dev_path = "\\\\.\\" + port_name;
            HANDLE hSerial = CreateFileA(
                dev_path.c_str(),
                GENERIC_READ | GENERIC_WRITE,
                0,
                nullptr,
                OPEN_EXISTING,
                0,
                nullptr
            );
            if (hSerial == INVALID_HANDLE_VALUE) {
                NetEvent ev;
                ev.kind = NetEventKind::Error;
                ev.text = "Erro ao abrir porta Serial " + port_name;
                sess->push_event(std::move(ev));
                return;
            }

            DCB dcb{};
            dcb.DCBlength = sizeof(dcb);
            if (GetCommState(hSerial, &dcb)) {
                dcb.BaudRate = baud;
                dcb.ByteSize = 8;
                dcb.StopBits = ONESTOPBIT;
                dcb.Parity = NOPARITY;
                dcb.fBinary = TRUE;
                SetCommState(hSerial, &dcb);
            }

            COMMTIMEOUTS timeouts{};
            timeouts.ReadIntervalTimeout = 10;
            timeouts.ReadTotalTimeoutConstant = 20;
            timeouts.ReadTotalTimeoutMultiplier = 0;
            timeouts.WriteTotalTimeoutConstant = 50;
            timeouts.WriteTotalTimeoutMultiplier = 0;
            SetCommTimeouts(hSerial, &timeouts);

            {
                NetEvent ev;
                ev.kind = NetEventKind::Connected;
                ev.text = "Serial " + port_name + " @ " + std::to_string(baud);
                sess->push_event(std::move(ev));
            }

            auto vu_poll = build_param_read_frame(VU_METER_REGS.data(), VU_METER_REGS.size());
            const uint8_t rta_args[2] = {0x00, 0x1F};
            auto rta_poll = build_frame(0x46, rta_args, 2);
            {
                DWORD wr0 = 0;
                WriteFile(hSerial, vu_poll.data(), static_cast<DWORD>(vu_poll.size()), &wr0, nullptr);
            }

            uint8_t buf[512];
            std::vector<uint8_t> acc;
            acc.reserve(2048);
            uint32_t ticks = 0;
            while (!sess->stop.load()) {
                size_t sent_this_tick = 0;
                while (sent_this_tick < 4) {
                    std::vector<uint8_t> pkt;
                    {
                        std::lock_guard<std::mutex> lk(sess->out_mtx);
                        if (sess->out_q.empty()) break;
                        pkt = std::move(sess->out_q.front());
                        sess->out_q.pop_front();
                    }
                    if (pkt.empty()) {
                        CloseHandle(hSerial);
                        return;
                    }
                    DWORD written = 0;
                    WriteFile(hSerial, pkt.data(), static_cast<DWORD>(pkt.size()), &written, nullptr);
                    ++sent_this_tick;
                }

                DWORD n_read = 0;
                if (ReadFile(hSerial, buf, sizeof(buf), &n_read, nullptr) && n_read > 0) {
                    acc.insert(acc.end(), buf, buf + n_read);
                    while (!acc.empty()) {
                        auto it = std::find(acc.begin(), acc.end(), static_cast<uint8_t>(0x80));
                        if (it == acc.end()) {
                            acc.clear();
                            break;
                        }
                        if (it != acc.begin()) acc.erase(acc.begin(), it);
                        if (acc.size() < 5) break;
                        size_t crc_off = (acc[1] == 0xFF && acc[2] == 0xFF) ? 0x106 : static_cast<size_t>(acc[1]);
                        size_t total = crc_off + 2;
                        if (crc_off < 3 || total > 512) {
                            acc.erase(acc.begin());
                            continue;
                        }
                        if (acc.size() < total) break;
                        if (parse_frame(acc.data(), total).has_value()) {
                            handle_incoming_bytes(acc.data(), total, nullptr, [&](NetEvent ev) {
                                sess->push_event(std::move(ev));
                            });
                            acc.erase(acc.begin(), acc.begin() + static_cast<ptrdiff_t>(total));
                        } else {
                            acc.erase(acc.begin());
                        }
                    }
                }

                ++ticks;
                if (sent_this_tick == 0 && (ticks % 6 == 0)) {
                    DWORD wr = 0;
                    WriteFile(hSerial, vu_poll.data(), static_cast<DWORD>(vu_poll.size()), &wr, nullptr);
                }
                if (sent_this_tick == 0 && (ticks % 15 == 0)) {
                    DWORD wr = 0;
                    WriteFile(hSerial, rta_poll.data(), static_cast<DWORD>(rta_poll.size()), &wr, nullptr);
                }
            }
            CloseHandle(hSerial);
        });
    }
}

void HardwareLink::send_frame(std::vector<uint8_t> frame) {
    if (session_ && !frame.empty()) {
        std::lock_guard<std::mutex> lk(session_->out_mtx);
        session_->out_q.push_back(std::move(frame));
    }
}

void HardwareLink::send_param(uint16_t reg, uint16_t val) {
    if (!mode.is_demo()) {
        uint16_t dev_reg = firmware_to_device(firmware_layout, reg);
        std::pair<uint16_t, uint16_t> p{dev_reg, val};
        send_frame(build_param_write_frame(&p, 1));
    }
}

void HardwareLink::send_raw_device_reg(uint16_t dev_reg, uint16_t val) {
    if (!mode.is_demo()) {
        std::pair<uint16_t, uint16_t> p{dev_reg, val};
        send_frame(build_param_write_frame(&p, 1));
    }
}

void HardwareLink::read_raw_device_regs(const std::vector<uint16_t>& regs) {
    if (!mode.is_demo() && !regs.empty()) {
        send_frame(build_param_read_frame(regs));
    }
}

void HardwareLink::send_kv(const std::string& kv_text, bool is_set) {
    if (!mode.is_demo()) {
        send_frame(build_kv_frame(kv_text, is_set));
    }
}

void HardwareLink::sync_all_registers(const std::array<uint16_t, NUM_REGS>& regs) {
    if (mode.is_demo()) return;
    std::vector<std::pair<uint16_t, uint16_t>> batch;
    batch.reserve(24);
    for (size_t idx = 0; idx < NUM_REGS; ++idx) {
        uint16_t dev_reg = firmware_to_device(firmware_layout, static_cast<uint16_t>(idx));
        batch.emplace_back(dev_reg, regs[idx]);
        if (batch.size() == 24) {
            send_frame(build_param_write_frame(batch));
            batch.clear();
        }
    }
    if (!batch.empty()) {
        send_frame(build_param_write_frame(batch));
    }
}

void HardwareLink::read_all_registers() {
    if (mode.is_demo()) return;
    std::vector<uint16_t> batch;
    batch.reserve(32);
    for (size_t idx = 0; idx < NUM_REGS; ++idx) {
        batch.push_back(firmware_to_device(firmware_layout, static_cast<uint16_t>(idx)));
        if (batch.size() == 32) {
            send_frame(build_param_read_frame(batch));
            batch.clear();
        }
    }
    if (!batch.empty()) {
        send_frame(build_param_read_frame(batch));
    }
    for (uint8_t ch = 0; ch < 60; ++ch) {
        send_frame(build_frame(0x2E, &ch, 1));
    }
    for (uint8_t slot = 1; slot <= 16; ++slot) {
        send_frame(build_frame(0x04, &slot, 1));
    }
    // Universal KV handshake (safe on ALL firmware versions: Legacy v1.0.25, AX24E 25.11, and DUONN-RD 1.0.3)
    send_frame(build_kv_frame("DEVNAME=\nFW_VER=\nSCENEKEYLOCK=\n", false));
    if (firmware_is_duonn_rd(firmware_layout)) {
        read_duonn_rd_status();
    }
}

void HardwareLink::read_duonn_rd_status() {
    if (mode.is_demo() || !firmware_is_duonn_rd(firmware_layout)) return;
    std::vector<uint16_t> rd_regs = {REG_RD_LOCK_STATUS, REG_RD_LIMITER_GLOBAL, REG_RD_SOLO_MODE};
    send_frame(build_param_read_frame(rd_regs));
    send_frame(build_kv_frame("WIFI_EN=\nLOCK=\n", false));
}

std::vector<NetEvent> HardwareLink::poll_events() {
    std::vector<NetEvent> events;
    if (session_) {
        std::lock_guard<std::mutex> lk(session_->in_mtx);
        while (!session_->in_q.empty()) {
            events.push_back(std::move(session_->in_q.front()));
            session_->in_q.pop_front();
        }
    }
    return events;
}

namespace {

std::optional<in_addr> route_local_ipv4_for(const char* dst_ip, uint16_t dst_port) {
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return std::nullopt;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(dst_port);
    inet_pton(AF_INET, dst_ip, &dst.sin_addr);
    std::optional<in_addr> result;
    if (::connect(s, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst)) == 0) {
        sockaddr_in loc{};
        int len = sizeof(loc);
        if (::getsockname(s, reinterpret_cast<sockaddr*>(&loc), &len) == 0) {
            uint32_t host_ip = ntohl(loc.sin_addr.s_addr);
            if (host_ip != 0 && (host_ip >> 24) != 127) {
                result = loc.sin_addr;
            }
        }
    }
    ::closesocket(s);
    return result;
}

} // namespace

std::optional<std::string> detect_local_ipv4() {
    ensure_winsock_initialized();
    const std::pair<const char*, uint16_t> probes[] = {
        {"172.14.10.1", 8086},
        {"192.168.4.1", 8086},
        {"8.8.8.8", 80},
    };
    for (const auto& p : probes) {
        if (auto addr = route_local_ipv4_for(p.first, p.second)) {
            char buf[INET_ADDRSTRLEN] = {};
            if (inet_ntop(AF_INET, &(*addr), buf, sizeof(buf))) {
                return std::string(buf);
            }
        }
    }
    return std::nullopt;
}

std::vector<DiscoveredDevice> probe_udp_devices() {
    ensure_winsock_initialized();
    std::vector<DiscoveredDevice> found;

    uint8_t zero = 0x00;
    auto probe_official = build_frame(0x00, &zero, 1);
    auto probe_kv = build_kv_frame("DEVNAME=\nFW_VER=\nFW_BUILD=\n", false);

    std::vector<in_addr> local_ips;
    const std::pair<const char*, uint16_t> route_probes[] = {
        {"172.14.10.1", 8086},
        {"192.168.4.1", 8086},
        {"192.168.1.1", 8086},
        {"192.168.0.1", 8086},
        {"10.0.0.1", 8086},
        {"8.8.8.8", 80},
    };
    for (const auto& rp : route_probes) {
        if (auto ip = route_local_ipv4_for(rp.first, rp.second)) {
            bool exists = false;
            for (const auto& ex : local_ips) {
                if (ex.s_addr == ip->s_addr) { exists = true; break; }
            }
            if (!exists) local_ips.push_back(*ip);
        }
    }

    // Also enumerate hostname IPv4 addresses for extra Wi-Fi/Ethernet NICs
    char host_name[256] = {};
    if (gethostname(host_name, sizeof(host_name)) == 0) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(host_name, nullptr, &hints, &res) == 0 && res) {
            for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
                auto* sin = reinterpret_cast<sockaddr_in*>(p->ai_addr);
                uint32_t hip = ntohl(sin->sin_addr.s_addr);
                if (hip != 0 && (hip >> 24) != 127) {
                    bool exists = false;
                    for (const auto& ex : local_ips) {
                        if (ex.s_addr == sin->sin_addr.s_addr) { exists = true; break; }
                    }
                    if (!exists) local_ips.push_back(sin->sin_addr);
                }
            }
            freeaddrinfo(res);
        }
    }

    auto add_unique_target = [](std::vector<std::string>& list, const std::string& t) {
        if (std::find(list.begin(), list.end(), t) == list.end()) {
            list.push_back(t);
        }
    };

    std::vector<std::string> targets;
    targets.push_back("255.255.255.255");
    for (const auto& ip : local_ips) {
        uint32_t h = ntohl(ip.s_addr);
        char bcast[32];
        std::snprintf(
            bcast, sizeof(bcast), "%u.%u.%u.255",
            (h >> 24) & 0xFFu, (h >> 16) & 0xFFu, (h >> 8) & 0xFFu
        );
        add_unique_target(targets, bcast);
    }
    for (const auto& f : DUONN_FACTORY_IPS) {
        add_unique_target(targets, f.ip);
    }
    add_unique_target(targets, "127.0.0.1");

    std::vector<SOCKET> sockets;
    auto open_probe_sock = [&](in_addr bind_ip) {
        SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) return;
        disable_udp_connreset(s);
        enable_socket_broadcast(s);
        set_socket_recv_timeout_ms(s, 35);
        sockaddr_in loc{};
        loc.sin_family = AF_INET;
        loc.sin_addr = bind_ip;
        loc.sin_port = htons(0);
        if (::bind(s, reinterpret_cast<const sockaddr*>(&loc), sizeof(loc)) == 0) {
            sockets.push_back(s);
        } else {
            ::closesocket(s);
        }
    };

    in_addr any_ip{};
    any_ip.s_addr = htonl(INADDR_ANY);
    open_probe_sock(any_ip);
    for (const auto& lip : local_ips) {
        open_probe_sock(lip);
    }
    if (sockets.empty()) return found;

    auto send_burst = [&]() {
        for (size_t idx = 0; idx < sockets.size(); ++idx) {
            SOCKET s = sockets[idx];
            for (const auto& t : targets) {
                if (idx > 0 && t == "127.0.0.1") continue;
                sockaddr_in dst{};
                dst.sin_family = AF_INET;
                dst.sin_port = htons(UDP_REMOTE_PORT);
                if (inet_pton(AF_INET, t.c_str(), &dst.sin_addr) == 1) {
                    ::sendto(
                        s,
                        reinterpret_cast<const char*>(probe_official.data()),
                        static_cast<int>(probe_official.size()),
                        0,
                        reinterpret_cast<const sockaddr*>(&dst),
                        sizeof(dst)
                    );
                    ::sendto(
                        s,
                        reinterpret_cast<const char*>(probe_kv.data()),
                        static_cast<int>(probe_kv.size()),
                        0,
                        reinterpret_cast<const sockaddr*>(&dst),
                        sizeof(dst)
                    );
                }
            }
        }
    };

    send_burst();
    auto start = std::chrono::steady_clock::now();
    auto deadline = start + std::chrono::milliseconds(900);
    bool second_burst_sent = false;
    uint8_t buf[512];

    while (std::chrono::steady_clock::now() < deadline) {
        if (!second_burst_sent &&
            std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(320)) {
            send_burst();
            second_burst_sent = true;
        }
        for (SOCKET s : sockets) {
            for (;;) {
                sockaddr_in src_addr{};
                int src_len = sizeof(src_addr);
                int n = ::recvfrom(
                    s,
                    reinterpret_cast<char*>(buf),
                    sizeof(buf),
                    0,
                    reinterpret_cast<sockaddr*>(&src_addr),
                    &src_len
                );
                if (n > 0) {
                    if (auto pf = parse_frame(buf, static_cast<size_t>(n))) {
                        if (auto disc = parse_discovery_reply(pf->cmd, pf->payload, pf->payload_len)) {
                            char ip_buf[INET_ADDRSTRLEN] = {};
                            inet_ntop(AF_INET, &src_addr.sin_addr, ip_buf, sizeof(ip_buf));
                            std::string ip_str(ip_buf);
                            bool dup = false;
                            for (const auto& d : found) {
                                if (d.ip == ip_str) { dup = true; break; }
                            }
                            if (!dup) {
                                found.push_back(DiscoveredDevice{disc->first, ip_str, disc->second});
                            }
                        }
                    }
                } else {
                    int err = WSAGetLastError();
                    if (err == WSAECONNRESET || err == WSAEINTR) continue;
                    break;
                }
            }
        }
    }

    for (SOCKET s : sockets) {
        ::closesocket(s);
    }
    return found;
}

std::vector<std::string> list_serial_ports() {
    std::vector<std::string> ports;
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD idx = 0;
        for (;;) {
            char val_name[256] = {};
            DWORD val_name_len = sizeof(val_name);
            BYTE data[256] = {};
            DWORD data_len = sizeof(data) - 1;
            DWORD type = 0;
            LONG rc = RegEnumValueA(hKey, idx++, val_name, &val_name_len, nullptr, &type, data, &data_len);
            if (rc != ERROR_SUCCESS) break;
            if (type == REG_SZ) {
                std::string p(reinterpret_cast<char*>(data));
                if (!p.empty()) ports.push_back(p);
            }
        }
        RegCloseKey(hKey);
    }
    std::sort(ports.begin(), ports.end());
    if (ports.empty()) {
        for (int i = 1; i <= 8; ++i) {
            ports.push_back("COM" + std::to_string(i));
        }
    }
    return ports;
}

} // namespace axios24
