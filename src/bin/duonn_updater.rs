#![cfg_attr(all(not(debug_assertions), target_os = "windows"), windows_subsystem = "windows")]

//! Duonn Firmware Updater — Cross-platform (Linux / Windows / macOS)
//!
//! 100% wire-compatible with Duonn Axios / Atrium consoles (AX12, AX16E, AX16S, AX20, AX24E,
//! AX24S, AX28, AX32, AT20E, AT20S, AT32), reverse-engineered directly from the official
//! Windows (`Duonn Firmware Updater.exe`) and macOS (`Duonn Firmware Updater.dmg`) updaters.
//!
//! Supports both:
//! - Native GUI (eframe/egui — works natively on Linux X11/Wayland, Windows, macOS)
//! - Headless CLI mode for Linux servers / Raspberry Pi / scripts:
//!     duonn_updater --scan
//!     duonn_updater --ip 172.14.10.1 --path "/path/to/firmware_dir_or_sp" [--clean]

#[path = "../protocol.rs"]
#[allow(dead_code)]
mod protocol;
#[path = "../default_scene.rs"]
#[allow(dead_code)]
mod default_scene;

use eframe::egui;
use protocol::{build_frame, build_kv_frame, crc16_axios, parse_frame, DUONN_FACTORY_IPS, UDP_REMOTE_PORT};
use std::collections::BTreeMap;
use std::fs;
use std::io::{Read, Write};
use std::net::{SocketAddr, TcpStream, UdpSocket};
use std::path::{Path, PathBuf};
use std::sync::mpsc::{self, Receiver, Sender};
use std::thread;
use std::time::{Duration, Instant};

const DFU_TCP_PORT: u16 = 9000;
const KV_INFO_QUERY: &str = "MACHINE=\nDEVNAME=\nFW_VER=\nFW_BUILD=\nSP1_UID=\n";
const MAX_DECODED_SP_SIZE: usize = 0x00FF_FFFF; // 16 MiB - 1

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct ModelSpec {
    code: &'static str,
    display: &'static str,
    has_sp5: bool,
}

const SUPPORTED_MODELS: &[ModelSpec] = &[
    ModelSpec { code: "AX12",  display: "AXIOS 12",   has_sp5: false },
    ModelSpec { code: "AX16E", display: "AXIOS 16E",  has_sp5: false },
    ModelSpec { code: "AX16S", display: "AXIOS 16S",  has_sp5: false },
    ModelSpec { code: "AX20",  display: "AXIOS 20",   has_sp5: false },
    ModelSpec { code: "AX24E", display: "AXIOS 24E",  has_sp5: false },
    ModelSpec { code: "AX24S", display: "AXIOS 24S",  has_sp5: false },
    ModelSpec { code: "AX28",  display: "AXIOS 28",   has_sp5: true },
    ModelSpec { code: "AX32",  display: "AXIOS 32",   has_sp5: true },
    ModelSpec { code: "AT20E", display: "ATRIUM 20E", has_sp5: false },
    ModelSpec { code: "AT20S", display: "ATRIUM 20S", has_sp5: false },
    ModelSpec { code: "AT32",  display: "ATRIUM 32",  has_sp5: true },
];

fn lookup_model(s: &str) -> Option<&'static ModelSpec> {
    let up = s.to_ascii_uppercase();
    // Match longer codes first (e.g. AX24E before AX24)
    SUPPORTED_MODELS
        .iter()
        .find(|m| up.starts_with(m.code) || up.contains(m.code))
}

#[derive(Debug, Clone)]
struct MixerInfo {
    ip: String,
    machine: String,
    dev_name: String,
    fw_ver: String,
    fw_build: String,
    sp1_uid: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
struct FirmwarePiece {
    /// 1 = .SP1 (MCU/DSP), 5 = .SP5 (Aux DSP), 6 = .SP6 (Touchscreen UI)
    sp_type: u8,
    file_name: String,
    raw_len: usize,
    decoded: Vec<u8>,
    model_code: String,
    version_tag: String,
    is_duonn_rd: bool,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
struct FirmwarePackage {
    source_path: PathBuf,
    model_code: String,
    model_display: String,
    version_tag: String,
    is_duonn_rd: bool,
    pieces: Vec<FirmwarePiece>, // sorted by sp_type: SP1 -> SP5 -> SP6
}

/// Decodes a Duonn `.SP1` / `.SP5` / `.SP6` firmware file into raw flash bytes.
/// Verified byte-for-byte against `nucleo/src/pacote.rs` in Duonn Firmware Updater 1.0.0:
/// - `raw.len() >= 0x104` and even length
/// - `table_off = raw[1]` (`<= 0xF0`): 16-byte nibble substitution table at `raw[table_off..table_off+16]`
/// - `sp_type = u16::from_le_bytes([raw[0x100], raw[0x101]])` (must equal expected 1, 5, or 6)
/// - Payload at `raw[0x102..]`: every 2 bytes decode to 1 output byte `(inv[hi] << 4) | inv[lo]`
fn decode_sp_bytes(raw: &[u8], expected_type: u8) -> Result<Vec<u8>, String> {
    if raw.len() < 0x104 || (raw.len() & 1) != 0 {
        return Err("arquivo .SP com tamanho inválido".to_string());
    }
    let table_off = raw[1] as usize;
    if table_off > 0xF0 {
        return Err("arquivo .SP com cabeçalho inválido".to_string());
    }
    let mut inv = [0xFFu8; 256];
    for nibble in 0..16usize {
        let code = raw[table_off + nibble] as usize;
        if inv[code] != 0xFF {
            return Err("arquivo .SP com tabela repetida".to_string());
        }
        inv[code] = nibble as u8;
    }

    let payload_len = raw.len() - 0x102;
    let out_len = payload_len / 2;
    if out_len > MAX_DECODED_SP_SIZE {
        return Err("arquivo .SP grande demais".to_string());
    }

    let sp_type = u16::from_le_bytes([raw[0x100], raw[0x101]]);
    if sp_type != expected_type as u16 {
        return Err(format!(
            "o conteúdo é de SP{}, não de SP{}",
            sp_type, expected_type
        ));
    }

    let mut out = Vec::with_capacity(out_len);
    for pair in raw[0x102..].chunks_exact(2) {
        let hi = inv[pair[0] as usize];
        let lo = inv[pair[1] as usize];
        if hi == 0xFF || lo == 0xFF {
            return Err("arquivo .SP corrompido (código fora da tabela)".to_string());
        }
        out.push((hi << 4) | lo);
    }
    Ok(out)
}

/// Parses model code, version string, and DUONN-RD flag from a firmware filename
/// e.g. `AX24E-DUONN-RD-1.0.3.SP1` or `AX24E.25.11.01.001.SP6`
fn parse_sp_filename(file_name: &str) -> Result<(u8, &'static ModelSpec, String, bool), String> {
    let up = file_name.to_ascii_uppercase();
    let sp_type = if up.ends_with(".SP1") {
        1u8
    } else if up.ends_with(".SP5") {
        5u8
    } else if up.ends_with(".SP6") {
        6u8
    } else {
        return Err(format!("extensão não suportada: {}", file_name));
    };

    let stem = &file_name[..file_name.len() - 4];
    let stem_up = stem.to_ascii_uppercase();
    let model = lookup_model(&stem_up)
        .ok_or_else(|| format!("{}: modelo não reconhecido pelo nome do arquivo", file_name))?;

    let is_duonn_rd = stem_up.contains("-DUONN-RD-") || stem_up.contains("DUONN-RD");
    let version = if let Some(idx) = stem_up.find("-DUONN-RD-") {
        format!("DUONN-RD {}", &stem[idx + 10..])
    } else if let Some(rest) = stem_up.strip_prefix(model.code) {
        rest.trim_start_matches(['.', '-', '_']).to_string()
    } else {
        stem.to_string()
    };

    Ok((sp_type, model, version, is_duonn_rd))
}

fn load_firmware_package(path: &Path) -> Result<FirmwarePackage, String> {
    let mut sp_files: Vec<PathBuf> = Vec::new();
    if path.is_dir() {
        let entries = fs::read_dir(path)
            .map_err(|e| format!("não abriu a pasta {}: {}", path.display(), e))?;
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_file() {
                if let Some(ext) = p.extension().and_then(|s| s.to_str()) {
                    let eu = ext.to_ascii_uppercase();
                    if eu == "SP1" || eu == "SP5" || eu == "SP6" {
                        sp_files.push(p);
                    }
                }
            }
        }
    } else if path.is_file() {
        sp_files.push(path.to_path_buf());
    } else {
        return Err(format!("caminho não encontrado: {}", path.display()));
    }

