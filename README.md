# OpenAM-CZ1

![OpenAM-CZ1 Preview](docs/screenshots/preview.png)

**OpenAM-CZ1** is a hardware-level and zero-ROM-fallback virtual instrument emulating the 1986 **CZ-1** Velocity & Aftertouch **Phase Distortion** Flagship Synthesizer with expanded **24-voice (48-oscillator) polyphony** across **VST3**, **AU**, **CLAP**, and **Standalone** formats.

![OpenAM-CZ1 8-Stage Envelope & Phase Distortion Studio](docs/screenshots/envelopes_pd.png)

## Key Architecture

- **Dual-Mode 24-Voice Phase Distortion Core**:
  - **Zero-ROM Standalone 24-Voice (48-Oscillator) PD Engine (`STANDALONE PD`)**: Works out of the box with zero external ROM binaries required, driving six sample-accurate **uPD933** Phase Distortion ASIC cores at their native `40 kHz` clock (`4.48 MHz / 112`) with all 8 Phase Distortion waveforms, dual-half-cycle waveform pairing (`Wave 1 + Wave 2`), `Resonance I / II / III` window functions, hardware Ring Modulation, LFSR Noise Pitch Modulation, 6x 8-stage `Rate / Level / Sustain / End` envelopes, Key Follow (`0..9`), CZ-1 Velocity sensitivity (`DCA / DCW / DCO`), Aftertouch & Mod Wheel expression, and the 1986 3-Phase Dual-Rate Stereo BBD Chorus circuit.
  - **Cycle-Accurate Hardware ROM Mode (`HW uPD7810 ROM` + `CART RC-10 / RC-30`)**: Load user-supplied `CZ-1_MainROM_A154.bin` (`32 KB`) + `CZ-1_SubROM.bin` (`16 KB`) firmware images (and optional `RC-10` / `RC-30` ROM cartridges) as `.zip` or `.bin` files to execute up to three voice-stacked dual `15 MHz` **uPD7810** + dual **uPD933** hardware boards live (`24` dual-line voices / `48` oscillators with demand-gated secondary boards), `HD44780` 16x2 dot-matrix LCD controller, cartridge bus, and 31,250-baud MIDI UART.
- **Interactive Phase Distortion & 8-Stage Envelope Studio**:
  - Real-time **Phase-Warp Transfer Function `d(phi)`** and **Dual-Half-Cycle PD Waveform & Live Stereo Scope** with 24-voice polyphonic activity meters.
  - Interactive multi-node **8-Stage Envelope Editor** (`DCO 1 | DCW 1 | DCA 1 | DCO 2 | DCW 2 | DCA 2`) with ghost sibling envelope overlays, draggable `(Rate, Level)` stage nodes, clickable `SUS` and `END` stage badges, `"COPY L1>L2"`, and 16 precision `R1..R8` & `L1..L8` stage cells.
- **Native CZ-1 & Legacy CZ SysEx + Cartridges**:
  - Cold-boots into **Alan M Bank A** (64 1-hop Phase Distortion tones) alongside **CZ-1 Studio Classics** (64 multi-stage PD tones), plus automatic extraction of 64 Factory ROM tones, 64 `RC-10` tones, and 64 `RC-30` tones when loaded.
  - Full import and export of native 296-byte CZ-1 Named Tone SysEx (`cmd = 0x21`, slots `0x00..0x3F`), legacy 264-byte Tone SysEx (`cmd = 0x20`), 64-tone `.syx` banks, and raw 16 KB / 32 KB cartridge `.bin` images.
- **OpenAM Suite Integration**:
  - Multi-voice **Analog Unison** (`2..12` voices with ZDF low-end Body anchor), 3-pane Patch & Bank Browser, A/B Compare, 64-step Undo/Redo, Drag-to-DAW 24-bit WAV clip export, Scala `.scl`/`.kbm`/`.tun` & MTS-ESP microtuning, MIDI CC Wiggle-to-Learn & Parameter Lock, optional studio Post-FX Rack, and selectable Output Safety Limiter.

## Building

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j 8
ctest --test-dir build --output-on-failure
```

## License

Distributed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). Bundled UI fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).
