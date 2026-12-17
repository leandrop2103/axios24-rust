use crate::default_scene::{DEFAULT_REGS, NUM_REGS};
use std::fs;
use std::io::{Read, Write};
use std::net::{SocketAddr, TcpStream, UdpSocket};
use std::path::Path;
use std::sync::mpsc::{self, Receiver, Sender};
use std::thread;
use std::time::{Duration, Instant};

pub const SCENE_BLOCK_SIZE: usize = 0x3000;
pub const PRESET_BIN_SIZE: usize = SCENE_BLOCK_SIZE * 16; // 0x30000 = 196,608 bytes
pub const UDP_LOCAL_PORT: u16 = 1080;
pub const UDP_REMOTE_PORT: u16 = 8086;
pub const TCP_REMOTE_PORT: u16 = 8087;
pub const SERIAL_BAUD: u32 = 115200;

/// Real hardware per-channel VU meter registers (from AX24E.25.11.01.001.exe @ 0x461200):
/// - 0x02..=0x0E: Inputs 0..25 (CH1..24 + DIGI L/R), 2 signed i8 dB bytes/reg (low=even, high=odd)
/// - 0x29..=0x2A: FX 1..2, low signed i8 dB byte
/// - 0x2B..=0x2F: Outputs 0..9 (AUX1..8 + MAIN L/R), 2 signed i8 dB bytes/reg (low=even, high=odd)
pub const VU_METER_REGS: [u16; 20] = [
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
    0x29, 0x2A,
    0x2B, 0x2C, 0x2D, 0x2E, 0x2F,
];

/// Known default factory IPs used across Duonn Axios 24 / 16 / 32 firmware revisions
pub const DUONN_FACTORY_IPS: [(&str, &str); 4] = [
    ("172.14.10.1", "Axios 24 (Padrão Novo)"),
    ("192.168.4.1", "Axios 24 (AP Legado)"),
    ("172.14.11.1", "Axios 16"),
    ("172.14.30.1", "Axios 32"),
];

/// Register count used by the newer `AX24E.25.11.01.001` software/firmware (0xDBE = 3518)
pub const AX24E_NUM_REGS: usize = 0xDBE;

/// Mixer firmware register layout.
///
/// The wire protocol (framing, CRC, opcodes, ports, KV discovery) is identical between
/// `axios24new.exe v1.0.25.0328` and `AX24E.25.11.01.001`, but the newer firmware inserted
/// 36 registers at 0xB2F (input/output channel mapping) and 69 registers after old 0xC00
/// (GEQ / new FX parameters). The app model keeps the legacy 3413-register layout internally
/// and translates indices only at the hardware / `.scn` boundary.
#[derive(Debug, Clone, Copy, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub enum FirmwareLayout {
    /// axios24new.exe v1.0.25.0328 (3413 registers)
    Legacy,
    /// AX24E.25.11.01.001 build 1018 (3518 registers)
    Ax24e2511,
}

impl FirmwareLayout {
    pub fn label(self) -> &'static str {
        match self {
            FirmwareLayout::Legacy => "Legado v1.0.25.0328 (3413 regs)",
            FirmwareLayout::Ax24e2511 => "AX24E 25.11.01.001 (3518 regs)",
        }
    }

    pub fn num_regs(self) -> usize {
        match self {
            FirmwareLayout::Legacy => NUM_REGS,
            FirmwareLayout::Ax24e2511 => AX24E_NUM_REGS,
        }
    }

    /// Converts an internal (legacy) register index into this firmware's register index
    pub fn to_device(self, reg: u16) -> u16 {
        match self {
            FirmwareLayout::Legacy => reg,
            FirmwareLayout::Ax24e2511 => {
                if reg < 0xB2F {
                    reg
                } else if reg <= 0xC00 {
                    reg + 0x24
                } else {
                    reg + 0x69
                }
            }
        }
    }

    /// Converts a device register index back into the internal (legacy) index.
    /// Returns `None` for registers that only exist on the newer firmware.
    pub fn from_device(self, reg: u16) -> Option<u16> {
        let r = match self {
            FirmwareLayout::Legacy => reg,
            FirmwareLayout::Ax24e2511 => {
                if reg < 0xB2F {
                    reg
                } else if reg < 0xB53 {
                    return None;
                } else if reg <= 0xC24 {
                    reg - 0x24
                } else if reg < 0xC6A {
                    return None;
                } else {
                    reg - 0x69
                }
            }
        };
        if (r as usize) < NUM_REGS {
            Some(r)
        } else {
            None
        }
    }

    /// Best-effort detection from the KV discovery reply (`DEVNAME=` / `FW_VER=`)
    pub fn detect(dev_name: &str, fw_version: &str) -> Option<FirmwareLayout> {
        let s = format!("{} {}", dev_name, fw_version).to_ascii_uppercase();
        if (s.contains("AX24E") || s.contains("AXIOS24E")) && s.contains("25.11.01.001") {
            Some(FirmwareLayout::Ax24e2511)
        } else if s.contains("1.0.25.0328") {
            Some(FirmwareLayout::Legacy)
        } else {
            None
        }
    }
}