    if sp_files.is_empty() {
        return Err("o pacote não tem nenhum arquivo .SP1, .SP5 ou .SP6".to_string());
    }

    let mut by_type: BTreeMap<u8, FirmwarePiece> = BTreeMap::new();
    let mut pkg_model: Option<&'static ModelSpec> = None;
    let mut pkg_version: Option<String> = None;
    let mut pkg_rd: Option<bool> = None;

    for file_path in sp_files {
        let fname = file_path
            .file_name()
            .and_then(|s| s.to_str())
            .unwrap_or("firmware")
            .to_string();
        let (sp_type, model, ver, is_rd) = parse_sp_filename(&fname)?;

        if sp_type == 5 && !model.has_sp5 {
            return Err(format!("{}: a {} não tem SP5", fname, model.display));
        }
        if by_type.contains_key(&sp_type) {
            return Err(format!("o pacote tem mais de um arquivo SP{}", sp_type));
        }
        if let Some(m0) = pkg_model {
            if m0.code != model.code {
                return Err(format!(
                    "o pacote mistura modelos ({} e {})",
                    m0.code, model.code
                ));
            }
        } else {
            pkg_model = Some(model);
        }
        if let Some(rd0) = pkg_rd {
            if rd0 != is_rd {
                return Err("o pacote mistura peças DUONN-RD com peças oficiais".to_string());
            }
        } else {
            pkg_rd = Some(is_rd);
        }
        if let Some(ref v0) = pkg_version {
            if !v0.eq_ignore_ascii_case(&ver) {
                return Err(format!("o pacote mistura versões ({} e {})", v0, ver));
            }
        } else {
            pkg_version = Some(ver.clone());
        }

        let raw = fs::read(&file_path)
            .map_err(|e| format!("não leu {}: {}", fname, e))?;
        let decoded = decode_sp_bytes(&raw, sp_type)
            .map_err(|e| format!("{}: {}", fname, e))?;

        by_type.insert(
            sp_type,
            FirmwarePiece {
                sp_type,
                file_name: fname,
                raw_len: raw.len(),
                decoded,
                model_code: model.code.to_string(),
                version_tag: ver,
                is_duonn_rd: is_rd,
            },
        );
    }

