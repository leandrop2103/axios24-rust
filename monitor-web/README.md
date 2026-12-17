# Monitor browser client

These assets are embedded in the Rust server. See ../monitor-bridge/README.md for building and running it. Do not use a plain static HTTP server for live control: /api/state, /api/send and the local administration endpoints are provided by Rust.

Opening without ?live=1 is a disconnected demonstration. In live mode, the assigned AUX comes from the authenticated server session. Channel names and dB values update from hardware; unavailable data disables controls. The own channel is an input pinned for quick adjustment, not another AUX. Each active musician access can be selected to recover its existing link and QR code.

The client does not queue/replay volume changes across a network interruption. Mobile styles provide rectangular fader caps and larger text/touch controls. The original MIT QR generator is bundled locally; no credential is sent to an external QR service.