/// Exact CRC-16 (Modbus polynomial 0xA001, init 0xFFFF) from fcn.0045a3b0
pub fn crc16_axios(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &byte in data {
        crc ^= byte as u16;
        for _ in 0..8 {
            if (crc & 1) != 0 {
                crc = (crc >> 1) ^ 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }
    crc
}

/// Builds a framed Axios 24 command packet (fcn.0045a7d0):
/// [0x80, payload.len() + 3, cmd, ...payload..., crc_hi, crc_lo]
pub fn build_frame(cmd: u8, payload: &[u8]) -> Vec<u8> {
    let len_field = (payload.len() + 3) as u8;
    let mut frame = Vec::with_capacity(payload.len() + 5);
    frame.push(0x80);
    frame.push(len_field);
    frame.push(cmd);
    frame.extend_from_slice(payload);
    let crc = crc16_axios(&frame);
    // Big-endian CRC at end of frame (uVar3 << 8 | uVar3 >> 8 in fcn.0045a7d0)
    frame.push((crc >> 8) as u8);
    frame.push((crc & 0xFF) as u8);
    frame
}

/// Verifies a framed Axios 24 packet (fcn.0045a480) and returns (cmd, payload)
pub fn parse_frame(frame: &[u8]) -> Option<(u8, &[u8])> {
    if frame.len() < 5 || frame[0] != 0x80 {
        return None;
    }
    let crc_offset = if frame[1] == 0xFF && frame[2] == 0xFF {
        0x106
    } else {
        frame[1] as usize
    };
    if frame.len() < crc_offset + 2 || crc_offset < 3 {
        return None;
    }
    let expected = crc16_axios(&frame[..crc_offset]);
    let actual = ((frame[crc_offset] as u16) << 8) | (frame[crc_offset + 1] as u16);
    if expected == actual {
        Some((frame[2], &frame[3..crc_offset]))
    } else {
        None
    }
}

/// Builds the parameter write frame (opcode 0x03) for a list of (reg_idx, reg_val) pairs (fcn.0045ab20)
pub fn build_param_write_frame(pairs: &[(u16, u16)]) -> Vec<u8> {
    let mut payload = Vec::with_capacity(pairs.len() * 4);
    for &(reg, val) in pairs.iter().take(0x3C) {
        payload.extend_from_slice(&reg.to_be_bytes());
        payload.extend_from_slice(&val.to_be_bytes());
    }
    build_frame(0x03, &payload)
}

/// Builds the parameter read request frame (opcode 0x06) for a list of reg_idx (fcn.0045a8e0)
pub fn build_param_read_frame(regs: &[u16]) -> Vec<u8> {
    let mut payload = Vec::with_capacity(regs.len() * 2);
    for &reg in regs.iter().take(0x3C) {
        payload.extend_from_slice(&reg.to_be_bytes());
    }
    build_frame(0x06, &payload)
}

/// Builds the Demo Start / Demo Stop hardware command packet (fcn.004453f0)
pub fn build_demo_cmd_frame(start: bool) -> Vec<u8> {
    let payload = [0x13, if start { 0x01 } else { 0x00 }, 0x00, 0x00];
    build_frame(0x26, &payload)
}

/// Builds a scene recall (opcode 0x01) or scene save (opcode 0x11) packet (fcn.0045af80 / fcn.0045b0d0)
pub fn build_scene_op_frame(scene_1based: u8, save: bool) -> Vec<u8> {
    let cmd = if save { 0x11 } else { 0x01 };
    build_frame(cmd, &[scene_1based])
}

/// Builds a text KV query (opcode 0x39) or set (opcode 0x3A) packet (fcn.0045d370 / fcn.0045d430)
pub fn build_kv_frame(kv_text: &str, is_set: bool) -> Vec<u8> {
    let cmd = if is_set { 0x3A } else { 0x39 };
    build_frame(cmd, kv_text.as_bytes())
}

/// Builds a Digital Media / Bluetooth source switch frame (opcode 0x72, from AX24E.25.11.01.001)
/// 0 = USB Music/Player, 1 = Bluetooth, 2 = Optical, 3 = Coaxial, 4 = USB Audio
pub fn build_media_source_frame(source_id: u8) -> Vec<u8> {
    let payload: [u8; 3] = match source_id {
        0 => [0x00, 0x00, 0xA8], // USB Music / Player
        1 => [0x00, 0x00, 0xC7], // Bluetooth
        2 => [0x01, 0x00, 0xC3], // Optical
        3 => [0x02, 0x00, 0xC3], // Coaxial
        _ => [0x00, 0x00, 0xB5], // USB Audio
    };
    build_frame(0x72, &payload)
}

/// Encodes a single 0x3000-byte scene block with registers and CRC-16 at 0x2FFE (fcn.0045ed90)
pub fn encode_scene_block(regs: &[u16; NUM_REGS]) -> Vec<u8> {
    let mut block = vec![0u8; SCENE_BLOCK_SIZE];
    for (i, &val) in regs.iter().enumerate() {
        let bytes = val.to_le_bytes();
        block[i * 2] = bytes[0];
        block[i * 2 + 1] = bytes[1];
    }
    block[0x2FD8] = 0;
    let crc = crc16_axios(&block[..0x2FFE]);
    let crc_bytes = crc.to_le_bytes();
    block[0x2FFE] = crc_bytes[0];
    block[0x2FFF] = crc_bytes[1];
    block
}

/// Decodes a 0x3000-byte scene block into registers, verifying CRC-16
pub fn decode_scene_block(block: &[u8]) -> Option<[u16; NUM_REGS]> {
    if block.len() != SCENE_BLOCK_SIZE {
        return None;
    }
    let expected = u16::from_le_bytes([block[0x2FFE], block[0x2FFF]]);
    if crc16_axios(&block[..0x2FFE]) != expected { return None; }
    let mut regs = [0u16; NUM_REGS];
    for i in 0..NUM_REGS {
        regs[i] = u16::from_le_bytes([block[i * 2], block[i * 2 + 1]]);
    }
    Some(regs)
}

/// Loads or initializes `preset.bin` (16 scenes * 0x3000 bytes = 0x30000 bytes) exactly like fcn.0045ed90
pub fn load_or_create_preset_bin(path: &Path) -> std::io::Result<Vec<[u16; NUM_REGS]>> {
    match fs::read(path) {
        Ok(data) => decode_preset(&data),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
            let scenes = vec![DEFAULT_REGS; 16];
            save_preset_bin(path, &scenes)?;
            Ok(scenes)
        }
        Err(e) => Err(e),
    }
}

fn decode_preset(data: &[u8]) -> std::io::Result<Vec<[u16; NUM_REGS]>> {
    let invalid = || std::io::Error::new(std::io::ErrorKind::InvalidData,
        "preset.bin inválido; o arquivo original foi preservado");
    if data.len() != PRESET_BIN_SIZE { return Err(invalid()); }
    data.chunks_exact(SCENE_BLOCK_SIZE)
        .map(|block| decode_scene_block(block).ok_or_else(invalid)).collect()
}

/// Write beside the destination and replace it only after the complete file is flushed.
pub fn write_atomic(path: &Path, data: &[u8]) -> std::io::Result<()> {
    static NEXT: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
    let suffix = NEXT.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    let tmp = path.with_extension(format!("tmp-{}-{}", std::process::id(), suffix));
    let result = (|| {
        let mut file = fs::OpenOptions::new().write(true).create_new(true).open(&tmp)?;
        file.write_all(data)?;
        file.sync_all()?;
        drop(file);
        fs::rename(&tmp, path)
    })();
    if result.is_err() { let _ = fs::remove_file(&tmp); }
    result
}

pub fn save_preset_bin(path: &Path, scenes: &[[u16; NUM_REGS]]) -> std::io::Result<()> {
    if scenes.len() != 16 {
        return Err(std::io::Error::new(std::io::ErrorKind::InvalidInput, "São necessárias 16 cenas"));
    }
    match fs::read(path) {
        Ok(existing) => {
            decode_preset(&existing)?;
            write_atomic(&path.with_extension("bin.bak"), &existing)?;
        }
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {}
        Err(e) => return Err(e),
    }
    let full: Vec<u8> = scenes.iter().flat_map(encode_scene_block).collect();
    write_atomic(path, &full)
}

/// Official Axios24New.exe 128-byte repeating XOR key for `.scn` files (extracted from .rdata 0x672c80)
const SCN_XOR_KEY: [u8; 128] = [
    0x7d, 0x85, 0xe9, 0x07, 0xec, 0xf3, 0x32, 0xb9, 0x74, 0xa2, 0x37, 0x92, 0x1c, 0x37, 0x04, 0x2c,
    0x5c, 0x3e, 0xf2, 0xaf, 0x80, 0x83, 0xa0, 0xfa, 0xe1, 0x2d, 0x03, 0xcb, 0xaa, 0xae, 0x02, 0x8f,
    0x49, 0x4e, 0xe5, 0x42, 0x14, 0xec, 0xb8, 0xe2, 0xbe, 0x6b, 0x43, 0x15, 0x2e, 0x8b, 0x1d, 0x01,
    0x30, 0xb2, 0x89, 0x22, 0x3d, 0x8d, 0x9e, 0xd0, 0x14, 0xd1, 0xf8, 0x68, 0xc5, 0xec, 0x69, 0x67,
    0x39, 0xe6, 0x1c, 0xfe, 0x93, 0x48, 0x44, 0x02, 0xdd, 0x7b, 0x8c, 0x67, 0xc9, 0xcc, 0xb6, 0x56,
    0x62, 0x84, 0x69, 0x7f, 0x18, 0x28, 0xcb, 0xbd, 0xc3, 0x06, 0x32, 0x83, 0xfd, 0xa2, 0x8b, 0x9a,
    0xa4, 0x5e, 0x80, 0x6b, 0x36, 0x21, 0x5a, 0x82, 0x4e, 0xbf, 0x1d, 0x58, 0x46, 0xf2, 0xb8, 0x5e,
    0xb2, 0xe5, 0x5d, 0xeb, 0x69, 0x6c, 0x57, 0x04, 0xa4, 0x5f, 0x2a, 0x21, 0xa9, 0x11, 0x68, 0xa2,
];

#[derive(Debug, Clone)]
pub struct OfficialSceneFile {
    pub name: String,
    pub text: Vec<String>,
    pub regs: [u16; NUM_REGS],
    pub layout: FirmwareLayout,
    pub device_regs: Vec<u16>,
    pub document: serde_json::Value,
}

pub fn decode_official_scn(bytes: &[u8]) -> Option<OfficialSceneFile> {
    if bytes.len() > 1_000_000 { return None; }
    let decrypted: Vec<u8> = bytes.iter().enumerate()
        .map(|(i, b)| b ^ SCN_XOR_KEY[i % SCN_XOR_KEY.len()]).collect();
    let document: serde_json::Value = serde_json::from_slice(&decrypted).ok()?;
    if document.get("code")?.as_str()? != "0xE001"
        || document.get("type")?.as_str()? != "0x21"
        || document.get("magic")?.as_u64()? != 28581 { return None; }
    let scenes = document.get("scenes")?.as_array()?;
    if scenes.len() != 1 { return None; }
    let scene = &scenes[0];
    if scene.get("magic")?.as_u64()? != 584
        || !(1..=16).contains(&scene.get("num")?.as_u64()?) { return None; }
    let name = scene.get("name")?.as_str()?.to_owned();
    let text: Vec<String> = scene.get("text")?.as_array()?.iter()
        .map(|v| v.as_str().map(str::to_owned)).collect::<Option<_>>()?;
    if text.len() > 60 { return None; }
    let hex = scene.get("data")?.as_str()?;
    let layout = match hex.len() {
        n if n == NUM_REGS * 8 => FirmwareLayout::Legacy,
        n if n == AX24E_NUM_REGS * 8 => FirmwareLayout::Ax24e2511,
        _ => return None,
    };
    let mut device_regs = vec![0u16; layout.num_regs()];
    let mut seen = vec![false; device_regs.len()];
    for pair in hex.as_bytes().chunks_exact(8) {
        let reg = usize::from_str_radix(std::str::from_utf8(&pair[..4]).ok()?, 16).ok()?;
        let val = u16::from_str_radix(std::str::from_utf8(&pair[4..]).ok()?, 16).ok()?;
        if reg >= seen.len() || seen[reg] { return None; }
        seen[reg] = true;
        device_regs[reg] = val;
    }
    if seen.iter().any(|v| !v) { return None; }
    let mut regs = DEFAULT_REGS;
    for (reg, &val) in device_regs.iter().enumerate() {
        if let Some(r) = layout.from_device(reg as u16) { regs[r as usize] = val; }
    }
    Some(OfficialSceneFile { name, text, regs, layout, device_regs, document })
}

pub fn encode_official_scn(
    scene_num: usize, scene_name: &str, channel_names: &[String; 60],
    regs: &[u16; NUM_REGS], layout: FirmwareLayout,
) -> Vec<u8> {
    encode_official_scn_preserving(scene_num, scene_name, channel_names, regs, layout, None)
}

/// Retain all unknown firmware registers and JSON metadata from the imported source.
pub fn encode_official_scn_preserving(
    scene_num: usize, scene_name: &str, channel_names: &[String; 60],
    regs: &[u16; NUM_REGS], layout: FirmwareLayout, source: Option<&OfficialSceneFile>,
) -> Vec<u8> {
    use std::fmt::Write;
    let layout = source.map(|s| s.layout).unwrap_or(layout);
    let mut dev = source.map(|s| s.device_regs.clone()).unwrap_or_else(|| {
        let mut d = vec![0u16; layout.num_regs()];
        if layout == FirmwareLayout::Ax24e2511 {
            for i in 0..26 { d[0xB2F + i] = (i + 1) as u16; }
            for i in 0..10 { d[0xB49 + i] = (i + 1) as u16; }
        }
        d
    });
    for (r, &v) in regs.iter().enumerate() {
        let d = layout.to_device(r as u16) as usize;
        if d < dev.len() && source.is_none_or(|s| s.regs[r] != v) { dev[d] = v; }
    }
    let mut data = String::with_capacity(dev.len() * 8);
    for (r, v) in dev.iter().enumerate() { let _ = write!(data, "{:04X}{:04X}", r, v); }
    let mut json = source.map(|s| s.document.clone()).unwrap_or_else(|| serde_json::json!({
        "code":"0xE001", "type":"0x21", "magic":28581,
        "scenes":[{"num":1,"name":"","text":[],"data":"","magic":584}]
    }));
    let scene = &mut json["scenes"][0];
    scene["num"] = serde_json::json!(scene_num.clamp(1,16));
    scene["name"] = serde_json::json!(scene_name);
    scene["text"] = serde_json::json!(channel_names.as_slice());
    scene["data"] = serde_json::json!(data);
    let bytes = serde_json::to_vec(&json).expect("JSON value serializes");
    bytes.iter().enumerate().map(|(i,b)| b ^ SCN_XOR_KEY[i % SCN_XOR_KEY.len()]).collect()
}

#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub enum ConnectionMode {
    Demo,
    Udp { ip: String, port: u16 },
    Tcp { ip: String, port: u16 },
    Serial { port_name: String, baud: u32 },
}