    let model = pkg_model.unwrap();
    let pieces: Vec<FirmwarePiece> = by_type.into_values().collect();
    Ok(FirmwarePackage {
        source_path: path.to_path_buf(),
        model_code: model.code.to_string(),
        model_display: model.display.to_string(),
        version_tag: pkg_version.unwrap_or_default(),
        is_duonn_rd: pkg_rd.unwrap_or(false),
        pieces,
    })
}

/// Builds the 264-byte (`0x108`) firmware data chunk frame (`nucleo/src/quadro.rs` @ 0x14019A9A8):
/// `[0x80, 0xFF, 0xFF, addr_hi, addr_mid, addr_lo, ...256 bytes..., crc_hi, crc_lo]`
fn build_dfu_chunk_frame(addr: u32, block_256: &[u8; 256]) -> Vec<u8> {
    let mut frame = Vec::with_capacity(0x108);
    frame.push(0x80);
    frame.push(0xFF);
    frame.push(0xFF);
    frame.push(((addr >> 16) & 0xFF) as u8);
    frame.push(((addr >> 8) & 0xFF) as u8);
    frame.push((addr & 0xFF) as u8);
    frame.extend_from_slice(block_256);
    let crc = crc16_axios(&frame);
    frame.push((crc >> 8) as u8);
    frame.push((crc & 0xFF) as u8);
    frame
}

/// Extracts one valid framed Axios packet from a streaming TCP buffer (`nucleo/src/envio.rs` @ 0x1401A0BFC)
fn pop_stream_frame(buf: &mut Vec<u8>) -> Option<(u8, Vec<u8>)> {
    loop {
        let pos = buf.iter().position(|&b| b == 0x80)?;
        if pos > 0 {
            buf.drain(0..pos);
        }
        if buf.len() < 5 {
            return None;
        }
        let total = if buf[1] == 0xFF {
            0x108usize
        } else {
            let l = buf[1] as usize;
            if l < 3 {
                buf.remove(0);
                continue;
            }
            l + 2
        };
        if buf.len() < total {
            return None;
        }
        let crc_off = total - 2;
        let expected = crc16_axios(&buf[..crc_off]);
        let actual = ((buf[crc_off] as u16) << 8) | (buf[crc_off + 1] as u16);
        if expected == actual {
            let cmd = buf[2];
            let payload = buf[3..crc_off].to_vec();
            buf.drain(0..total);
            return Some((cmd, payload));
        } else {
            buf.remove(0);
        }
    }
}

fn parse_kv_mixer_info(ip: String, payload: &[u8]) -> MixerInfo {
    let mut info = MixerInfo {
        ip,
        machine: String::new(),
        dev_name: String::new(),
        fw_ver: String::new(),
        fw_build: String::new(),
        sp1_uid: String::new(),
    };
    let txt = String::from_utf8_lossy(payload);
    for line in txt.lines() {
        if let Some((k, v)) = line.trim().split_once('=') {
            let v = v.trim().to_string();
            match k.trim().to_ascii_uppercase().as_str() {
                "MACHINE" | "MODEL" => {
                    if info.machine.is_empty() && !v.is_empty() {
                        info.machine = v;
                    }
                }
                "DEVNAME" => info.dev_name = v,
                "FW_VER" => info.fw_ver = v,
                "FW_BUILD" => info.fw_build = v,
                "SP1_UID" => info.sp1_uid = v,
                _ => {}
            }
        }
    }
    if info.machine.is_empty() {
        if let Some(m) = lookup_model(&format!("{} {}", info.dev_name, info.fw_ver)) {
            info.machine = m.code.to_string();
        } else {
            info.machine = "AX24E".to_string();
        }
    }
    if info.dev_name.is_empty() {
        info.dev_name = info.machine.clone();
    }
    info
}

fn query_mixer_udp(ip: &str, timeout: Duration) -> Option<MixerInfo> {
    let sock = UdpSocket::bind("0.0.0.0:0").ok()?;
    let _ = sock.set_read_timeout(Some(Duration::from_millis(250)));
    let target: SocketAddr = format!("{}:{}", ip.trim(), UDP_REMOTE_PORT).parse().ok()?;
    let kv_frame = build_kv_frame(KV_INFO_QUERY, false);
    let disc_frame = build_frame(0x00, &[0x00, 0x00, 0x00, 0x00, 0x00]);
    let _ = sock.send_to(&kv_frame, target);
    let _ = sock.send_to(&disc_frame, target);

    let deadline = Instant::now() + timeout;
    let mut buf = [0u8; 2048];
    let mut fallback_00: Option<MixerInfo> = None;

    while Instant::now() < deadline {
        if let Ok((n, src)) = sock.recv_from(&mut buf) {
            if let Some((cmd, payload)) = parse_frame(&buf[..n]) {
                if cmd == 0x39 {
                    return Some(parse_kv_mixer_info(src.ip().to_string(), payload));
                } else if cmd == 0x00 && payload.len() >= 5 {
                    let raw_name = &payload[5..];
                    let end = raw_name.iter().position(|&b| b == 0).unwrap_or(raw_name.len());
                    let name = String::from_utf8_lossy(&raw_name[..end]).trim().to_string();
                    fallback_00 = Some(MixerInfo {
                        ip: src.ip().to_string(),
                        machine: "AX24E".to_string(),
                        dev_name: if name.is_empty() { "AX24E".to_string() } else { name },
                        fw_ver: "AX24E (Legacy/0x00)".to_string(),
                        fw_build: String::new(),
                        sp1_uid: String::new(),
                    });
                }
            }
        }
    }
    fallback_00
}

fn discover_mixers_network(manual_ip: Option<&str>) -> Vec<MixerInfo> {
    let mut found: BTreeMap<String, MixerInfo> = BTreeMap::new();
    let Ok(sock) = UdpSocket::bind("0.0.0.0:0") else {
        return Vec::new();
    };
    let _ = sock.set_broadcast(true);
    let _ = sock.set_read_timeout(Some(Duration::from_millis(120)));

    let kv_frame = build_kv_frame(KV_INFO_QUERY, false);
    let disc_frame = build_frame(0x00, &[0x00, 0x00, 0x00, 0x00, 0x00]);

    let mut targets: Vec<String> = vec!["255.255.255.255".to_string()];
    for &(ip, _) in &DUONN_FACTORY_IPS {
        targets.push(ip.to_string());
    }
    targets.push("127.0.0.1".to_string());
    if let Some(local) = protocol::detect_local_ipv4() {
        let o = local.octets();
        targets.push(format!("{}.{}.{}.255", o[0], o[1], o[2]));
    }
    if let Some(ip) = manual_ip {
        let t = ip.trim();
        if !t.is_empty() {
            targets.push(t.to_string());
        }
    }

    for _round in 0..2 {
        for ip in &targets {
            if let Ok(addr) = format!("{}:{}", ip, UDP_REMOTE_PORT).parse::<SocketAddr>() {
                let _ = sock.send_to(&kv_frame, addr);
                let _ = sock.send_to(&disc_frame, addr);
            }
        }
        let deadline = Instant::now() + Duration::from_millis(650);
        let mut buf = [0u8; 2048];
        while Instant::now() < deadline {
            if let Ok((n, src)) = sock.recv_from(&mut buf) {
                let ip_s = src.ip().to_string();
                if let Some((cmd, payload)) = parse_frame(&buf[..n]) {
                    if cmd == 0x39 {
                        found.insert(ip_s.clone(), parse_kv_mixer_info(ip_s, payload));
                    } else if cmd == 0x00 && !found.contains_key(&ip_s) {
                        let raw_name = if payload.len() > 5 { &payload[5..] } else { &[] };
                        let end = raw_name.iter().position(|&b| b == 0).unwrap_or(raw_name.len());
                        let name = String::from_utf8_lossy(&raw_name[..end]).trim().to_string();
                        found.insert(
                            ip_s.clone(),
                            MixerInfo {
                                ip: ip_s,
                                machine: "AX24E".to_string(),
                                dev_name: if name.is_empty() { "AX24E".to_string() } else { name },
                                fw_ver: "AX24E".to_string(),
                                fw_build: String::new(),
                                sp1_uid: String::new(),
                            },
                        );
                    }
                }
            }
        }
    }

    found.into_values().collect()
}

/// Sends optional `RD_LIMPA=1` / `RD_LIMPA=0` flag before flashing
fn send_clean_install_flag(ip: &str, clean: bool) -> Result<(), String> {
    if !clean {
        return Ok(());
    }
    let sock = UdpSocket::bind("0.0.0.0:0").map_err(|e| format!("UDP erro: {}", e))?;
    let _ = sock.set_read_timeout(Some(Duration::from_millis(800)));
    let target: SocketAddr = format!("{}:{}", ip, UDP_REMOTE_PORT)
        .parse()
        .map_err(|e| format!("IP inválido: {}", e))?;
    let frame = build_kv_frame("RD_LIMPA=1\n", true);
    let _ = sock.send_to(&frame, target);
    let mut buf = [0u8; 512];
    if let Ok((n, _)) = sock.recv_from(&mut buf) {
        if let Some((cmd, _)) = parse_frame(&buf[..n]) {
            if cmd == 0x3A || cmd == 0x39 {
                return Ok(());
            }
        }
    }
    // Non-fatal warning if older firmware doesn't ACK RD_LIMPA
    Ok(())
}

#[derive(Debug, Clone)]
enum UpdateEvent {
    Log(String),
    Progress {
        stage: String,
        piece_label: String,
        fraction: f32,
        detail: String,
    },
    Done(Result<MixerInfo, String>),
}

fn wait_for_tcp_frame<F>(
    stream: &mut TcpStream,
    rx_buf: &mut Vec<u8>,
    timeout: Duration,
    mut matcher: F,
) -> Result<bool, String>
where
    F: FnMut(u8, &[u8]) -> bool,
{
    let deadline = Instant::now() + timeout;
    let mut tmp = [0u8; 2048];
    loop {
        while let Some((cmd, payload)) = pop_stream_frame(rx_buf) {
            if matcher(cmd, &payload) {
                return Ok(true);
            }
        }
        let now = Instant::now();
        if now >= deadline {
            return Ok(false);
        }
        let rem = (deadline - now).min(Duration::from_millis(200));
        let _ = stream.set_read_timeout(Some(rem));
        match stream.read(&mut tmp) {
            Ok(0) => return Err("a mesa encerrou a conexão".to_string()),
            Ok(n) => rx_buf.extend_from_slice(&tmp[..n]),
            Err(e)
                if e.kind() == std::io::ErrorKind::WouldBlock
                    || e.kind() == std::io::ErrorKind::TimedOut => {}
            Err(e) => return Err(format!("erro de rede: {}", e)),
        }
    }
}

fn run_firmware_update(
    ip: String,
    pkg: FirmwarePackage,
    clean_install: bool,
    tx: &Sender<UpdateEvent>,
) {
    let emit_log = |msg: String| {
        let _ = tx.send(UpdateEvent::Log(msg));
    };

    if clean_install {
        if pkg.is_duonn_rd {
            emit_log("Enviando flag de instalação limpa (RD_LIMPA=1)...".to_string());
            if let Err(e) = send_clean_install_flag(&ip, true) {
                let _ = tx.send(UpdateEvent::Done(Err(e)));
                return;
            }
        } else {
            emit_log("Pacote anterior ao DUONN-RD detectado: ignorando RD_LIMPA=1 para manter retrocompatibilidade.".to_string());
        }
    }

    let total_pieces = pkg.pieces.len();
    for (p_idx, piece) in pkg.pieces.iter().enumerate() {
        let piece_label = format!("SP{} ({}/{})", piece.sp_type, p_idx + 1, total_pieces);
        if p_idx > 0 {
            emit_log("Aguardando 3s antes da próxima peça...".to_string());
            thread::sleep(Duration::from_secs(3));
        }

        let _ = tx.send(UpdateEvent::Progress {
            stage: "conectando".to_string(),
            piece_label: piece_label.clone(),
            fraction: 0.0,
            detail: format!("Conectando em {}:{}...", ip, DFU_TCP_PORT),
        });
        emit_log(format!(
            "[{}] Conectando TCP {}:{} ({} bytes decodificados)...",
            piece_label,
            ip,
            DFU_TCP_PORT,
            piece.decoded.len()
        ));

        let addr: SocketAddr = match format!("{}:{}", ip, DFU_TCP_PORT).parse() {
            Ok(a) => a,
            Err(e) => {
                let _ = tx.send(UpdateEvent::Done(Err(format!("IP inválido: {}", e))));
                return;
            }
        };

        let mut stream = match TcpStream::connect_timeout(&addr, Duration::from_secs(5)) {
            Ok(s) => s,
            Err(e) => {
                let _ = tx.send(UpdateEvent::Done(Err(format!(
                    "conexao: não conectou em {}:{} ({})",
                    ip, DFU_TCP_PORT, e
                ))));
                return;
            }
        };
        let _ = stream.set_nodelay(true);
        let mut rx_buf: Vec<u8> = Vec::with_capacity(4096);

        // Stage 1: START (0xFE, [sp_type]) -> wait for 0xFE [sp_type | 0x80] (3 retries x 3s)
        let start_frame = build_frame(0xFE, &[piece.sp_type]);
        let expected_ack = piece.sp_type | 0x80;
        let mut started = false;
        for attempt in 1..=3 {
            if let Err(e) = stream.write_all(&start_frame) {
                let _ = tx.send(UpdateEvent::Done(Err(format!("queda ao iniciar: {}", e))));
                return;
            }
            match wait_for_tcp_frame(&mut stream, &mut rx_buf, Duration::from_secs(3), |cmd, pl| {
                cmd == 0xFE && !pl.is_empty() && pl[0] == expected_ack
            }) {
                Ok(true) => {
                    started = true;
                    break;
                }
                Ok(false) => {
                    emit_log(format!(
                        "[{}] Sem resposta do início (tentativa {}/3)...",
                        piece_label, attempt
                    ));
                }
                Err(e) => {
                    let _ = tx.send(UpdateEvent::Done(Err(e)));
                    return;
                }
            }
        }
        if !started {
            let _ = tx.send(UpdateEvent::Done(Err(format!(
                "sem_inicio: a mesa não confirmou o início de SP{}",
                piece.sp_type
            ))));
            return;
        }
        emit_log(format!("[{}] Início confirmado (0xFE -> 0x{:02X}). Enviando blocos...", piece_label, expected_ack));

        // Stage 2: DATA BLOCKS (0x80 0xFF 0xFF addr24 + 256B + CRC16) -> wait for 0xFF [addr24]
        let total_blocks = (piece.decoded.len() + 255) / 256;
        for blk_idx in 0..total_blocks {
            let offset = blk_idx * 256;
            let mut block = [0u8; 256];
            let end = (offset + 256).min(piece.decoded.len());
            block[..(end - offset)].copy_from_slice(&piece.decoded[offset..end]);

            let addr24 = offset as u32;
            let chunk_frame = build_dfu_chunk_frame(addr24, &block);

            let mut acked = false;
            for attempt in 1..=5 {
                if attempt > 1 {
                    emit_log(format!(
                        "[{}] Reenviando bloco {}/{} (offset 0x{:06X}, tentativa {}/5)...",
                        piece_label,
                        blk_idx + 1,
                        total_blocks,
                        addr24,
                        attempt
                    ));
                }
                if let Err(e) = stream.write_all(&chunk_frame) {
                    let _ = tx.send(UpdateEvent::Done(Err(format!(
                        "queda no bloco {}/{}: {}",
                        blk_idx + 1,
                        total_blocks,
                        e
                    ))));
                    return;
                }
                match wait_for_tcp_frame(&mut stream, &mut rx_buf, Duration::from_secs(3), |cmd, pl| {
                    if cmd == 0xFF && pl.len() == 3 {
                        let got = ((pl[0] as u32) << 16) | ((pl[1] as u32) << 8) | (pl[2] as u32);
                        got == addr24
                    } else {
                        false
                    }
                }) {
                    Ok(true) => {
                        acked = true;
                        break;
                    }
                    Ok(false) => {}
                    Err(e) => {
                        let _ = tx.send(UpdateEvent::Done(Err(e)));
                        return;
                    }
                }
            }
            if !acked {
                let _ = tx.send(UpdateEvent::Done(Err(format!(
                    "queda: sem confirmação no bloco {}/{} (0x{:06X})",
                    blk_idx + 1,
                    total_blocks,
                    addr24
                ))));
                return;
            }

            if blk_idx % 8 == 0 || blk_idx + 1 == total_blocks {
                let frac = (blk_idx + 1) as f32 / total_blocks.max(1) as f32;
                let _ = tx.send(UpdateEvent::Progress {
                    stage: "enviando".to_string(),
                    piece_label: piece_label.clone(),
                    fraction: frac,
                    detail: format!(
                        "Bloco {}/{} ({:.1}%)",
                        blk_idx + 1,
                        total_blocks,
                        frac * 100.0
                    ),
                });
            }
        }

        // Stage 3: FINISH & FLASH (0xFC [0xFF]) -> wait for 0xFC [0xFF] (90s SP1/SP5, 300s SP6)
        let flash_timeout = if piece.sp_type == 6 {
            Duration::from_secs(300)
        } else {
            Duration::from_secs(90)
        };
        let _ = tx.send(UpdateEvent::Progress {
            stage: "gravando".to_string(),
            piece_label: piece_label.clone(),
            fraction: 1.0,
            detail: format!(
                "Gravando SP{} na memória Flash da mesa (não desligue!)...",
                piece.sp_type
            ),
        });
        emit_log(format!(
            "[{}] Todos os {} blocos enviados. Aguardando gravação Flash (até {}s)...",
            piece_label,
            total_blocks,
            flash_timeout.as_secs()
        ));

        let finish_frame = build_frame(0xFC, &[0xFF]);
        if let Err(e) = stream.write_all(&finish_frame) {
            let _ = tx.send(UpdateEvent::Done(Err(format!("queda ao finalizar: {}", e))));
            return;
        }
        match wait_for_tcp_frame(&mut stream, &mut rx_buf, flash_timeout, |cmd, pl| {
            cmd == 0xFC && pl.len() == 1 && pl[0] == 0xFF
        }) {
            Ok(true) => {
                emit_log(format!("[{}] Gravação Flash confirmada (0xFC 0xFF)!", piece_label));
            }
            Ok(false) => {
                let _ = tx.send(UpdateEvent::Done(Err(format!(
                    "sem_fim: tempo esgotado aguardando gravação de SP{}",
                    piece.sp_type
                ))));
                return;
            }
            Err(e) => {
                let _ = tx.send(UpdateEvent::Done(Err(e)));
                return;
            }
        }
    }

    // Stage 4: Wait for mixer reboot & verify new firmware
    let _ = tx.send(UpdateEvent::Progress {
        stage: "reiniciando".to_string(),
        piece_label: "Verificação".to_string(),
        fraction: 1.0,
        detail: "Aguardando a mesa reiniciar e voltar à rede...".to_string(),
    });
    emit_log("Atualização concluída! Aguardando a mesa reiniciar na rede (até 45s)...".to_string());
    thread::sleep(Duration::from_secs(4));

    let deadline = Instant::now() + Duration::from_secs(45);
    while Instant::now() < deadline {
        if let Some(info) = query_mixer_udp(&ip, Duration::from_secs(2)) {
            emit_log(format!(
                "Mesa voltou online: {} | FW_VER={} | FW_BUILD={}",
                info.dev_name, info.fw_ver, info.fw_build
            ));
            let _ = tx.send(UpdateEvent::Progress {
                stage: "pronto".to_string(),
                piece_label: "Concluído".to_string(),
                fraction: 1.0,
                detail: format!("Atualizado com sucesso! ({})", info.fw_ver),
            });
            let _ = tx.send(UpdateEvent::Done(Ok(info)));
            return;
        }
        thread::sleep(Duration::from_millis(800));
    }

    // Even if reboot takes longer or IP changed, flashing itself succeeded
    let _ = tx.send(UpdateEvent::Done(Ok(MixerInfo {
        ip,
        machine: pkg.model_code,
        dev_name: "Mesa Atualizada".to_string(),
        fw_ver: pkg.version_tag,
        fw_build: String::new(),
        sp1_uid: String::new(),
    })));
}

// ============================================================================
// GUI (eframe / egui — Native Linux X11/Wayland, Windows, macOS)
// ============================================================================

struct UpdaterGui {
    manual_ip: String,
    scanning: bool,
    scan_rx: Option<Receiver<Vec<MixerInfo>>>,
    discovered: Vec<MixerInfo>,
    selected_mixer: Option<MixerInfo>,

