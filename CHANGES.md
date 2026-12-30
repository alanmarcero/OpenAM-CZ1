# Changelog

## 1.0.4

- Added top-level MIDI Learn and MIDI Unlearn items to every parameter right-click menu (including envelope node and Analog Unison group menus), an in-editor MIDI Learn banner (Esc or click to cancel), and active MIDI Learn status in the hover info bar.
- Ignored MIDI Channel Mode Messages (CC 120-127) during MIDI Learn, skipped Bank Select (CC 0/32) and Sustain (CC 64) when consumed by MIDI Learn or CC mapping, and synced learned Analog Unison CCs live per chunk and on the fascia strip.

## v1.0.3

- Switched Windows builds to `ClangCL` (`/O2 /clang:-O3`), added `uPD7810` direct fast-memory pointers across all 6 MCUs, parallelized active multi-board hardware blocks via `MultiBoardPool`, and gated per-block parameter synchronization on dirty flags to eliminate audio-thread lock contention.

## v1.0.2

- Added a version readout (`v1.0.2`) to the bottom-right corner of the hover info bar, clear of parameter hover text and the window resize grip.

## v1.0.1

- Expanded polyphony from `8` to `24` dual-line voices (`48` oscillators) across both engines:
  - **Standalone PD Engine**: Scaled from `2` to `6` sample-accurate `uPD933` ASIC cores (`24` voices) with unchanged single-voice loudness, stereo chip spread, and idle-chip gating.
  - **Hardware ROM Mode**: Stacked `3` `Cz1Board` instances (`3 x 8 = 24` voices) with mirrored ROM/cartridge/patch/SysEx/controller state, note-ownership routing, Solo mode pinned to Board 0, and demand-gated secondary boards that sleep when silent.
- Updated Extended Settings polyphony limit (max/default `24`) and expanded the Phase Distortion Scope meter to a 3x8 `24 VOX` polyphonic activity display.
- Fixed Windows CI packaging and `pluginval` steps to target `Release\VST3\OpenAM-CZ1.vst3` explicitly, assert non-empty VST3 and Standalone binaries, and fail on non-zero `pluginval` exit codes.

## v1.0.0

- Initial release of **OpenAM-CZ1** (VST3, AU, CLAP, and Standalone).
- Cycle-accurate **uPD7810** microprocessor core + dual **uPD933** 8-voice Phase Distortion ASIC cores (`16` oscillators @ `40 kHz`) + `HD44780` 16x2 backlit LCD + `RC-10` / `RC-30` cartridge slot emulation.
- Complete zero-ROM **Standalone 16-Oscillator Phase Distortion Engine** with 6x 8-stage `Rate / Level / Sustain / End` envelopes, CZ-1 Velocity (`DCA / DCW / DCO`), Aftertouch, Key Follow, Ring & Noise Modulation, and 3-Phase Dual-Rate Stereo BBD Chorus.
- Bundled 64-patch **Alan M Bank A** cold-boot startup bank (`cmd = 0x21` 296-byte native CZ-1 SysEx) and 64-patch **CZ-1 Studio Classics** bank.
- Interactive 1986 Hardware Fascia + Real-Time `d(phi)` Phase-Warp Analyzer + Multi-Node 8-Stage Envelope Studio UI + Analog Unison Ensemble + OpenAM Commercial Suite toolbar and browser.
