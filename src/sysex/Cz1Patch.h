// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cz1 {

// Raw 144-byte hardware CZ-1 Tone block:
// - bytes [0..127]: 128-byte Sub-RAM / Cartridge synthesis + CZ-1 velocity/level record
// - bytes [128..143]: 16-character ASCII Tone Name
struct RawCz1Tone {
    std::array<uint8_t, 128> tone{};
    std::array<char, 16> name{};
};

// High-level structured CZ-1 Tone parameters (exact 1:1 round-trip with RawCz1Tone & APVTS).
struct Cz1Env8 {
    std::array<uint8_t, 8> rate{99, 60, 50, 50, 50, 50, 50, 50};  // 0..99
    std::array<uint8_t, 8> level{99, 0, 0, 0, 0, 0, 0, 0};        // 0..99
    int8_t sustainStep = 0; // -1 = Off, 0..7 = Stage 1..8
    uint8_t endStep    = 1; // 0..7 = Stage 1..8
};

struct Cz1Line {
    // User-facing CZ waveforms:
    // 0 = Sawtooth, 1 = Square, 2 = Pulse, 3 = Double Sine, 4 = Saw-Pulse,
    // 5 = Resonance I (Saw), 6 = Resonance II (Triangle), 7 = Resonance III (Trapezoid)
    uint8_t wave1 = 0;       // 0..7
    uint8_t wave2 = 0;       // 0 = Off, 1..8 = Wave 1..8
    uint8_t dcaKeyFollow = 0; // 0..9
    uint8_t dcwKeyFollow = 0; // 0..9
    uint8_t lineLevel    = 15; // 0..15 (CZ-1 Line Volume: 15 = max 0 attenuation)
    uint8_t dcaVelocity  = 0;  // 0..15 (CZ-1 DCA Velocity sensitivity)
    uint8_t dcwVelocity  = 0;  // 0..15 (CZ-1 DCW Velocity sensitivity)
    uint8_t dcoVelocity  = 0;  // 0..15 (CZ-1 DCO Pitch Velocity sensitivity)
    Cz1Env8 dcoEnv{};
    Cz1Env8 dcwEnv{};
    Cz1Env8 dcaEnv{};
};

struct Cz1Patch {
    char name[17] = "INIT PD TONE    ";

    // Global tone architecture
    uint8_t lineSelect = 2; // 0 = Line 1, 1 = Line 2, 2 = Line 1+1', 3 = Line 1+2'
    int8_t  octave     = 0; // -1, 0, +1
    bool    ringMod    = false;
    bool    noiseMod   = false;

    // Bipolar Line 2 detune
    bool    detuneNeg  = false; // false = +, true = -
    uint8_t detuneOct  = 0;     // 0..3
    uint8_t detuneNote = 0;     // 0..11
    uint8_t detuneFine = 3;     // 0..60 (~1.67 cents/step)

    // Vibrato LFO
    uint8_t vibratoWave  = 0;  // 0 = Triangle, 1 = Saw Up, 2 = Saw Down, 3 = Square
    uint8_t vibratoDelay = 0;  // 0..99
    uint8_t vibratoRate  = 50; // 0..99
    uint8_t vibratoDepth = 0;  // 0..99

    // Performance extensions (stored cleanly in plugin state & standalone engine)
    uint8_t bendRange    = 2;    // 0..12 semitones
    uint8_t glideTime    = 0;    // 0..99
    bool    soloMode     = false;
    bool    chorusOn     = true;
    float   chorusDepth  = 0.65f;

    Cz1Line line1{};
    Cz1Line line2{};
};

Cz1Patch makeInitPatch() noexcept;

// Encode/decode 16-bit uPD933 waveform register word <-> (wave1 0..7, wave2 0..8, ringMod, noiseMod).
uint16_t encodeWaveformWord(uint8_t wave1, uint8_t wave2, bool ringMod, bool noiseMod, bool isLine1) noexcept;
void decodeWaveformWord(uint16_t word, uint8_t& outWave1, uint8_t& outWave2,
                        bool& outRingMod, bool& outNoiseMod, bool isLine1) noexcept;

// Exact hardware LUT conversions
uint8_t encodeDcaKeyFollowHw(uint8_t kf0to9) noexcept;
uint8_t encodeDcwKeyFollowHw(uint8_t kf0to9, bool cz101Compat = false) noexcept;
uint16_t encodeVibratoDelayHw(uint8_t val0to99) noexcept;
uint16_t encodeVibratoRateHw(uint8_t val0to99) noexcept;
uint16_t encodeVibratoDepthHw(uint8_t val0to99) noexcept;

// Pack & unpack between structured Cz1Patch and 144-byte RawCz1Tone
RawCz1Tone packRawTone(const Cz1Patch& p) noexcept;
Cz1Patch unpackRawTone(const RawCz1Tone& raw) noexcept;

// SysEx (.syx) Single Tone & 64-Tone Bank import/export:
// - CZ-1 Named Single Tone (cmd=0x21): 296 bytes (F0 44 00 00 7n 21 <slot 0x00..0x3F/0x60> [288 nibbles = 144 B] F7)
// - Legacy CZ-101/1000/3000/5000 Single Tone (cmd=0x20): 264 bytes (F0 44 00 00 7n 20 <slot> [256 nibbles = 128 B] F7)
std::vector<uint8_t> encodeSingleSysex(const RawCz1Tone& raw, uint8_t toneSlot = 0x00,
                                       uint8_t midiChannel = 0, bool cz1Extended = true);
std::vector<uint8_t> encodeBankSysex(const std::vector<RawCz1Tone>& tones,
                                     uint8_t midiChannel = 0, bool cz1Extended = true);

// Parse 1..N tones from a .syx stream OR a raw 16 KB / 32 KB RC-10 / RC-30 cartridge .bin image.
bool parseSysexOrCartBytes(const uint8_t* data, size_t len, std::vector<RawCz1Tone>& outTones);

// Extract 64 tones from raw 16 KB / 32 KB RC-10 / RC-30 / RA-6 cartridge image.
bool extractCartridgeTones(const uint8_t* cartData, size_t cartLen, std::vector<RawCz1Tone>& outTones);

// Extract 64 factory preset tones from CZ-1 MainROM (32 KB) + SubROM (16 KB).
bool extractFactoryRomTones(const uint8_t* mainRom32k, size_t mainLen,
                            const uint8_t* subRom16k, size_t subLen,
                            std::vector<RawCz1Tone>& outTones);

// Build a musically curated 64-patch startup bank (Alan M Bank A) covering brass, strings, bells,
// basses, resonant leads, EP/clavs, organs, plucks, pads, and FX with full CZ-1 velocity & 8-stage envelopes.
std::vector<Cz1Patch> buildCuratedStartupBank();

} // namespace cz1
