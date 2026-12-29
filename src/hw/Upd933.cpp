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
#include "hw/Upd933.h"

#include <algorithm>
#include <cmath>

namespace cz1 {

namespace {
constexpr double kTwoPi = 6.283185307179586476925286766559;
} // namespace

void Upd933::Envelope::step() noexcept {
    if (current != target) {
        if (direction == 0) {
            if (current > target || (target - current) <= rate)
                current = target;
            else
                current += rate;
        } else {
            if (current < target || (current - target) <= rate)
                current = target;
            else
                current -= rate;
        }
    }
    if (sustain == 0 && current == target) {
        irq = 1;
        sustain = 1;
    }
}

Upd933::Upd933() {
    for (int i = 0; i < 0x800; ++i) {
        const double v = 0xFFFu * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / 2047.0)) * 0.5;
        cosine_[static_cast<size_t>(i)] = static_cast<uint16_t>(std::clamp(static_cast<int>(v), 0, 0xFFF));
    }

    for (int i = 0; i < 0x80; ++i) {
        // Internal uPD933 pitch reference: note 62 = A4 @ 442 Hz @ 40 kHz sample rate
        const double freq = 442.0 * std::pow(2.0, (static_cast<double>(i) - 62.0) / 12.0);
        pitchTable_[static_cast<size_t>(i)] =
            static_cast<uint32_t>(static_cast<double>(1u << kPitchShift) * (freq * 2048.0 / kNativeSampleRate));
    }

    for (int i = 0; i < 0x200; ++i) {
        const double ratio = std::pow(2.0, static_cast<double>(i) / (12.0 * 512.0)) - 1.0;
        pitchFine_[static_cast<size_t>(i)] =
            static_cast<uint16_t>(static_cast<double>(1u << kPitchFineShift) * ratio);
    }

    volumeTable_[0] = 0;
    for (int i = 1; i < 0x200; ++i) {
        volumeTable_[static_cast<size_t>(i)] =
            static_cast<uint16_t>(std::pow(static_cast<double>(2u << kVolumeShift), static_cast<double>(i) / 511.0));
    }

    reset();
}

void Upd933::reset() noexcept {
    cs_ = 1;
    id_ = 1;
    irqPending_ = 0;
    irqState_ = 0;
    cmdBuf_[0] = 0;
    cmdBuf_[1] = 0;
    cmdPos_ = 0;
    regs_.fill(0);
    sampleCount_ = 0;
    lastSample_ = 0;
    voices_.fill(Voice{});
    dca_.fill(Envelope{});
    dcw_.fill(Envelope{});
    dco_.fill(Envelope{});
    if (onIrqChanged)
        onIrqChanged(false);
}

void Upd933::setChipSelect(bool csHigh) noexcept {
    const uint8_t next = csHigh ? 1u : 0u;
    if (cs_ == 0 && next == 1)
        irqPending_ = anyEnvelopeIrqPending() ? 1u : 0u;
    cs_ = next;
    refreshIrqLine();
}

void Upd933::setIrqDisable(bool idHigh) noexcept {
    id_ = idHigh ? 1u : 0u;
    refreshIrqLine();
}

bool Upd933::anyEnvelopeIrqPending() const noexcept {
    for (size_t i = 0; i < 8; ++i) {
        if (dco_[i].irq || dcw_[i].irq || dca_[i].irq)
            return true;
    }
    return false;
}

void Upd933::refreshIrqLine() noexcept {
    const uint8_t nextState = static_cast<uint8_t>(cs_ & id_ & irqPending_);
    if (nextState != irqState_) {
        irqState_ = nextState;
        if (onIrqChanged)
            onIrqChanged(irqState_ != 0);
    }
}