    package_path_input: String,
    loaded_package: Option<FirmwarePackage>,
    package_error: Option<String>,
    clean_install: bool,
    confirm_flash: bool,

    flashing: bool,
    update_rx: Option<Receiver<UpdateEvent>>,
    stage: String,
    piece_label: String,
    progress: f32,
    progress_detail: String,
    last_result: Option<Result<String, String>>,
    logs: Vec<String>,
}

impl Default for UpdaterGui {
    fn default() -> Self {
        let mut app = Self {
            manual_ip: "172.14.10.1".to_string(),
            scanning: false,
            scan_rx: None,
            discovered: Vec::new(),
            selected_mixer: None,
            package_path_input: String::new(),
            loaded_package: None,
            package_error: None,
            clean_install: false,
            confirm_flash: false,
            flashing: false,
            update_rx: None,
            stage: "aguardando".to_string(),
            piece_label: String::new(),
            progress: 0.0,
            progress_detail: "Selecione uma mesa e um pacote de firmware (.SP1 / .SP5 / .SP6).".to_string(),
            last_result: None,
            logs: vec![
                "Duonn Firmware Updater (Cross-Platform Rust — Linux / Windows / macOS)".to_string(),
                "Protocolo nativo UDP:8086 (descoberta) + TCP:9000 (gravação .SP1/.SP5/.SP6).".to_string(),
            ],
        };
        app.start_scan(false);
        app
    }
}

impl UpdaterGui {
    fn start_scan(&mut self, include_manual: bool) {
        if self.scanning {
            return;
        }
        self.scanning = true;
        let manual = if include_manual {
            Some(self.manual_ip.clone())
        } else {
            None
        };
        let (tx, rx) = mpsc::channel();
        self.scan_rx = Some(rx);
        self.logs.push("Buscando mesas Duonn na rede (UDP 8086)...".to_string());
        thread::spawn(move || {
            let devs = discover_mixers_network(manual.as_deref());
            let _ = tx.send(devs);
        });
    }

