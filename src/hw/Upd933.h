// SPDX-License-Identifier: BSD-3-Clause
// BSD 3-Clause License
//
// Copyright (c) Devin Acker
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#pragma once

#include <array>
#include <cstdint>
#include <functional>

namespace cz1 {

// Cycle/sample-accurate uPD933 8-Voice Phase Distortion Sound ASIC (ported from MAME upd933).
// Native clock: 4.48 MHz / 112 clocks = 40,000 Hz output rate.
class Upd933 {
public:
    static constexpr uint32_t kDefaultClockHz = 4480000u;
    static constexpr uint32_t kClocksPerSample = 112u;
    static constexpr double   kNativeSampleRate = 40000.0;

    static constexpr unsigned kNoteShift      = 9;
    static constexpr unsigned kPitchShift     = 20;
    static constexpr unsigned kPitchFineShift = 12;
    static constexpr unsigned kVolumeShift    = 12;
    static constexpr unsigned kEnvDcaShift    = 16;
    static constexpr unsigned kEnvDcwShift    = 16;
    static constexpr unsigned kEnvDcoShift    = 11;

    struct Envelope {
        uint8_t direction = 0; // 0 = up, 1 = down
        uint8_t sustain   = 1; // 1 = held / halted, 0 = ramping toward target
        uint8_t irq       = 0; // 1 = reached target and requesting step IRQ
        uint32_t rate     = 0;
        uint32_t target   = 0;
        uint32_t current  = 0;

        void step() noexcept;
    };

    struct Voice {
        uint8_t wave[2]{0, 0};
        uint8_t window    = 0;
        uint8_t ringMod   = 0;
        uint8_t pitchMod  = 0;
        uint8_t muteOther = 0;

        uint16_t pitch     = 0;
        uint32_t position  = 0;
        uint32_t pitchStep = 0;
        uint16_t dcwLimit  = 0x400;
        int16_t  pmLevel   = 0;
    };

    Upd933();

    void reset() noexcept;

    // Active-low control pins from Sub-CPU Port B
    void setChipSelect(bool csHigh) noexcept;
    void setIrqDisable(bool idHigh) noexcept;

    // Active-high IRQ / RQ output line to Sub-CPU PB0/PB1 & INT2
    bool irqAsserted() const noexcept { return irqState_ != 0; }

    // 8-bit data bus read/write (3-byte command stream: [reg, hi, lo])
    void write(uint8_t data) noexcept;
    uint8_t read() noexcept;

    // Direct 16-bit register write helper (used by standalone zero-ROM PD engine)
    void writeRegister16(uint8_t reg, uint16_t value) noexcept;

    // Advance all 8 voices by 1 native sample (40 kHz) and return summed signed 16-bit audio.
    int16_t tickSample() noexcept;

    void setNoiseSeed(uint32_t seed) noexcept { lfsr_ = seed ? seed : 0x1ACEB00Cu; }

    // Pure Phase Distortion math helpers shared with the UI Phase-Warp & Waveform Scope!
    static uint16_t distortPhase(uint8_t hwWave, uint16_t pos11, uint16_t dcw10) noexcept;
    static uint16_t computeWindow(uint8_t hwWindow, uint16_t pos11) noexcept;
    uint16_t cosineLookup(uint16_t phase11) const noexcept { return cosine_[phase11 & 0x7FFu]; }
    static uint32_t decodeEnvRate(uint8_t rate7) noexcept {
        return static_cast<uint32_t>(8u | (rate7 & 7u)) << (rate7 >> 3);
    }

    const Voice& voice(int idx) const noexcept { return voices_[static_cast<size_t>(idx & 7)]; }
    const Envelope& dcaEnv(int idx) const noexcept { return dca_[static_cast<size_t>(idx & 7)]; }
    const Envelope& dcwEnv(int idx) const noexcept { return dcw_[static_cast<size_t>(idx & 7)]; }
    const Envelope& dcoEnv(int idx) const noexcept { return dco_[static_cast<size_t>(idx & 7)]; }

    std::function<void(bool asserted)> onIrqChanged;

private:
    int16_t tickVoice(int vnum) noexcept;
    void updatePitchStep(int vnum) noexcept;
    uint8_t popIrqData() noexcept;
    bool anyEnvelopeIrqPending() const noexcept;
    void refreshIrqLine() noexcept;
    uint32_t nextRandom() noexcept;

    uint8_t cs_ = 1;
    uint8_t id_ = 1;
    uint8_t irqPending_ = 0;
    uint8_t irqState_ = 0;

    uint8_t cmdBuf_[2]{0, 0};
    uint8_t cmdPos_ = 0;
    std::array<uint16_t, 256> regs_{};

    uint32_t sampleCount_ = 0;
    int16_t lastSample_ = 0;
    uint32_t lfsr_ = 0x1ACEB00Cu;

    std::array<Voice, 8> voices_{};
    std::array<Envelope, 8> dca_{};
    std::array<Envelope, 8> dcw_{};
    std::array<Envelope, 8> dco_{};

    std::array<uint16_t, 0x800> cosine_{};
    std::array<uint32_t, 0x80> pitchTable_{};
    std::array<uint16_t, 0x200> pitchFine_{};
    std::array<uint16_t, 0x200> volumeTable_{};
};

} // namespace cz1