uint8_t Upd933::popIrqData() noexcept {
    for (int i = 0; i < 8; ++i) {
        if (dco_[static_cast<size_t>(i)].irq) {
            dco_[static_cast<size_t>(i)].irq = 0;
            return static_cast<uint8_t>(4 | (i << 3));
        }
    }
    for (int i = 0; i < 8; ++i) {
        if (dcw_[static_cast<size_t>(i)].irq) {
            dcw_[static_cast<size_t>(i)].irq = 0;
            return static_cast<uint8_t>(2 | (i << 2));
        }
    }
    for (int i = 0; i < 8; ++i) {
        if (dca_[static_cast<size_t>(i)].irq) {
            dca_[static_cast<size_t>(i)].irq = 0;
            return static_cast<uint8_t>(1 | (i << 1));
        }
    }
    return 0;
}

uint8_t Upd933::read() noexcept {
    if (cs_ != 0)
        return 0xFF;
    return popIrqData();
}

void Upd933::write(uint8_t data) noexcept {
    if (cs_ != 0)
        return;
    if (cmdPos_ < 2) {
        cmdBuf_[cmdPos_++] = data;
        return;
    }
    const uint8_t reg = cmdBuf_[0];
    const uint16_t val = static_cast<uint16_t>((uint16_t(cmdBuf_[1]) << 8) | data);
    cmdPos_ = 0;
    writeRegister16(reg, val);
}

void Upd933::writeRegister16(uint8_t reg, uint16_t value) noexcept {
    regs_[reg] = value;
    const int vnum = reg & 7;
    Voice& voice = voices_[static_cast<size_t>(vnum)];
    Voice& modVoice = voices_[static_cast<size_t>((vnum + 6) & 7)];

    switch (reg >> 3) {
        case 0x00: { // 00..07: DCA envelope step
            Envelope& dca = dca_[static_cast<size_t>(vnum)];
            dca.direction = static_cast<uint8_t>((value >> 15) & 1u);
            dca.rate      = decodeEnvRate(static_cast<uint8_t>((value >> 8) & 0x7Fu));
            dca.sustain   = static_cast<uint8_t>((value >> 7) & 1u);
            dca.target    = static_cast<uint32_t>(value & 0x7Fu) << (kEnvDcaShift + 2);
            dca.irq       = 0;
            break;
        }
        case 0x02: { // 10..17: DCO pitch envelope step
            Envelope& dco = dco_[static_cast<size_t>(vnum)];
            dco.direction = static_cast<uint8_t>((value >> 15) & 1u);
            dco.rate      = decodeEnvRate(static_cast<uint8_t>((value >> 8) & 0x7Fu));
            dco.sustain   = static_cast<uint8_t>((value >> 7) & 1u);
            dco.target    = static_cast<uint32_t>(value & 0x3Fu) << (kEnvDcoShift + 5);
            if (value & 0x0040u)
                dco.target <<= 5;
            dco.irq       = 0;
            break;
        }
        case 0x04: { // 20..27: DCW phase-distortion envelope step
            Envelope& dcw = dcw_[static_cast<size_t>(vnum)];
            dcw.direction = static_cast<uint8_t>((value >> 15) & 1u);
            dcw.rate      = decodeEnvRate(static_cast<uint8_t>((value >> 8) & 0x7Fu));
            dcw.sustain   = static_cast<uint8_t>((value >> 7) & 1u);
            dcw.target    = static_cast<uint32_t>(value & 0x7Fu) << (kEnvDcwShift + 3);
            dcw.irq       = 0;
            break;
        }
        case 0x0C: { // 60..67: 7.9 fixed-point semitone pitch
            voice.pitch = value;
            updatePitchStep(vnum);
            break;
        }
        case 0x0D: { // 68..6F: Waveform, Window & Ring/Noise Modulation
            voice.wave[0] = static_cast<uint8_t>((value >> 13) & 7u);
            voice.wave[1] = (value & 0x0200u)
                                ? static_cast<uint8_t>((value >> 10) & 7u)
                                : voice.wave[0];
            voice.window = static_cast<uint8_t>((value >> 6) & 7u);
            if ((vnum & 1) == 0) {
                modVoice.ringMod   = static_cast<uint8_t>((value >> 5) & 1u);
                modVoice.pitchMod  = static_cast<uint8_t>((value >> 3) & 3u);
                modVoice.muteOther = static_cast<uint8_t>((value >> 2) & 1u);
            }
            break;
        }
        case 0x13: { // 98..9F: Phase counter reset / stereo phase offset
            voice.position = static_cast<uint32_t>(value) << (kPitchShift - 4);
            break;
        }
        case 0x17: { // B8..BB: Pitch modulator clear / override
            if (vnum < 4)
                voices_[static_cast<size_t>(vnum << 1)].pmLevel = static_cast<int16_t>(value);
            break;
        }
        default:
            break;
    }
}