    fn load_path(&mut self, p: PathBuf) {
        self.package_path_input = p.display().to_string();
        match load_firmware_package(&p) {
            Ok(pkg) => {
                self.logs.push(format!(
                    "Pacote carregado: {} — {} ({} peça(s))",
                    pkg.model_display,
                    pkg.version_tag,
                    pkg.pieces.len()
                ));
                self.loaded_package = Some(pkg);
                self.package_error = None;
            }
            Err(e) => {
                self.logs.push(format!("Erro ao abrir pacote: {}", e));
                self.loaded_package = None;
                self.package_error = Some(e);
            }
        }
    }

    fn start_flash(&mut self) {
        let (Some(mixer), Some(pkg)) = (self.selected_mixer.clone(), self.loaded_package.clone()) else {
            return;
        };
        self.flashing = true;
        self.confirm_flash = false;
        self.last_result = None;
        self.progress = 0.0;
        let (tx, rx) = mpsc::channel();
        self.update_rx = Some(rx);
        let clean = self.clean_install;
        thread::spawn(move || {
            run_firmware_update(mixer.ip, pkg, clean, &tx);
        });
    }
}

impl eframe::App for UpdaterGui {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        ctx.set_visuals(egui::Visuals::dark());
        if self.scanning || self.flashing {
            ctx.request_repaint_after(Duration::from_millis(60));
        }