impl ConnectionMode {
    pub fn label(&self) -> String {
        match self {
            ConnectionMode::Demo => "MODO DEMO (Offline)".to_string(),
            ConnectionMode::Udp { ip, port } => format!("UDP {}:{}", ip, port),
            ConnectionMode::Tcp { ip, port } => format!("TCP {}:{}", ip, port),
            ConnectionMode::Serial { port_name, baud } => format!("SERIAL {} @ {}", port_name, baud),
        }
    }
}

#[derive(Debug, Clone)]
pub struct DiscoveredDevice {
    pub name: String,
    pub ip: String,
    pub fw_version: String,
}

#[derive(Debug)]
pub enum NetEvent {
    ParamUpdates(Vec<(u16, u16)>),
    ChannelName { ch: usize, name: String },
    SceneName { slot: usize, name: String },
    RtaLevels(Vec<u8>),
    DeviceDiscovered(DiscoveredDevice),
    Connected(String),
    TransportOpened(String),
    Error(String),
}

pub struct HardwareLink {
    pub mode: ConnectionMode,
    pub firmware_layout: FirmwareLayout,
    tx_out: Option<Sender<Vec<u8>>>,
    rx_in: Option<Receiver<NetEvent>>,
    last_reply: Option<Instant>,
    firmware_confirmed: bool,
}

