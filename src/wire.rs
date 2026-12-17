//! Shared Axios wire framing for desktop, emulator and monitor server.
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