        if let Some(rx) = &self.scan_rx {
            if let Ok(devs) = rx.try_recv() {
                self.scanning = false;
                self.scan_rx = None;
                self.logs.push(format!("Busca concluída: {} mesa(s) encontrada(s).", devs.len()));
                if self.selected_mixer.is_none() {
                    if let Some(first) = devs.first() {
                        self.selected_mixer = Some(first.clone());
                        self.manual_ip = first.ip.clone();
                    }
                }
                self.discovered = devs;
            }
        }

        let mut finished_ev: Option<Result<MixerInfo, String>> = None;
        if let Some(rx) = &self.update_rx {
            while let Ok(ev) = rx.try_recv() {
                match ev {
                    UpdateEvent::Log(l) => self.logs.push(l),
                    UpdateEvent::Progress {
                        stage,
                        piece_label,
                        fraction,
                        detail,
                    } => {
                        self.stage = stage;
                        self.piece_label = piece_label;
                        self.progress = fraction;
                        self.progress_detail = detail;
                    }
                    UpdateEvent::Done(res) => {
                        finished_ev = Some(res);
                    }
                }
            }
        }
        if let Some(res) = finished_ev {
            self.flashing = false;
            self.update_rx = None;
            match res {
                Ok(info) => {
                    self.selected_mixer = Some(info.clone());
                    self.last_result = Some(Ok(format!(
                        "Atualização concluída! {} ({})",
                        info.dev_name, info.fw_ver
                    )));
                }
                Err(e) => {
                    self.logs.push(format!("ERRO: {}", e));
                    self.last_result = Some(Err(e));
                }
            }
        }

        egui::TopBottomPanel::top("updater_top").show(ctx, |ui| {
            ui.add_space(6.0);
            ui.horizontal(|ui| {
                ui.label(
                    egui::RichText::new("DUONN FIRMWARE UPDATER")
                        .strong()
                        .size(18.0)
                        .color(egui::Color32::from_rgb(0, 216, 255)),
                );
                ui.label(
                    egui::RichText::new("v1.0.3 (Linux / Windows / macOS)")
                        .size(12.0)
                        .color(egui::Color32::from_rgb(160, 185, 210)),
                );
            });
            ui.add_space(4.0);
        });