impl Default for HardwareLink {
    fn default() -> Self {
        Self {
            mode: ConnectionMode::Demo,
            firmware_layout: FirmwareLayout::Ax24e2511,
            tx_out: None,
            rx_in: None,
            last_reply: None,
            firmware_confirmed: false,
        }
    }
}

impl HardwareLink {
    #[cfg(test)]
    pub fn test_channels() -> (Self, Receiver<Vec<u8>>, Sender<NetEvent>) {
        let (tx_out, rx_out) = mpsc::channel();
        let (tx_in, rx_in) = mpsc::channel();
        (Self {
            mode: ConnectionMode::Udp { ip: "127.0.0.1".into(), port: 8086 },
            tx_out: Some(tx_out), rx_in: Some(rx_in), ..Self::default()
        }, rx_out, tx_in)
    }

    pub fn connect(&mut self, mode: ConnectionMode) {
        self.disconnect();
        self.mode = mode.clone();
        if matches!(mode, ConnectionMode::Demo) {
            return;
        }
        let (tx_out, rx_out) = mpsc::channel::<Vec<u8>>();
        let (tx_in, rx_in) = mpsc::channel::<NetEvent>();
        self.tx_out = Some(tx_out);
        self.rx_in = Some(rx_in);

        match mode {
            ConnectionMode::Udp { ip, port } => {
                thread::spawn(move || {
                    let ip_clean = ip.trim().to_string();
                    // Use ephemeral port 0.0.0.0:0 (same as probe_udp_devices which passes Windows Firewall NAT)
                    let sock = UdpSocket::bind("0.0.0.0:0")
                        .or_else(|_| UdpSocket::bind(format!("0.0.0.0:{}", UDP_LOCAL_PORT)));
                    match sock {
                        Ok(s) => {
                            let _ = s.set_read_timeout(Some(Duration::from_millis(20)));
                            let _ = s.set_broadcast(true);
                            let target = format!("{}:{}", ip_clean, port);
                            let discover_pkt = build_frame(0x00, &[0x00]);
                            let keepalive = build_param_read_frame(&[0]);
                            let vu_poll = build_param_read_frame(&VU_METER_REGS);
                            let rta_poll = build_frame(0x46, &[0x00, 0x1F]);
                            // Immediately send official discovery + heartbeat + VU poll so mixer & firewall register this UDP session
                            let _ = s.send_to(&discover_pkt, &target);
                            let _ = s.send_to(&build_kv_frame("DEVNAME=\nFW_VER=\n", false), &target);
                            let _ = s.send_to(&keepalive, &target);
                            let _ = s.send_to(&vu_poll, &target);
                            let _ = tx_in.send(NetEvent::TransportOpened(format!(
                                "UDP {} (Keep-Alive Ativo)",
                                target
                            )));
                            let mut buf = [0u8; 2048];
                            let mut ticks: u32 = 0;
                            loop {
                                // Pace outgoing burst (max 4 packets per cycle) so real mixer Wi-Fi & Windows UDP buffers never drop packets!
                                let mut sent_this_tick = 0usize;
                                while sent_this_tick < 4 {
                                    match rx_out.try_recv() {
                                        Ok(pkt) => {
                                            if pkt.is_empty() {
                                                return;
                                            }
                                            let _ = s.send_to(&pkt, &target);
                                            sent_this_tick += 1;
                                        }
                                        Err(_) => break,
                                    }
                                }
                                // Drain all waiting incoming UDP replies immediately
                                let _ = s.set_read_timeout(Some(Duration::from_millis(if sent_this_tick > 0 { 6 } else { 15 })));
                                let mut got_any = false;
                                for _ in 0..32 {
                                    match s.recv_from(&mut buf) {
                                        Ok((n, src)) if src.to_string() == target => {
                                            handle_incoming_bytes(&buf[..n], Some(src), &tx_in);
                                            got_any = true;
                                            let _ = s.set_read_timeout(Some(Duration::from_millis(1)));
                                        }
                                        Ok(_) => continue,
                                        Err(e) if e.kind() == std::io::ErrorKind::ConnectionReset => continue,
                                        Err(_) => break,
                                    }
                                }
                                ticks = ticks.wrapping_add(1);
                                // Poll live per-channel hardware VU meters (0x02..0x0E, 0x29..0x2F) every ~90ms when queue is idle
                                if sent_this_tick == 0 && ticks % 6 == 0 {
                                    let _ = s.send_to(&vu_poll, &target);
                                }
                                // Poll live hardware RTA (0x46) every ~180ms when queue is idle
                                if sent_this_tick == 0 && !got_any && ticks % 12 == 0 {
                                    let _ = s.send_to(&rta_poll, &target);
                                }
                                // Send UDP heartbeat every ~2.5s to keep Wi-Fi/Router NAT alive
                                if ticks % 160 == 0 {
                                    let _ = s.send_to(&keepalive, &target);
                                let _ = s.send_to(&build_kv_frame("DEVNAME=\nFW_VER=\n", false), &target);
                                }
                            }
                        }
                        Err(e) => {
                            let _ = tx_in.send(NetEvent::Error(format!("Erro UDP: {}", e)));
                        }
                    }
                });
            }
            ConnectionMode::Tcp { ip, port } => {
                thread::spawn(move || {
                    let ip_clean = ip.trim().to_string();
                    let target = format!("{}:{}", ip_clean, port);
                    let sock_addr = target
                        .parse()
                        .unwrap_or_else(|_| SocketAddr::from(([172, 14, 10, 1], 8087)));
                    let keepalive = build_kv_frame("DEVNAME=\nFW_VER=\n", false);
                    let vu_poll = build_param_read_frame(&VU_METER_REGS);
                    let rta_poll = build_frame(0x46, &[0x00, 0x1F]);

                    loop {
                        // Check if user requested disconnect before attempting connection
                        if let Ok(pkt) = rx_out.try_recv() {
                            if pkt.is_empty() {
                                return;
                            }
                        }

                        match TcpStream::connect_timeout(&sock_addr, Duration::from_secs(2)) {
                            Ok(mut stream) => {
                                let _ = stream.set_read_timeout(Some(Duration::from_millis(20)));
                                let _ = stream.set_nodelay(true);
                                let _ = stream.write_all(&keepalive);
                                let _ = stream.write_all(&vu_poll);
                                let _ = tx_in.send(NetEvent::TransportOpened(format!(
                                    "TCP {} (Auto-Reconnect Ativo)",
                                    target
                                )));
                                let mut buf = [0u8; 2048];
                                let mut acc: Vec<u8> = Vec::with_capacity(4096);
                                let mut ticks: u32 = 0;
                                let mut link_dead = false;

                                while !link_dead {
                                    let mut sent_this_tick = 0usize;
                                    while let Ok(pkt) = rx_out.try_recv() {
                                        if pkt.is_empty() {
                                            return;
                                        }
                                        if stream.write_all(&pkt).is_err() {
                                            link_dead = true;
                                            break;
                                        }
                                        sent_this_tick += 1;
                                    }
                                    if link_dead {
                                        break;
                                    }
                                    match stream.read(&mut buf) {
                                        Ok(0) => {
                                            // Remote closed connection — trigger auto-reconnect
                                            link_dead = true;
                                        }
                                        Ok(n) => {
                                            acc.extend_from_slice(&buf[..n]);
                                            loop {
                                                let Some(pos) = acc.iter().position(|&b| b == 0x80) else {
                                                    acc.clear();
                                                    break;
                                                };
                                                if pos > 0 {
                                                    acc.drain(0..pos);
                                                }
                                                if acc.len() < 5 {
                                                    break;
                                                }
                                                let crc_off = if acc[1] == 0xFF && acc[2] == 0xFF {
                                                    0x106
                                                } else {
                                                    acc[1] as usize
                                                };
                                                let total = crc_off + 2;
                                                if crc_off < 3 || total > 512 {
                                                    acc.remove(0);
                                                    continue;
                                                }
                                                if acc.len() < total {
                                                    break;
                                                }
                                                let frame: Vec<u8> = acc[..total].to_vec();
                                                if parse_frame(&frame).is_some() {
                                                    acc.drain(0..total);
                                                    handle_incoming_bytes(&frame, Some(sock_addr), &tx_in);
                                                } else {
                                                    acc.remove(0);
                                                }
                                            }
                                        }
                                        Err(_) => {}
                                    }
                                    ticks = ticks.wrapping_add(1);
                                    if sent_this_tick == 0 && ticks % 4 == 0 {
                                        if stream.write_all(&vu_poll).is_err() {
                                            link_dead = true;
                                        }
                                    }
                                    if sent_this_tick == 0 && ticks % 12 == 0 && !link_dead {
                                        if stream.write_all(&rta_poll).is_err() {
                                            link_dead = true;
                                        }
                                    }
                                    if ticks % 125 == 0 && !link_dead {
                                        if stream.write_all(&keepalive).is_err() {
                                            link_dead = true;
                                        }
                                    }
                                }

                                let _ = tx_in.send(NetEvent::Error(format!(
                                    "Queda Wi-Fi/TCP em {}. Reconectando automaticamente...",
                                    target
                                )));
                                thread::sleep(Duration::from_millis(800));
                            }
                            Err(e) => {
                                let _ = tx_in.send(NetEvent::Error(format!(
                                    "Sem resposta TCP {} ({}). Tentando novamente...",
                                    target, e
                                )));
                                // Wait 1.5s before auto-retry unless disconnected
                                for _ in 0..15 {
                                    if let Ok(pkt) = rx_out.try_recv() {
                                        if pkt.is_empty() {
                                            return;
                                        }
                                    }
                                    thread::sleep(Duration::from_millis(100));
                                }
                            }
                        }
                    }
                });
            }
            ConnectionMode::Serial { port_name, baud } => {
                thread::spawn(move || {
                    match serialport::new(&port_name, baud)
                        .timeout(Duration::from_millis(20))
                        .open()
                    {
                        Ok(mut port) => {
                            let identify = build_kv_frame("DEVNAME=\nFW_VER=\n", false);
                            let _ = port.write_all(&identify);
                            let vu_poll = build_param_read_frame(&VU_METER_REGS);
                            let rta_poll = build_frame(0x46, &[0x00, 0x1F]);
                            let _ = port.write_all(&vu_poll);
                            let _ = tx_in.send(NetEvent::TransportOpened(format!(
                                "Serial {} @ {}",
                                port_name, baud
                            )));
                            let mut buf = [0u8; 512];
                            let mut acc: Vec<u8> = Vec::with_capacity(2048);
                            let mut ticks: u32 = 0;
                            loop {
                                let mut sent_this_tick = 0usize;
                                while sent_this_tick < 4 {
                                    match rx_out.try_recv() {
                                        Ok(pkt) => {
                                            if pkt.is_empty() {
                                                return;
                                            }
                                            let _ = port.write_all(&pkt);
                                            sent_this_tick += 1;
                                        }
                                        Err(_) => break,
                                    }
                                }
                                if let Ok(n) = port.read(&mut buf) {
                                    if n > 0 {
                                        acc.extend_from_slice(&buf[..n]);
                                        loop {
                                            let Some(pos) = acc.iter().position(|&b| b == 0x80) else {
                                                acc.clear();
                                                break;
                                            };
                                            if pos > 0 {
                                                acc.drain(0..pos);
                                            }
                                            if acc.len() < 5 {
                                                break;
                                            }
                                            let crc_off = if acc[1] == 0xFF && acc[2] == 0xFF {
                                                0x106
                                            } else {
                                                acc[1] as usize
                                            };
                                            let total = crc_off + 2;
                                            if crc_off < 3 || total > 512 {
                                                acc.remove(0);
                                                continue;
                                            }
                                            if acc.len() < total {
                                                break;
                                            }
                                            let frame: Vec<u8> = acc[..total].to_vec();
                                            if parse_frame(&frame).is_some() {
                                                acc.drain(0..total);
                                                handle_incoming_bytes(&frame, None, &tx_in);
                                            } else {
                                                acc.remove(0);
                                            }
                                        }
                                    }
                                }
                                ticks = ticks.wrapping_add(1);
                                if sent_this_tick == 0 && ticks % 6 == 0 {
                                    let _ = port.write_all(&vu_poll);
                                }
                                if sent_this_tick == 0 && ticks % 15 == 0 {
                                    let _ = port.write_all(&rta_poll);
                                }
                                if ticks % 125 == 0 {
                                    let _ = port.write_all(&identify);
                                }
                            }
                        }
                        Err(e) => {
                            let _ = tx_in.send(NetEvent::Error(format!("Erro Serial {}: {}", port_name, e)));
                        }
                    }
                });
            }
            ConnectionMode::Demo => {}
        }
    }