uint16_t Upd933::distortPhase(uint8_t hwWave, uint16_t pos11, uint16_t dcw10) noexcept {
    const uint16_t pos = static_cast<uint16_t>(pos11 & 0x7FFu);
    const uint16_t dcw = std::min<uint16_t>(dcw10, 0x3FFu);
    const uint16_t pivot = static_cast<uint16_t>(0x400u - dcw); // always in [1..0x400]

    switch (hwWave & 7u) {
        case 0: // Sawtooth
            if (pos < pivot)
                return static_cast<uint16_t>((uint32_t(pos) * 0x400u) / pivot);
            return static_cast<uint16_t>(0x400u + (uint32_t(pos - pivot) * 0x400u) / (0x800u - pivot));

        case 1: { // Square
            const uint16_t half = static_cast<uint16_t>(pos & 0x3FFu);
            const uint16_t p = (half < pivot)
                                   ? static_cast<uint16_t>((uint32_t(half) * 0x400u) / pivot)
                                   : 0x3FFu;
            return static_cast<uint16_t>(p | (pos & 0x400u));
        }

        case 2: { // Pulse
            const uint32_t p2 = uint32_t(pivot) * 2u;
            if (pos < p2)
                return static_cast<uint16_t>((uint32_t(pos) * 0x800u) / p2);
            return 0x7FFu;
        }

        case 3: // Silent
            return 0;

        case 4: // Double Sine
            if (pos < pivot)
                return static_cast<uint16_t>((uint32_t(pos) * 0x800u) / pivot);
            return static_cast<uint16_t>((uint32_t(pos - pivot) * 0x800u) / (0x800u - pivot));

        case 5: // Saw-Pulse
            if (pos < 0x400u)
                return pos;
            if (pos < static_cast<uint16_t>(0x400u + pivot))
                return static_cast<uint16_t>(0x400u + (uint32_t(pos & 0x3FFu) * 0x400u) / pivot);
            return 0x7FFu;

        case 6: // Resonance (hard-synced harmonic frequency sweep)
            return static_cast<uint16_t>((pos + ((uint32_t(pos) * dcw) >> 6)) & 0x7FFu);

        default: { // 7: Double Pulse
            const uint16_t half = static_cast<uint16_t>(pos & 0x3FFu);
            if (half < pivot)
                return static_cast<uint16_t>((uint32_t(half) * 0x400u) / pivot);
            return 0x7FFu;
        }
    }
}

uint16_t Upd933::computeWindow(uint8_t hwWindow, uint16_t pos11) noexcept {
    const uint16_t pos = static_cast<uint16_t>(pos11 & 0x7FFu);
    switch (hwWindow & 7u) {
        case 0: // No window
            return 0;
        case 1: // Sawtooth window (Resonance I)
            return pos;
        case 2: { // Triangle window (Resonance II)
            uint16_t w = static_cast<uint16_t>((pos & 0x3FFu) * 2u);
            if (pos < 0x400u)
                w ^= 0x7FEu;
            return w;
        }
        case 3: // Trapezoid window (Resonance III)
            return (pos >= 0x400u) ? static_cast<uint16_t>((pos & 0x3FFu) * 2u) : 0;
        case 4: // Pulse window
            return (pos < 0x400u) ? static_cast<uint16_t>(pos * 2u) : 0x7FFu;
        default: // Double saw window
            return static_cast<uint16_t>((0x3FFu ^ (pos & 0x3FFu)) * 2u);
    }
}

uint32_t Upd933::nextRandom() noexcept {
    // 32-bit Galois LFSR
    const uint32_t lsb = lfsr_ & 1u;
    lfsr_ >>= 1;
    if (lsb)
        lfsr_ ^= 0xB4BCD35Cu;
    return lfsr_;
}