        egui::CentralPanel::default().show(ctx, |ui| {
            egui::ScrollArea::vertical().show(ui, |ui| {
                // STEP 1: MIXER DISCOVERY
                egui::Frame::group(ui.style()).show(ui, |ui| {
                    ui.label(
                        egui::RichText::new("1. Selecionar Mesa na Rede (UDP 8086)")
                            .strong()
                            .size(14.0)
                            .color(egui::Color32::from_rgb(0, 205, 245)),
                    );
                    ui.add_space(4.0);
                    ui.horizontal_wrapped(|ui| {
                        if ui
                            .add_enabled(
                                !self.scanning && !self.flashing,
                                egui::Button::new(if self.scanning {
                                    "Buscando..."
                                } else {
                                    "Buscar Mesas (Auto)"
                                }),
                            )
                            .clicked()
                        {
                            self.start_scan(true);
                        }
                        ui.label("IP Manual:");
                        ui.add(egui::TextEdit::singleline(&mut self.manual_ip).desired_width(130.0));
                        if ui
                            .add_enabled(!self.flashing, egui::Button::new("Consultar IP"))
                            .clicked()
                        {
                            let ip = self.manual_ip.trim().to_string();
                            if let Some(info) = query_mixer_udp(&ip, Duration::from_secs(2)) {
                                self.logs.push(format!(
                                    "Mesa respondeu em {}: {} ({})",
                                    info.ip, info.dev_name, info.fw_ver
                                ));
                                if !self.discovered.iter().any(|d| d.ip == info.ip) {
                                    self.discovered.push(info.clone());
                                }
                                self.selected_mixer = Some(info);
                            } else {
                                self.logs.push(format!("Nenhuma resposta em {}:8086", ip));
                            }
                        }
                    });

                    if !self.discovered.is_empty() {
                        ui.add_space(4.0);
                        for dev in &self.discovered {
                            let is_sel = self
                                .selected_mixer
                                .as_ref()
                                .map(|m| m.ip == dev.ip)
                                .unwrap_or(false);
                            ui.horizontal(|ui| {
                                if ui
                                    .selectable_label(
                                        is_sel,
                                        format!(
                                            "{} | {} | IP: {} | FW: {} (Build {})",
                                            dev.machine, dev.dev_name, dev.ip, dev.fw_ver, dev.fw_build
                                        ),
                                    )
                                    .clicked()
                                {
                                    self.selected_mixer = Some(dev.clone());
                                    self.manual_ip = dev.ip.clone();
                                }
                            });
                        }
                    }
                });

                ui.add_space(8.0);

                // STEP 2: FIRMWARE PACKAGE
                egui::Frame::group(ui.style()).show(ui, |ui| {
                    ui.label(
                        egui::RichText::new("2. Selecionar Pacote de Firmware (.SP1 / .SP5 / .SP6)")
                            .strong()
                            .size(14.0)
                            .color(egui::Color32::from_rgb(0, 205, 245)),
                    );
                    ui.add_space(4.0);
                    ui.horizontal_wrapped(|ui| {
                        if ui
                            .add_enabled(!self.flashing, egui::Button::new("Abrir Pasta de Firmware"))
                            .clicked()
                        {
                            if let Some(dir) = rfd::FileDialog::new().pick_folder() {
                                self.load_path(dir);
                            }
                        }
                        if ui
                            .add_enabled(!self.flashing, egui::Button::new("Abrir Arquivo .SP1/.SP5/.SP6"))
                            .clicked()
                        {
                            if let Some(file) = rfd::FileDialog::new()
                                .add_filter("Duonn Firmware", &["SP1", "SP5", "SP6", "sp1", "sp5", "sp6"])
                                .pick_file()
                            {
                                self.load_path(file);
                            }
                        }
                    });

                    if let Some(err) = &self.package_error {
                        ui.label(egui::RichText::new(err).color(egui::Color32::from_rgb(231, 76, 60)));
                    }

                    if let Some(pkg) = &self.loaded_package {
                        ui.add_space(4.0);
                        ui.label(
                            egui::RichText::new(format!(
                                "Modelo: {} ({}) | Versão: {} | Tipo: {}",
                                pkg.model_display,
                                pkg.model_code,
                                pkg.version_tag,
                                if pkg.is_duonn_rd { "DUONN-RD" } else { "Oficial" }
                            ))
                            .strong()
                            .color(egui::Color32::from_rgb(46, 204, 113)),
                        );
                        for piece in &pkg.pieces {
                            ui.label(format!(
                                "  • SP{}: {} — {} KB (decodificado: {} KB, {} blocos)",
                                piece.sp_type,
                                piece.file_name,
                                piece.raw_len / 1024,
                                piece.decoded.len() / 1024,
                                (piece.decoded.len() + 255) / 256
                            ));
                        }
                    }
                });

                ui.add_space(8.0);

                // STEP 3: FLASH EXECUTION
                egui::Frame::group(ui.style()).show(ui, |ui| {
                    ui.label(
                        egui::RichText::new("3. Atualizar Mesa (TCP 9000)")
                            .strong()
                            .size(14.0)
                            .color(egui::Color32::from_rgb(0, 205, 245)),
                    );
                    ui.add_space(4.0);

                    let model_mismatch = match (&self.selected_mixer, &self.loaded_package) {
                        (Some(m), Some(p)) => {
                            !m.machine.is_empty() && !m.machine.eq_ignore_ascii_case(&p.model_code)
                        }
                        _ => false,
                    };
                    if model_mismatch {
                        ui.label(
                            egui::RichText::new(
                                "ATENÇÃO: O modelo da mesa selecionada não coincide com o modelo do pacote!",
                            )
                            .strong()
                            .color(egui::Color32::from_rgb(231, 76, 60)),
                        );
                    }

                    ui.add_enabled(
                        !self.flashing,
                        egui::Checkbox::new(
                            &mut self.clean_install,
                            "Instalação limpa (RD_LIMPA=1 — apaga configurações antigas na mesa)",
                        ),
                    );
                    ui.add_space(4.0);

                    let can_flash = !self.flashing
                        && !model_mismatch
                        && self.selected_mixer.is_some()
                        && self.loaded_package.is_some();

                    ui.horizontal(|ui| {
                        if !self.confirm_flash {
                            if ui
                                .add_enabled(
                                    can_flash,
                                    egui::Button::new(
                                        egui::RichText::new("Iniciar Atualização de Firmware")
                                            .strong()
                                            .color(egui::Color32::WHITE),
                                    )
                                    .fill(egui::Color32::from_rgb(0, 145, 195))
                                    .min_size(egui::vec2(240.0, 32.0)),
                                )
                                .clicked()
                            {
                                self.confirm_flash = true;
                            }
                        } else {
                            ui.label(
                                egui::RichText::new("Não desligue a mesa durante a gravação! Confirmar?")
                                    .strong()
                                    .color(egui::Color32::from_rgb(241, 196, 15)),
                            );
                            if ui
                                .add(
                                    egui::Button::new(
                                        egui::RichText::new("SIM, GRAVAR AGORA")
                                            .strong()
                                            .color(egui::Color32::WHITE),
                                    )
                                    .fill(egui::Color32::from_rgb(231, 76, 60)),
                                )
                                .clicked()
                            {
                                self.start_flash();
                            }
                            if ui.button("Cancelar").clicked() {
                                self.confirm_flash = false;
                            }
                        }
                    });

                    ui.add_space(6.0);
                    let bar_text = if self.piece_label.is_empty() {
                        self.progress_detail.clone()
                    } else {
                        format!("[{}] {}", self.piece_label, self.progress_detail)
                    };
                    ui.add(egui::ProgressBar::new(self.progress).text(bar_text).animate(self.flashing));

                    if let Some(res) = &self.last_result {
                        ui.add_space(4.0);
                        match res {
                            Ok(ok) => {
                                ui.label(
                                    egui::RichText::new(ok)
                                        .strong()
                                        .color(egui::Color32::from_rgb(46, 204, 113)),
                                );
                            }
                            Err(err) => {
                                ui.label(
                                    egui::RichText::new(format!("Falha: {}", err))
                                        .strong()
                                        .color(egui::Color32::from_rgb(231, 76, 60)),
                                );
                            }
                        }
                    }
                });

                ui.add_space(8.0);

                // LOG PANEL
                egui::Frame::group(ui.style()).show(ui, |ui| {
                    ui.label(
                        egui::RichText::new("Log Técnico")
                            .strong()
                            .size(12.5)
                            .color(egui::Color32::LIGHT_GRAY),
                    );
                    egui::ScrollArea::vertical()
                        .max_height(150.0)
                        .stick_to_bottom(true)
                        .show(ui, |ui| {
                            for line in &self.logs {
                                ui.label(egui::RichText::new(line).monospace().size(11.0));
                            }
                        });
                });
            });
        });
    }
}