    pub fn disconnect(&mut self) {
        if let Some(tx) = self.tx_out.take() {
            let _ = tx.send(Vec::new());
        }
        self.rx_in = None;
        self.mode = ConnectionMode::Demo;
        self.last_reply = None;
        self.firmware_confirmed = false;
    }

    /// Writes require a recent reply and an explicitly recognized firmware layout.
    pub fn can_write(&self) -> bool {
        !matches!(self.mode, ConnectionMode::Demo)
            && self.firmware_confirmed
            && self.last_reply.is_some_and(|t| t.elapsed() < Duration::from_millis(4500))
    }

    pub fn send_frame(&self, frame: Vec<u8>) {
        let Some((cmd, _)) = parse_frame(&frame) else { return; };
        let read_only = matches!(cmd, 0x00 | 0x04 | 0x06 | 0x2E | 0x39 | 0x46);
        if !read_only && !self.can_write() {
            return;
        }
        if let Some(tx) = &self.tx_out {
            let _ = tx.send(frame);
        }
    }

    pub fn send_param(&self, reg: u16, val: u16) {
        if !matches!(self.mode, ConnectionMode::Demo) {
            let dev_reg = self.firmware_layout.to_device(reg);
            self.send_frame(build_param_write_frame(&[(dev_reg, val)]));
        }
    }