void Upd933::updatePitchStep(int vnum) noexcept {
    Voice& voice = voices_[static_cast<size_t>(vnum)];
    const int32_t pitch = static_cast<int32_t>(
        uint32_t(voice.pitch) + (dco_[static_cast<size_t>(vnum)].current >> kEnvDcoShift)) + voice.pmLevel;

    uint32_t step = 0;
    if (pitch > 0 && pitch < (1 << 16)) {
        const uint8_t note = static_cast<uint8_t>(pitch >> kNoteShift);
        const uint16_t fine = static_cast<uint16_t>(pitch & ((1u << kNoteShift) - 1u));
        step = pitchTable_[note & 0x7Fu];
        if (fine != 0)
            step += (step >> kPitchFineShift) * pitchFine_[fine];
    }
    voice.pitchStep = step;
    voice.dcwLimit = static_cast<uint16_t>(0x400u - std::min<uint32_t>(0x400u, step >> (kPitchShift - 2)));
}

int16_t Upd933::tickVoice(int vnum) noexcept {
    const size_t vi = static_cast<size_t>(vnum);
    Voice& voice = voices_[vi];

    const uint16_t pos = static_cast<uint16_t>((voice.position >> kPitchShift) & 0x7FFu);
    const uint8_t halfCycle = static_cast<uint8_t>((voice.position >> (kPitchShift + 11)) & 1u);

    const uint16_t rawDcw = static_cast<uint16_t>(dcw_[vi].current >> kEnvDcwShift);
    const uint16_t dcw = std::min<uint16_t>(rawDcw, voice.dcwLimit);

    const uint16_t phase = distortPhase(voice.wave[halfCycle], pos, dcw);
    const uint16_t window = computeWindow(voice.window, pos);

    int32_t sample = static_cast<int32_t>(cosine_[phase & 0x7FFu]);
    if (window != 0)
        sample = (sample * static_cast<int32_t>(0x800u - window)) / 0x800;

    const uint16_t volIdx = std::min<uint16_t>(0x1FFu, static_cast<uint16_t>(dca_[vi].current >> kEnvDcaShift));
    const int32_t volGain = static_cast<int32_t>(volumeTable_[volIdx]);
    sample = ((sample * volGain) >> kVolumeShift) - (volGain / 2);

    if (voice.ringMod)
        sample = (sample * static_cast<int32_t>(lastSample_)) / 0x1000;

    if (voice.muteOther)
        sample -= static_cast<int32_t>(lastSample_);

    const uint32_t oldDco = dco_[vi].current;
    const int16_t oldPm = voice.pmLevel;

    dca_[vi].step();
    dcw_[vi].step();
    dco_[vi].step();

    if (dca_[vi].irq || dcw_[vi].irq || dco_[vi].irq)
        irqPending_ = 1;

    if ((sampleCount_ & 7u) == 0) {
        switch (voice.pitchMod & 3u) {
            case 2:
                voice.pmLevel = lastSample_;
                break;
            case 3:
                voice.pmLevel = static_cast<int16_t>(nextRandom() & (32u << kNoteShift));
                break;
            default:
                voice.pmLevel = 0;
                break;
        }
    }

    if (((oldDco ^ dco_[vi].current) >> kEnvDcoShift) != 0 || oldPm != voice.pmLevel)
        updatePitchStep(vnum);

    voice.position += voice.pitchStep;

    const int16_t out = static_cast<int16_t>(std::clamp<int32_t>(sample, -32768, 32767));
    lastSample_ = out;
    return out;
}

int16_t Upd933::tickSample() noexcept {
    // Hardware TDM pipeline voice order pairing odd Line-1 voices with even Line-2 voices
    static constexpr int kVoiceOrder[8] = { 5, 0, 7, 2, 1, 4, 3, 6 };
    int32_t sum = 0;
    for (int v : kVoiceOrder)
        sum += tickVoice(v);
    ++sampleCount_;
    refreshIrqLine();
    return static_cast<int16_t>(std::clamp<int32_t>(sum, -32768, 32767));
}

} // namespace cz1
