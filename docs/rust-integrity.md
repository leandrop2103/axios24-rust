# Rust integrity corrections

This change prevents writing controls to an unintended channel/output and preserves complete scene data across import, export and restart.

- Confirm device replies and recognized firmware before live writes; filter UDP peers.
- Keep imported scenes offline; block physical Recall Safe until it can preserve protected parameters.
- Constrain output copies to their destination and reject unsupported DCA/FX controls.
- Validate scene length, CRC, JSON schema, duplicate registers and complete coverage.
- Preserve unknown firmware registers and metadata with per-slot scene sidecars.
- Keep invalid preset files intact and report backup/write failures.
- Reject stale/silent notch and Auto-Gain measurements; accept valid 0 dB VU samples.
- Apply AutoMix only to the local multitrack DSP and label that scope explicitly.
- Remove the fixed alternate unlock PIN in Rust.

The regression tests cover the corrected behavior. Physical monitor testing on AXIOS24E 25.11.01.001 does not validate every desktop DSP/scene operation or provide acoustic certification. Android and C++ are unchanged. The updater keeps the original project's release repository.

When transferring a preset bank, include its preset.scene01.scn through preset.scene16.scn sidecars to preserve newer firmware data that the UI does not interpret.