    /// Sends all DSP registers to the hardware in safe 24-register frames so offline edits sync completely
    pub fn sync_all_registers(&self, regs: &[u16; NUM_REGS]) {
        if matches!(self.mode, ConnectionMode::Demo) {
            return;
        }
        let mut batch = Vec::with_capacity(24);
        for (idx, &val) in regs.iter().enumerate() {
            let dev_reg = self.firmware_layout.to_device(idx as u16);
            batch.push((dev_reg, val));
            if batch.len() == 24 {
                self.send_frame(build_param_write_frame(&batch));
                batch.clear();
            }
        }
        if !batch.is_empty() {
            self.send_frame(build_param_write_frame(&batch));
        }
    }

    /// Requests all DSP registers (0x06), channel names (0x2E) & scene names (0x04) from the connected mixer
    pub fn read_all_registers(&self) {
        if matches!(self.mode, ConnectionMode::Demo) {
            return;
        }
        let mut batch = Vec::with_capacity(32);
        for idx in 0..self.firmware_layout.num_regs() {
            batch.push(idx as u16);
            if batch.len() == 32 {
                self.send_frame(build_param_read_frame(&batch));
                batch.clear();
            }
        }
        if !batch.is_empty() {
            self.send_frame(build_param_read_frame(&batch));
        }
        // Pull all 60 live channel names (opcode 0x2E)
        for ch in 0..60u8 {
            self.send_frame(build_frame(0x2E, &[ch]));
        }
        // Pull all 16 scene names (opcode 0x04)
        for slot in 1..=16u8 {
            self.send_frame(build_frame(0x04, &[slot]));
        }
    }

    pub fn poll_events(&mut self) -> Vec<NetEvent> {
        let mut events = Vec::new();
        if let Some(rx) = &self.rx_in {
            while let Ok(ev) = rx.try_recv() {
                match &ev {
                    NetEvent::TransportOpened(_) | NetEvent::Error(_) => {
                        self.last_reply = None;
                        self.firmware_confirmed = false;
                    }
                    NetEvent::Connected(_) => {}
                    _ => {
                        if let NetEvent::DeviceDiscovered(dev) = &ev {
                            self.firmware_confirmed = false;
                            if let Some(layout) = FirmwareLayout::detect(&dev.name, &dev.fw_version) {
                                self.firmware_layout = layout;
                                self.firmware_confirmed = true;
                            }
                        }
                        if self.last_reply.is_none() {
                            events.push(NetEvent::Connected(self.mode.label()));
                        }
                        self.last_reply = Some(Instant::now());
                    }
                }
                events.push(ev);
            }
        }
        events
    }
}

