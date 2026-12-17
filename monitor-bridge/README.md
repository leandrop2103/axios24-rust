# Personal monitor web server

Standalone Rust server with embedded HTML/CSS/JavaScript and local QR generation. No Node or Python runtime is required for normal operation. The local operator assigns AUX1–AUX8 and an own channel to each musician; their browser can read and write only that AUX's sends.

## Run

Use the actual IPv4 addresses of the computer and mixer; these are examples:

```
axios24-monitor --lan 192.168.1.10 --mixer 192.168.1.100:8086
```

Open http://127.0.0.1:8768/admin.html on the server computer. Without --lan, only loopback is served. Physical mode requires --mixer explicitly. Create/select a musician to display the same link and QR again. Musicians join the same LAN/Wi-Fi. The program does not install files on the mixer or modify firewall rules.

## Build and test

```
cargo test --locked --manifest-path monitor-bridge/Cargo.toml
cargo build --locked --release --manifest-path monitor-bridge/Cargo.toml
python monitor-bridge/tests/http_contract.py --binary monitor-bridge/target/release/axios24-monitor
```

On Windows append .exe. Python is used only for black-box tests. Simulation is explicit: `axios24-monitor --simulate --port 8770`; it never sends packets to hardware and is labelled in the UI.

## Behavior and limits

- Sessions are checked for every read/write. Admin and invite recovery require loopback; credentials are not exposed in general session listings.
- Links are bearer credentials, expire within eight hours and remain in memory. Normal restart invalidates them. The optional stdin import is for a trusted local handoff; there is no HTTP import route.
- Reads and writes share one UDP socket. Live writes require recent replies, recognized hardware and readback confirmation, preserving PRE/POST flags.
- Concurrent writes are rejected without a queue. No automatic retry of writes after timeout.
- Controls cover CH1–24 and DIGI L/R sends to AUX1–AUX8. No phantom, scenes, MAIN or routing controls are exposed to musicians.
- Channel names are queried read-only; empty names fall back to channel numbers. UI updates use textContent rather than HTML.
- HTTP is intended for a trusted private network. This server's authorization cannot prevent another program on the LAN from using the mixer protocol directly.
- FX, stereo monitor pairs, persistent sessions and other hardware variants remain outside this contribution.

Validation on AXIOS24E firmware AX24E 25.11.01.001 included a temporary change and confirmed restoration of one send per AUX; all 208 send levels finished unchanged. Hardware replied to all 26 name queries with empty names; custom-name display/search is covered in simulation but custom names on hardware still need confirmation. iPhone 13 monitoring and reconnection were also tested by the contributor; this is not acoustic certification or validation of every desktop function.

QR library: qrcode-generator 2.0.4, MIT. License, upstream and integrity are documented in monitor-web/vendor.