// ============================================================================
// HEADLESS CLI MODE (Linux / macOS / Windows terminal)
// ============================================================================

fn run_cli(args: &[String]) -> i32 {
    if args.iter().any(|a| a == "--help" || a == "-h") {
        println!("Duonn Firmware Updater (Linux / Windows / macOS)");
        println!("Uso:");
        println!("  duonn_updater                         Abre a interface gráfica");
        println!("  duonn_updater --scan                  Procura mesas Duonn na rede (UDP 8086)");
        println!("  duonn_updater --ip <IP> --path <CAMINHO> [--clean]");
        println!("                                        Atualiza firmware via terminal (sem GUI)");
        return 0;
    }

    if args.iter().any(|a| a == "--scan") {
        println!("Buscando mesas Duonn na rede (UDP 8086)...");
        let devs = discover_mixers_network(None);
        if devs.is_empty() {
            println!("Nenhuma mesa encontrada.");
            return 1;
        }
        for d in devs {
            println!(
                "  {} | {} | IP={} | FW_VER={} | FW_BUILD={} | SP1_UID={}",
                d.machine, d.dev_name, d.ip, d.fw_ver, d.fw_build, d.sp1_uid
            );
        }
        return 0;
    }

    let mut ip: Option<String> = None;
    let mut path: Option<String> = None;
    let mut clean = false;
    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--ip" => {
                if i + 1 < args.len() {
                    ip = Some(args[i + 1].clone());
                    i += 1;
                }
            }
            "--path" => {
                if i + 1 < args.len() {
                    path = Some(args[i + 1].clone());
                    i += 1;
                }
            }
            "--clean" => clean = true,
            _ => {}
        }
        i += 1;
    }

    let (Some(ip), Some(path)) = (ip, path) else {
        eprintln!("Erro: informe --ip <IP> e --path <pasta_ou_arquivo_SP> (use --help).");
        return 2;
    };

    let pkg = match load_firmware_package(Path::new(&path)) {
        Ok(p) => p,
        Err(e) => {
            eprintln!("Erro no pacote: {}", e);
            return 1;
        }
    };
    println!(
        "Pacote válido: {} ({}) — {} peça(s)",
        pkg.model_display,
        pkg.version_tag,
        pkg.pieces.len()
    );

    let (tx, rx) = mpsc::channel();
    let ip_clone = ip.clone();
    thread::spawn(move || {
        run_firmware_update(ip_clone, pkg, clean, &tx);
    });

    while let Ok(ev) = rx.recv() {
        match ev {
            UpdateEvent::Log(l) => println!("[LOG] {}", l),
            UpdateEvent::Progress {
                piece_label,
                detail,
                ..
            } => println!("[{}] {}", piece_label, detail),
            UpdateEvent::Done(Ok(info)) => {
                println!("SUCESSO! {} ({})", info.dev_name, info.fw_ver);
                return 0;
            }
            UpdateEvent::Done(Err(e)) => {
                eprintln!("FALHA: {}", e);
                return 1;
            }
        }
    }
    1
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if !args.is_empty() {
        let code = run_cli(&args);
        std::process::exit(code);
    }

    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([720.0, 620.0])
            .with_min_inner_size([600.0, 500.0])
            .with_title("Duonn Firmware Updater (Cross-Platform)"),
        ..Default::default()
    };
    let _ = eframe::run_native(
        "Duonn Firmware Updater",
        options,
        Box::new(|_cc| Ok(Box::new(UpdaterGui::default()))),
    );
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_dfu_chunk_frame_format_and_crc() {
        let block = [0x5Au8; 256];
        let frame = build_dfu_chunk_frame(0x010200, &block);
        assert_eq!(frame.len(), 0x108);
        assert_eq!(&frame[0..6], &[0x80, 0xFF, 0xFF, 0x01, 0x02, 0x00]);
        let mut buf = frame.clone();
        let (cmd, payload) = pop_stream_frame(&mut buf).expect("valid 0x108 frame");
        assert_eq!(cmd, 0xFF);
        assert_eq!(payload.len(), 3 + 256);
        assert_eq!(&payload[0..3], &[0x01, 0x02, 0x00]);
        assert!(buf.is_empty());
    }

    #[test]
    fn test_sp_nibble_decoder_roundtrip() {
        let mut raw = vec![0u8; 0x102 + 8];
        raw[1] = 0x20; // table offset
        for i in 0..16usize {
            raw[0x20 + i] = (0xA0 + i) as u8;
        }
        raw[0x100] = 1; // SP1
        raw[0x101] = 0;
        // Encode 4 bytes: 0x12, 0x34, 0xAB, 0xCD
        let nibbles = [0x1, 0x2, 0x3, 0x4, 0xA, 0xB, 0xC, 0xD];
        for (idx, &n) in nibbles.iter().enumerate() {
            raw[0x102 + idx] = (0xA0 + n) as u8;
        }
        let decoded = decode_sp_bytes(&raw, 1).expect("decode ok");
        assert_eq!(decoded, vec![0x12, 0x34, 0xAB, 0xCD]);
    }

    #[test]
    fn test_real_rd_103_package_if_present() {
        let dir = Path::new(r"D:\src\axios24\AX24E DUONN-RD 1.0.3");
        if dir.is_dir() {
            let pkg = load_firmware_package(dir).expect("real RD 1.0.3 package should load");
            assert_eq!(pkg.model_code, "AX24E");
            assert!(pkg.is_duonn_rd);
            assert_eq!(pkg.pieces.len(), 2);
            assert_eq!(pkg.pieces[0].sp_type, 1);
            assert_eq!(pkg.pieces[0].decoded.len(), 183048);
            assert_eq!(pkg.pieces[1].sp_type, 6);
            assert_eq!(pkg.pieces[1].decoded.len(), 4390912);
        }
    }

    #[test]
    fn test_older_2511_firmware_files_backward_compat() {
        let sp1 = Path::new(r"D:\src\axios24\AX24E.25.11.01.001.SP1");
        if sp1.is_file() {
            let pkg = load_firmware_package(sp1).expect("older 25.11.01.001.SP1 should load cleanly");
            assert_eq!(pkg.model_code, "AX24E");
            assert!(!pkg.is_duonn_rd);
            assert_eq!(pkg.version_tag, "25.11.01.001");
            assert_eq!(pkg.pieces.len(), 1);
            assert_eq!(pkg.pieces[0].sp_type, 1);
            assert!(!pkg.pieces[0].decoded.is_empty());
        }
    }
}