fn parse_discovery_reply(cmd: u8, payload: &[u8]) -> Option<(String, String)> {
    if cmd == 0x00 && payload.len() >= 5 {
        let model = u16::from_be_bytes([payload[1], payload[2]]);
        let raw_name = &payload[5..];
        let end = raw_name.iter().position(|&b| b == 0).unwrap_or(raw_name.len());
        let name_str = String::from_utf8_lossy(&raw_name[..end]).trim().to_string();
        let name = if name_str.is_empty() || name_str.eq_ignore_ascii_case("unnamed") {
            "AXIOS24E".to_string()
        } else {
            name_str
        };
        let fw = if model == 0xE001 {
            "AX24E.25.11.01.001".to_string()
        } else {
            format!("0x{:04X}", model)
        };
        return Some((name, fw));
    }
    if cmd == 0x39 || cmd == 0x00 {
        let text = String::from_utf8_lossy(payload);
        let mut name = "AXIOS24".to_string();
        let mut fw = "V1.0".to_string();
        for line in text.lines() {
            if let Some(v) = line.strip_prefix("DEVNAME=") {
                if !v.trim().is_empty() {
                    name = v.trim().to_string();
                }
            } else if let Some(v) = line.strip_prefix("FW_VER=") {
                fw = v.trim().to_string();
            }
        }
        return Some((name, fw));
    }
    None
}

fn handle_incoming_bytes(data: &[u8], src: Option<SocketAddr>, tx: &Sender<NetEvent>) {
    if let Some((cmd, payload)) = parse_frame(data) {
        match cmd {
            // Parameter write ACK, read reply, and live mixer push (opcodes 0x03, 0x06, 0x25)
            0x03 | 0x06 | 0x25 => {
                let mut pairs = Vec::new();
                for chunk in payload.chunks_exact(4) {
                    let reg = u16::from_be_bytes([chunk[0], chunk[1]]);
                    let val = u16::from_be_bytes([chunk[2], chunk[3]]);
                    pairs.push((reg, val));
                }
                if !pairs.is_empty() {
                    let _ = tx.send(NetEvent::ParamUpdates(pairs));
                }
            }
            // Channel name reply (opcode 0x2E: [ch, ascii...])
            0x2E => {
                if let Some(&ch_b) = payload.first() {
                    let ch = ch_b as usize;
                    let nm = String::from_utf8_lossy(&payload[1..])
                        .trim_matches('\0')
                        .trim()
                        .to_string();
                    if ch < 60 && !nm.is_empty() {
                        let _ = tx.send(NetEvent::ChannelName { ch, name: nm });
                    }
                }
            }
            // Scene name reply (opcode 0x04: [slot_1..16, ascii...])
            0x04 => {
                if let Some(&slot_b) = payload.first() {
                    let slot = slot_b as usize;
                    let nm = String::from_utf8_lossy(&payload[1..])
                        .trim_matches('\0')
                        .trim()
                        .to_string();
                    if (1..=16).contains(&slot) && !nm.is_empty() {
                        let _ = tx.send(NetEvent::SceneName { slot, name: nm });
                    }
                }
            }
            // Live RTA / VU telemetry reply (opcode 0x46: [start, count, b0..])
            0x46 => {
                if payload.len() >= 3 {
                    let _ = tx.send(NetEvent::RtaLevels(payload[2..].to_vec()));
                }
            }
            // Discovery / KV info response (opcode 0x00 binary or 0x39 KV text)
            0x39 | 0x00 => {
                if let Some((name, fw)) = parse_discovery_reply(cmd, payload) {
                    let _ = tx.send(NetEvent::DeviceDiscovered(DiscoveredDevice {
                        name,
                        ip: src.map(|addr| addr.ip().to_string()).unwrap_or_default(),
                        fw_version: fw,
                    }));
                }
            }
            _ => {}
        }
    }
}

/// Detects the primary local IPv4 address of this PC (for subnet broadcast & UI diagnostics)
pub fn detect_local_ipv4() -> Option<std::net::Ipv4Addr> {
    for target in ["172.14.10.1:8086", "192.168.4.1:8086", "8.8.8.8:80"] {
        if let Ok(sock) = UdpSocket::bind("0.0.0.0:0") {
            if sock.connect(target).is_ok() {
                if let Ok(std::net::SocketAddr::V4(addr)) = sock.local_addr() {
                    let ip = *addr.ip();
                    if !ip.is_loopback() && !ip.is_unspecified() {
                        return Some(ip);
                    }
                }
            }
        }
    }
    None
}

