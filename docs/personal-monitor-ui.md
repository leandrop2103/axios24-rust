# Personal monitor desktop UI

Depends on the Rust integrity corrections. Knob labels, DCA/MUTE rows and PRE/POST buttons gain spacing; fader caps stay inside their track at both extremes.

The personal monitor uses channel banks, clearer dB readings and a pinned own channel. Fine adjustments and pause/resume affect the assigned AUX send, not global mute. The existing local screen lock is not a multiuser authorization system. This patch does not change the updater or add the web server.

Validation includes fader geometry at different heights and a regression test asserting that pause/resume modifies only the assigned AUX send and restores its previous value.