/// Broadcasts official 0x00 (`80 04 00 00 25 68`) + 0x39 UDP discovery probes on port 8086 across LAN subnet, Wi-Fi AP, factory IPs & localhost.
/// Resilient to Windows WSAECONNRESET (os error 10054) ICMP port-unreachable errors when localhost:8086 is not running the emulator.
pub fn probe_udp_devices() -> Vec<DiscoveredDevice> {
    use std::io::ErrorKind;
    use std::time::Instant;

    let mut found: Vec<DiscoveredDevice> = Vec::new();
    let probe_official = build_frame(0x00, &[0x00]); // Exact 80 04 00 00 25 68 from AX24E.25.11.01.001.exe
    let probe_kv = build_kv_frame("DEVNAME=\nFW_VER=\nFW_BUILD=\n", false);

    // Collect distinct local IPv4 addresses via routing probes so multi-NIC Windows PCs (Wi-Fi + Ethernet + VPN) broadcast on all active interfaces
    let mut local_ips: Vec<std::net::Ipv4Addr> = Vec::new();
    for probe_dst in [
        "172.14.10.1:8086",
        "192.168.4.1:8086",
        "192.168.1.1:8086",
        "192.168.0.1:8086",
        "10.0.0.1:8086",
        "8.8.8.8:80",
    ] {
        if let Ok(s) = UdpSocket::bind("0.0.0.0:0") {
            if s.connect(probe_dst).is_ok() {
                if let Ok(SocketAddr::V4(addr)) = s.local_addr() {
                    let ip = *addr.ip();
                    if !ip.is_loopback() && !ip.is_unspecified() && !local_ips.contains(&ip) {
                        local_ips.push(ip);
                    }
                }
            }
        }
    }

    let mut targets: Vec<String> = vec!["255.255.255.255".to_string()];
    for ip in &local_ips {
        let o = ip.octets();
        let bcast = format!("{}.{}.{}.255", o[0], o[1], o[2]);
        if !targets.contains(&bcast) {
            targets.push(bcast);
        }
    }
    for &(ip, _) in &DUONN_FACTORY_IPS {
        let s = ip.to_string();
        if !targets.contains(&s) {
            targets.push(s);
        }
    }
    // Probe localhost LAST (or on its own) so closed localhost:8086 never blocks LAN packets
    targets.push("127.0.0.1".to_string());

    // Bind primary wildcard socket + per-interface sockets so Windows broadcasts reach Wi-Fi even if Ethernet/VPN is default
    let mut sockets: Vec<UdpSocket> = Vec::new();
    if let Ok(s) = UdpSocket::bind("0.0.0.0:0") {
        let _ = s.set_broadcast(true);
        let _ = s.set_read_timeout(Some(Duration::from_millis(40)));
        sockets.push(s);
    }
    for ip in &local_ips {
        if let Ok(s) = UdpSocket::bind(SocketAddr::from((*ip, 0))) {
            let _ = s.set_broadcast(true);
            let _ = s.set_read_timeout(Some(Duration::from_millis(40)));
            sockets.push(s);
        }
    }
    if sockets.is_empty() {
        return found;
    }

    let send_burst = |socks: &[UdpSocket]| {
        for (idx, sock) in socks.iter().enumerate() {
            for t in &targets {
                // Only send 127.0.0.1 from the wildcard socket
                if idx > 0 && t == "127.0.0.1" {
                    continue;
                }
                let _ = sock.send_to(&probe_official, (t.as_str(), UDP_REMOTE_PORT));
                let _ = sock.send_to(&probe_kv, (t.as_str(), UDP_REMOTE_PORT));
            }
        }
    };

    send_burst(&sockets);
    let start = Instant::now();
    let deadline = start + Duration::from_millis(900);
    let mut second_burst_sent = false;
    let mut buf = [0u8; 512];

    while Instant::now() < deadline {
        if !second_burst_sent && start.elapsed() >= Duration::from_millis(320) {
            send_burst(&sockets);
            second_burst_sent = true;
        }
        for sock in &sockets {
            loop {
                match sock.recv_from(&mut buf) {
                    Ok((n, src)) => {
                        if let Some((cmd, payload)) = parse_frame(&buf[..n]) {
                            if let Some((name, fw)) = parse_discovery_reply(cmd, payload) {
                                let ip_str = src.ip().to_string();
                                if !found.iter().any(|d| d.ip == ip_str) {
                                    found.push(DiscoveredDevice {
                                        name,
                                        ip: ip_str,
                                        fw_version: fw,
                                    });
                                }
                            }
                        }
                    }
                    // CRITICAL on Windows: closed UDP targets (e.g. 127.0.0.1:8086 when emulator is off)
                    // raise WSAECONNRESET (ConnectionReset). Ignore it and keep listening for LAN replies!
                    Err(e) if e.kind() == ErrorKind::ConnectionReset || e.kind() == ErrorKind::Interrupted => {
                        continue;
                    }
                    Err(_) => break,
                }
            }
        }
    }
    found
}

#[cfg(test)]
mod scene_regressions {
    use super::*;
    fn xor(bytes: &[u8]) -> Vec<u8> {
        bytes.iter().enumerate().map(|(i, b)| b ^ SCN_XOR_KEY[i % SCN_XOR_KEY.len()]).collect()
    }

    #[test]
    fn incomplete_scene_is_rejected() {
        let json = format!("{{\"name\":\"Broken\",\"data\":\"{}\"}}", "00000001".repeat(100));
        assert!(decode_official_scn(&xor(json.as_bytes())).is_none());

    }

    #[test]
    fn duplicate_and_invalid_registers_are_rejected() {
        let names = std::array::from_fn(|i| format!("CH{i}"));
        let bytes = encode_official_scn(1, "Valid", &names, &DEFAULT_REGS, FirmwareLayout::Legacy);
        let mut doc: serde_json::Value = serde_json::from_slice(&xor(&bytes)).unwrap();
        doc["scenes"][0]["data"] = serde_json::json!("00000001".repeat(NUM_REGS));
        assert!(decode_official_scn(&xor(&serde_json::to_vec(&doc).unwrap())).is_none());
        doc["scenes"][0]["data"] = serde_json::json!("ZZZZ0001".repeat(NUM_REGS));
        assert!(decode_official_scn(&xor(&serde_json::to_vec(&doc).unwrap())).is_none());
    }

    #[test]
    fn custom_routing_survives_scene_roundtrip() {
        let names = std::array::from_fn(|i| format!("CH{i}"));
        let encoded = encode_official_scn(1, "Route", &names, &DEFAULT_REGS, FirmwareLayout::Ax24e2511);
        let original_json = String::from_utf8(xor(&encoded)).unwrap();
        assert!(original_json.contains("0B2F0001"));
        let custom_json = original_json.replacen("0B2F0001", "0B2F000A", 1);
        let imported = decode_official_scn(&xor(custom_json.as_bytes())).unwrap();
        let exported = encode_official_scn_preserving(1, &imported.name, &names, &imported.regs, FirmwareLayout::Ax24e2511, Some(&imported));
        let result = String::from_utf8(xor(&exported)).unwrap();
        assert!(result.contains("0B2F000A"));
        let restored = decode_official_scn(&exported).unwrap();
        assert_eq!(restored.device_regs, imported.device_regs);
    }
}

/// Lists available serial ports on the system
pub fn list_serial_ports() -> Vec<String> {
    let mut ports: Vec<String> = serialport::available_ports()
        .unwrap_or_default()
        .into_iter()
        .map(|p| p.port_name)
        .collect();
    if ports.is_empty() {
        for i in [1, 2, 3, 4, 5, 6, 7, 8] {
            ports.push(format!("COM{}", i));
        }
    }
    ports
}
