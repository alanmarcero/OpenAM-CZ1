// SPDX-License-Identifier: MPL-2.0
#include "sysex/Cz1Patch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace cz1 {

namespace {

// Verified directly at MainROM 0x0BEA..0x0C07
constexpr uint8_t kDcaKfLut[10]    = { 0x00, 0x08, 0x11, 0x1A, 0x24, 0x2F, 0x3A, 0x45, 0x52, 0x5F };
constexpr uint8_t kDcwKfLutCz1[10] = { 0x00, 0x19, 0x33, 0x4E, 0x6A, 0x86, 0xA3, 0xC1, 0xDF, 0xFF };
constexpr uint8_t kDcwKfLut101[10] = { 0x00, 0x1F, 0x2C, 0x39, 0x46, 0x53, 0x60, 0x6E, 0x92, 0xFF };

// User wave 0..7 -> (uPD933 3-bit wave, 3-bit window)
constexpr uint8_t kUserToHwWave[8]   = { 0, 1, 2, 4, 5, 6, 6, 6 };
constexpr uint8_t kUserToHwWindow[8] = { 0, 0, 0, 0, 0, 1, 2, 3 };

uint8_t hwToUserWave(uint8_t hwWave, uint8_t hwWin) noexcept {
    switch (hwWave & 7u) {
        case 0: return 0; // Saw
        case 1: return 1; // Square
        case 2: return 2; // Pulse
        case 3: return 3; // Composite Sine -> Double Sine
        case 4: return 3; // Double Sine
        case 5: {
            if (hwWin == 1) return 5;
            if (hwWin == 2) return 6;
            if (hwWin >= 3) return 7;
            return 4; // Saw-Pulse
        }
        case 6: {
            if (hwWin == 2) return 6; // Reso II Triangle
            if (hwWin >= 3) return 7; // Reso III Trapezoid
            return 5;                 // Reso I Saw
        }
        case 7: return 2;
        default: return 0;
    }
}

uint8_t encodeRateHw(uint8_t rate99, int envKind) noexcept {
    const uint32_t r = std::min<uint32_t>(rate99, 99u);
    if (envKind == 2) // DCO: 0..127
        return static_cast<uint8_t>((r * 127u) / 99u);
    if (envKind == 1) // DCW: 0 -> 0, 1..99 -> 8..127 (0x7F at 99, matching MainROM 0x0C24)
        return (r == 0u) ? 0u : static_cast<uint8_t>(std::min<uint32_t>(127u, 8u + (r * 119u) / 99u));
    return static_cast<uint8_t>((r * 119u) / 99u); // DCA: 0..119 (0x77 at 99, matching MainROM 0x0C13)
}

uint8_t decodeRateHw(uint8_t hwRate7, int envKind) noexcept {
    const uint32_t r = hwRate7 & 0x7Fu;
    if (r == 0)
        return 0;
    if (envKind == 2) {
        if (r >= 127) return 99;
        return static_cast<uint8_t>(std::min<uint32_t>(99u, (r * 99u + 63u) / 127u));
    }
    if (envKind == 1) {
        if (r >= 127) return 99;
        if (r <= 8) return 1;
        return static_cast<uint8_t>(std::min<uint32_t>(99u, ((r - 8u) * 99u + 59u) / 119u));
    }
    if (r >= 119) return 99;
    return static_cast<uint8_t>(std::min<uint32_t>(99u, (r * 99u + 59u) / 119u));
}

uint8_t encodeLevelHw(uint8_t level99, int envKind) noexcept {
    // envKind: 0 = DCA, 1 = DCW, 2 = DCO
    const uint8_t lv = std::min<uint8_t>(level99, 99u);
    if (lv == 0)
        return 0;
    if (envKind == 2) // DCO: 0..63 -> 0..63 (6.25 ct), 64..99 -> 68..103 (bit 6 = 2-semitone step)
        return (lv < 64u) ? lv : static_cast<uint8_t>(lv + 4u);
    if (envKind == 1) // DCW: linear 0..127 (SubROM verified)
        return static_cast<uint8_t>((uint32_t(lv) * 127u + 49u) / 99u);
    return static_cast<uint8_t>(std::min<uint32_t>(127u, uint32_t(lv) + 28u)); // DCA: 29..127
}

uint8_t decodeLevelHw(uint8_t hwLevel7, int envKind) noexcept {
    const uint8_t lv = hwLevel7 & 0x7Fu;
    if (lv == 0)
        return 0;
    if (envKind == 2) {
        if (lv < 64u)
            return lv;
        if (lv <= 68u)
            return 64u;
        return static_cast<uint8_t>(std::min<int>(99, int(lv) - 4));
    }
    if (envKind == 1)
        return static_cast<uint8_t>(std::clamp<int>(int((uint32_t(lv) * 99u + 63u) / 127u), 1, 99));
    if (lv <= 28u)
        return static_cast<uint8_t>(std::clamp<int>(int((uint32_t(lv) * 99u + 63u) / 127u), 1, 28));
    return static_cast<uint8_t>(std::min<int>(99, int(lv) - 28));
}

void packEnv8(const Cz1Env8& env, int envKind, uint8_t vel0to15, uint8_t* dst17) noexcept {
    const uint8_t endStep = std::min<uint8_t>(env.endStep, 7u);
    const uint8_t vel = std::min<uint8_t>(vel0to15, 15u);
    dst17[0] = static_cast<uint8_t>((vel << 4) | endStep);

    uint8_t prevHwLv = 0;
    const uint8_t padRate = (envKind == 0) ? 0x3Cu : (envKind == 1 ? 0x44u : 0x40u);
    for (int s = 0; s < 8; ++s) {
        if (s > int(endStep)) {
            dst17[1 + s * 2]     = padRate;
            dst17[1 + s * 2 + 1] = 0x00u;
            continue;
        }
        const uint8_t hwRate = encodeRateHw(env.rate[static_cast<size_t>(s)], envKind);
        const uint8_t hwLv   = encodeLevelHw(env.level[static_cast<size_t>(s)], envKind);
        const uint8_t dirBit = (hwLv < prevHwLv) ? 0x80u : 0x00u;
        const uint8_t susBit = (env.sustainStep == s && s < int(endStep)) ? 0x80u : 0x00u;
        dst17[1 + s * 2]     = static_cast<uint8_t>(dirBit | (hwRate & 0x7Fu));
        dst17[1 + s * 2 + 1] = static_cast<uint8_t>(susBit | (hwLv & 0x7Fu));
        prevHwLv = hwLv;
    }
}

void unpackEnv8(const uint8_t* src17, int envKind, Cz1Env8& outEnv, uint8_t& outVel0to15) noexcept {
    outVel0to15 = static_cast<uint8_t>((src17[0] >> 4) & 0x0Fu);
    outEnv.endStep = static_cast<uint8_t>(src17[0] & 0x07u);
    outEnv.sustainStep = -1;
    for (int s = 0; s < 8; ++s) {
        const uint8_t rb = src17[1 + s * 2];
        const uint8_t lb = src17[1 + s * 2 + 1];
        if (s <= int(outEnv.endStep)) {
            outEnv.rate[static_cast<size_t>(s)]  = decodeRateHw(rb, envKind);
            outEnv.level[static_cast<size_t>(s)] = decodeLevelHw(lb, envKind);
            if ((lb & 0x80u) != 0 && outEnv.sustainStep < 0)
                outEnv.sustainStep = static_cast<int8_t>(s);
        } else {
            outEnv.rate[static_cast<size_t>(s)]  = 50;
            outEnv.level[static_cast<size_t>(s)] = 0;
        }
    }
}

void sanitizeName16(const char* src, std::array<char, 16>& dst) noexcept {
    dst.fill(' ');
    if (src == nullptr)
        return;
    for (size_t i = 0; i < 16 && src[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        dst[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
}

void copyTrimmedName(const std::array<char, 16>& src, char dst17[17]) noexcept {
    std::memcpy(dst17, src.data(), 16);
    dst17[16] = '\0';
    // Strip leading alignment spaces when the patch name is centered in ROM (e.g. "    BRASS 1     ")
    size_t firstNonSpace = 0;
    while (firstNonSpace < 16 && dst17[firstNonSpace] == ' ')
        ++firstNonSpace;
    if (firstNonSpace > 0 && firstNonSpace < 16) {
        char tmp[17]{};
        size_t outIdx = 0;
        for (size_t i = firstNonSpace; i < 16; ++i)
            tmp[outIdx++] = dst17[i];
        while (outIdx > 0 && tmp[outIdx - 1] == ' ')
            --outIdx;
        tmp[outIdx] = '\0';
        std::memset(dst17, 0, 17);
        std::memcpy(dst17, tmp, outIdx);
        return;
    }
    int end = 15;
    while (end >= 0 && dst17[end] == ' ')
        dst17[end--] = '\0';
    if (dst17[0] == '\0')
        std::snprintf(dst17, 17, "CZ TONE");
}

} // namespace

uint8_t encodeDcaKeyFollowHw(uint8_t kf0to9) noexcept {
    return kDcaKfLut[std::min<uint8_t>(kf0to9, 9u)];
}

uint8_t encodeDcwKeyFollowHw(uint8_t kf0to9, bool cz101Compat) noexcept {
    const uint8_t idx = std::min<uint8_t>(kf0to9, 9u);
    return cz101Compat ? kDcwKfLut101[idx] : kDcwKfLutCz1[idx];
}

uint16_t encodeVibratoDelayHw(uint8_t val0to99) noexcept {
    const uint16_t v = std::min<uint8_t>(val0to99, 99u);
    if (v <= 31) return v;
    if (v <= 47) return static_cast<uint16_t>(33u + (v - 32u) * 2u);
    if (v <= 63) return static_cast<uint16_t>(67u + (v - 48u) * 4u);
    if (v <= 79) return static_cast<uint16_t>(135u + (v - 64u) * 8u);
    if (v <= 95) return static_cast<uint16_t>(271u + (v - 80u) * 16u);
    return static_cast<uint16_t>(543u + (v - 96u) * 32u);
}

uint16_t encodeVibratoRateHw(uint8_t val0to99) noexcept {
    const uint16_t v = std::min<uint8_t>(val0to99, 99u);
    if (v <= 29) return static_cast<uint16_t>(32u * (v + 1u));
    if (v <= 45) return static_cast<uint16_t>(992u + (v - 30u) * 64u);
    if (v <= 61) return static_cast<uint16_t>(2016u + (v - 46u) * 128u);
    if (v <= 77) return static_cast<uint16_t>(4064u + (v - 62u) * 256u);
    if (v <= 93) return static_cast<uint16_t>(8160u + (v - 78u) * 512u);
    return static_cast<uint16_t>(16352u + (v - 94u) * 1024u);
}

uint16_t encodeVibratoDepthHw(uint8_t val0to99) noexcept {
    const uint16_t v = std::min<uint8_t>(val0to99, 99u);
    if (v >= 99) return 768u;
    if (v <= 30) return static_cast<uint16_t>(v + 1u);
    if (v <= 46) return static_cast<uint16_t>(33u + (v - 31u) * 2u);
    if (v <= 62) return static_cast<uint16_t>(67u + (v - 47u) * 4u);
    if (v <= 78) return static_cast<uint16_t>(135u + (v - 63u) * 8u);
    if (v <= 94) return static_cast<uint16_t>(271u + (v - 79u) * 16u);
    return static_cast<uint16_t>(543u + (v - 95u) * 32u);
}

uint16_t encodeWaveformWord(uint8_t wave1, uint8_t wave2, bool ringMod, bool noiseMod, bool isLine1) noexcept {
    const uint8_t w1Idx = std::min<uint8_t>(wave1, 7u);
    const uint8_t hwW0  = kUserToHwWave[w1Idx];
    uint8_t hwWin       = kUserToHwWindow[w1Idx];
    uint8_t hwW1        = hwW0;
    uint16_t en2        = 0;

    if (wave2 >= 1 && wave2 <= 8) {
        const uint8_t w2Idx = static_cast<uint8_t>(wave2 - 1);
        // Hardware has a single window generator per oscillator: if wave1 is non-resonant, wave2 can supply window
        if (hwWin != 0 && w2Idx >= 5) {
            hwW1 = 0; // fallback second half-cycle to Saw when wave1 already uses Resonance window
        } else {
            hwW1 = kUserToHwWave[w2Idx];
            if (hwWin == 0)
                hwWin = kUserToHwWindow[w2Idx];
        }
        en2 = 1u;
    }

    uint16_t word = static_cast<uint16_t>((uint16_t(hwW0 & 7u) << 13)
                                        | (uint16_t(hwW1 & 7u) << 10)
                                        | (en2 << 9)
                                        | (uint16_t(hwWin & 7u) << 6));
    if (isLine1) {
        if (ringMod)
            word |= 0x0020u;
        if (noiseMod)
            word |= 0x0018u;
    }
    return word;
}

void decodeWaveformWord(uint16_t word, uint8_t& outWave1, uint8_t& outWave2,
                        bool& outRingMod, bool& outNoiseMod, bool isLine1) noexcept {
    const uint8_t hwW0  = static_cast<uint8_t>((word >> 13) & 7u);
    const uint8_t hwW1  = static_cast<uint8_t>((word >> 10) & 7u);
    const bool    en2   = (word & 0x0200u) != 0;
    const uint8_t hwWin = static_cast<uint8_t>((word >> 6) & 7u);

    outWave1 = hwToUserWave(hwW0, hwWin);
    if (en2) {
        outWave2 = static_cast<uint8_t>(hwToUserWave(hwW1, hwWin) + 1u);
    } else {
        outWave2 = 0;
    }

    if (isLine1) {
        outRingMod  = (word & 0x0020u) != 0;
        outNoiseMod = (word & 0x0018u) == 0x0018u;
    }
}

Cz1Patch makeInitPatch() noexcept {
    Cz1Patch p{};
    std::snprintf(p.name, sizeof(p.name), "INIT PD TONE");
    p.lineSelect = 2; // 1 + 1'
    p.octave = 0;
    p.ringMod = false;
    p.noiseMod = false;
    p.detuneNeg = false;
    p.detuneOct = 0;
    p.detuneNote = 0;
    p.detuneFine = 4;
    p.vibratoWave = 0;
    p.vibratoDelay = 0;
    p.vibratoRate = 50;
    p.vibratoDepth = 0;
    p.bendRange = 2;
    p.glideTime = 0;
    p.soloMode = false;
    p.chorusOn = true;
    p.chorusDepth = 0.65f;

    auto initLine = [](Cz1Line& l) {
        l.wave1 = 0; // Sawtooth
        l.wave2 = 0;
        l.dcaKeyFollow = 0;
        l.dcwKeyFollow = 4;
        l.lineLevel = 15;
        l.dcaVelocity = 4;
        l.dcwVelocity = 6;
        l.dcoVelocity = 0;

        // DCO: flat pitch
        l.dcoEnv.rate  = { 99, 50, 50, 50, 50, 50, 50, 50 };
        l.dcoEnv.level = { 0,  0,  0,  0,  0,  0,  0,  0  };
        l.dcoEnv.sustainStep = 0;
        l.dcoEnv.endStep = 1;

        // DCW: snappy warm brassy phase-distortion contour
        l.dcwEnv.rate  = { 92, 46, 38, 50, 50, 50, 50, 50 };
        l.dcwEnv.level = { 92, 68, 0,  0,  0,  0,  0,  0  };
        l.dcwEnv.sustainStep = 1;
        l.dcwEnv.endStep = 2;

        // DCA: expressive attack, full sustain, smooth release
        l.dcaEnv.rate  = { 96, 52, 45, 50, 50, 50, 50, 50 };
        l.dcaEnv.level = { 99, 88, 0,  0,  0,  0,  0,  0  };
        l.dcaEnv.sustainStep = 1;
        l.dcaEnv.endStep = 2;
    };
    initLine(p.line1);
    initLine(p.line2);
    return p;
}

RawCz1Tone packRawTone(const Cz1Patch& p) noexcept {
    RawCz1Tone raw{};
    auto& b = raw.tone;

    const uint8_t ls = static_cast<uint8_t>(p.lineSelect & 3u);
    const uint8_t octBits = (p.octave > 0) ? 1u : (p.octave < 0 ? 2u : 0u);
    b[0x00] = static_cast<uint8_t>((octBits << 2) | ls);

    b[0x01] = p.detuneNeg ? 0x01u : 0x00u;
    b[0x02] = static_cast<uint8_t>(std::min<uint32_t>(240u, uint32_t(std::min<uint8_t>(p.detuneFine, 60u)) * 4u));
    b[0x03] = static_cast<uint8_t>(std::min<uint32_t>(47u, uint32_t(p.detuneOct) * 12u + uint32_t(p.detuneNote)));

    static constexpr uint8_t kVibWaveHw[4] = { 0x08u, 0x04u, 0x20u, 0x02u };
    b[0x04] = kVibWaveHw[p.vibratoWave & 3u];

    const uint16_t vDel = encodeVibratoDelayHw(p.vibratoDelay);
    b[0x05] = std::min<uint8_t>(p.vibratoDelay, 99u);
    b[0x06] = static_cast<uint8_t>(vDel & 0xFFu);
    b[0x07] = static_cast<uint8_t>(vDel >> 8);

    const uint16_t vRat = encodeVibratoRateHw(p.vibratoRate);
    b[0x08] = std::min<uint8_t>(p.vibratoRate, 99u);
    b[0x09] = static_cast<uint8_t>(vRat & 0xFFu);
    b[0x0A] = static_cast<uint8_t>(vRat >> 8);

    const uint16_t vDep = encodeVibratoDepthHw(p.vibratoDepth);
    b[0x0B] = std::min<uint8_t>(p.vibratoDepth, 99u);
    b[0x0C] = static_cast<uint8_t>(vDep & 0xFFu);
    b[0x0D] = static_cast<uint8_t>(vDep >> 8);

    auto packLine = [&](const Cz1Line& l, bool isLine1, size_t base) {
        const bool effRing  = isLine1 && (ls == 3) && p.ringMod;
        const bool effNoise = isLine1 && (ls == 3) && p.noiseMod;
        const uint16_t wf = encodeWaveformWord(l.wave1, l.wave2, effRing, effNoise, isLine1);
        b[base + 0x00] = static_cast<uint8_t>(wf >> 8);
        b[base + 0x01] = static_cast<uint8_t>(wf & 0xFFu);

        const uint8_t atten = static_cast<uint8_t>(15u - std::min<uint8_t>(l.lineLevel, 15u));
        const uint8_t akf   = std::min<uint8_t>(l.dcaKeyFollow, 9u);
        b[base + 0x02] = static_cast<uint8_t>((atten << 4) | akf);
        b[base + 0x03] = encodeDcaKeyFollowHw(akf);

        const uint8_t wkf = std::min<uint8_t>(l.dcwKeyFollow, 9u);
        b[base + 0x04] = wkf;
        b[base + 0x05] = encodeDcwKeyFollowHw(wkf, false);

        packEnv8(l.dcaEnv, 0, l.dcaVelocity, &b[base + 0x06]);
        packEnv8(l.dcwEnv, 1, l.dcwVelocity, &b[base + 0x17]);
        packEnv8(l.dcoEnv, 2, l.dcoVelocity, &b[base + 0x28]);
    };

    packLine(p.line1, true,  0x0Eu);
    packLine(p.line2, false, 0x47u);
    sanitizeName16(p.name, raw.name);
    return raw;
}

Cz1Patch unpackRawTone(const RawCz1Tone& raw) noexcept {
    Cz1Patch p{};
    const auto& b = raw.tone;

    p.lineSelect = static_cast<uint8_t>(b[0x00] & 0x03u);
    const uint8_t octBits = static_cast<uint8_t>((b[0x00] >> 2) & 0x03u);
    p.octave = (octBits == 1u) ? 1 : (octBits == 2u ? -1 : 0);

    p.detuneNeg  = (b[0x01] & 0x01u) != 0;
    p.detuneFine = static_cast<uint8_t>(std::min<uint32_t>(60u, (uint32_t(b[0x02]) + 2u) / 4u));
    const uint8_t semiTotal = std::min<uint8_t>(b[0x03], 47u);
    p.detuneOct  = static_cast<uint8_t>(semiTotal / 12u);
    p.detuneNote = static_cast<uint8_t>(semiTotal % 12u);

    switch (b[0x04]) {
        case 0x04: p.vibratoWave = 1; break; // Saw Up
        case 0x20: p.vibratoWave = 2; break; // Saw Down
        case 0x02: p.vibratoWave = 3; break; // Square
        default:   p.vibratoWave = 0; break; // Triangle (0x08)
    }
    p.vibratoDelay = std::min<uint8_t>(b[0x05], 99u);
    p.vibratoRate  = std::min<uint8_t>(b[0x08], 99u);
    p.vibratoDepth = std::min<uint8_t>(b[0x0B], 99u);

    auto unpackLine = [&](Cz1Line& l, bool isLine1, size_t base) {
        const uint16_t wf = static_cast<uint16_t>((uint16_t(b[base + 0x00]) << 8) | b[base + 0x01]);
        bool rMod = false, nMod = false;
        decodeWaveformWord(wf, l.wave1, l.wave2, rMod, nMod, isLine1);
        if (isLine1) {
            // Only active when Line Select == 1+2' (3)
            p.ringMod  = (p.lineSelect == 3) && rMod;
            p.noiseMod = (p.lineSelect == 3) && nMod;
        }
        const uint8_t atten = static_cast<uint8_t>((b[base + 0x02] >> 4) & 0x0Fu);
        l.lineLevel    = static_cast<uint8_t>(15u - atten);
        l.dcaKeyFollow = std::min<uint8_t>(static_cast<uint8_t>(b[base + 0x02] & 0x0Fu), 9u);
        l.dcwKeyFollow = std::min<uint8_t>(static_cast<uint8_t>(b[base + 0x04] & 0x0Fu), 9u);

        unpackEnv8(&b[base + 0x06], 0, l.dcaEnv, l.dcaVelocity);
        unpackEnv8(&b[base + 0x17], 1, l.dcwEnv, l.dcwVelocity);
        unpackEnv8(&b[base + 0x28], 2, l.dcoEnv, l.dcoVelocity);
    };

    unpackLine(p.line1, true,  0x0Eu);
    unpackLine(p.line2, false, 0x47u);
    copyTrimmedName(raw.name, p.name);
    p.bendRange = 2;
    p.glideTime = 0;
    p.soloMode = false;
    p.chorusOn = true;
    p.chorusDepth = 0.65f;
    return p;
}

std::vector<uint8_t> encodeSingleSysex(const RawCz1Tone& raw, uint8_t toneSlot,
                                       uint8_t midiChannel, bool cz1Extended) {
    // Verified at MainROM 0x2EA8 (cmd=0x20, 264 B) & 0x2FAD (cmd=0x21, 296 B):
    // - cmd=0x21: F0 44 00 00 (0x70 | ch) 0x21 <slot 0x00..0x3F / 0x60> [288 nibbles = 144 B] F7
    // - cmd=0x20: F0 44 00 00 (0x70 | ch) 0x20 <slot> [256 nibbles = 128 B] F7
    const size_t payloadBytes = cz1Extended ? 144u : 128u;
    std::vector<uint8_t> out;
    out.reserve(7u + payloadBytes * 2u + 1u);
    out.push_back(0xF0u);
    out.push_back(0x44u);
    out.push_back(0x00u);
    out.push_back(0x00u);
    out.push_back(static_cast<uint8_t>(0x70u | (midiChannel & 0x0Fu)));
    out.push_back(cz1Extended ? 0x21u : 0x20u);
    out.push_back(static_cast<uint8_t>(toneSlot & 0x7Fu));

    RawCz1Tone tmp = raw;
    if (!cz1Extended) {
        // CZ-101/1000/3000/5000 compatibility normalization (MainROM 0x2DDD..0x2E2D)
        for (size_t off : { 0x10u, 0x49u, 0x14u, 0x4Du, 0x25u, 0x5Eu, 0x36u, 0x6Fu })
            tmp.tone[off] &= 0x0Fu;
        tmp.tone[0x13] = encodeDcwKeyFollowHw(tmp.tone[0x12] & 0x0Fu, true);
        tmp.tone[0x4C] = encodeDcwKeyFollowHw(tmp.tone[0x4B] & 0x0Fu, true);
    }

    for (size_t i = 0; i < 128u; ++i) {
        const uint8_t v = tmp.tone[i];
        out.push_back(static_cast<uint8_t>(v & 0x0Fu));
        out.push_back(static_cast<uint8_t>((v >> 4) & 0x0Fu));
    }
    if (cz1Extended) {
        for (size_t i = 0; i < 16u; ++i) {
            const uint8_t v = static_cast<uint8_t>(tmp.name[i]);
            out.push_back(static_cast<uint8_t>(v & 0x0Fu));
            out.push_back(static_cast<uint8_t>((v >> 4) & 0x0Fu));
        }
    }
    out.push_back(0xF7u);
    return out;
}

std::vector<uint8_t> encodeBankSysex(const std::vector<RawCz1Tone>& tones,
                                     uint8_t midiChannel, bool cz1Extended) {
    std::vector<uint8_t> out;
    out.reserve(tones.size() * (cz1Extended ? 296u : 264u));
    for (size_t i = 0; i < tones.size(); ++i) {
        // CZ-1 Internal RAM A1..H8 uses slots 0x00..0x3F (MainROM 0x2FB6 rejects 0x40..0x5F!).
        // Legacy CZ-101/5000 Internal RAM uses 0x20..0x3F.
        const uint8_t slot = cz1Extended
            ? static_cast<uint8_t>(i & 0x3Fu)
            : static_cast<uint8_t>(0x20u + (i & 0x1Fu));
        const auto msg = encodeSingleSysex(tones[i], slot, midiChannel, cz1Extended);
        out.insert(out.end(), msg.begin(), msg.end());
    }
    return out;
}

bool extractCartridgeTones(const uint8_t* cartData, size_t cartLen, std::vector<RawCz1Tone>& outTones) {
    if (cartData == nullptr)
        return false;
    // RC-10 / RC-30 / RA-6: 64 tones at 0x0000..0x1FFF, 64 16-char names at 0x2000..0x23FF (16 KB or mirrored 32 KB)
    if (cartLen == 16384u || cartLen == 32768u) {
        outTones.clear();
        outTones.reserve(64);
        for (size_t i = 0; i < 64u; ++i) {
            RawCz1Tone t{};
            std::memcpy(t.tone.data(), cartData + i * 128u, 128u);
            std::memcpy(t.name.data(), cartData + 0x2000u + i * 16u, 16u);
            for (char& c : t.name) {
                const auto u = static_cast<unsigned char>(c);
                if (u < 0x20u || u > 0x7Eu)
                    c = ' ';
            }
            outTones.push_back(t);
        }
        return true;
    }
    // Smaller RA-3 (4 KB = 16 tones) / RA-5 (8 KB = 32 tones) RAM cartridges
    if (cartLen == 4096u || cartLen == 8192u) {
        const size_t count = (cartLen == 4096u) ? 16u : 32u;
        outTones.clear();
        outTones.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            RawCz1Tone t{};
            std::memcpy(t.tone.data(), cartData + i * 128u, 128u);
            char nm[17];
            std::snprintf(nm, sizeof(nm), "CART TONE %02zu", i + 1);
            sanitizeName16(nm, t.name);
            outTones.push_back(t);
        }
        return true;
    }
    return false;
}

bool extractFactoryRomTones(const uint8_t* mainRom32k, size_t mainLen,
                            const uint8_t* subRom16k, size_t subLen,
                            std::vector<RawCz1Tone>& outTones) {
    if (mainRom32k == nullptr || subRom16k == nullptr || mainLen < 0x7B00u || subLen < 0x4000u)
        return false;
    outTones.clear();
    outTones.reserve(64);
    for (size_t i = 0; i < 64u; ++i) {
        RawCz1Tone t{};
        std::memcpy(t.tone.data(), subRom16k + 0x2000u + i * 128u, 128u);
        std::memcpy(t.name.data(), mainRom32k + 0x7700u + i * 16u, 16u);
        outTones.push_back(t);
    }
    return true;
}

bool parseSysexOrCartBytes(const uint8_t* data, size_t len, std::vector<RawCz1Tone>& outTones) {
    if (data == nullptr || len == 0u)
        return false;
    outTones.clear();

    // Check raw cartridge binary first if there is no leading 0xF0 SysEx header
    if (data[0] != 0xF0u && (len == 16384u || len == 32768u || len == 8192u || len == 4096u))
        return extractCartridgeTones(data, len, outTones);

    size_t pos = 0;
    int autoIdx = 1;
    while (pos < len) {
        while (pos < len && data[pos] != 0xF0u)
            ++pos;
        if (pos >= len)
            break;
        size_t end = pos + 1;
        while (end < len && data[end] != 0xF7u)
            ++end;
        if (end >= len)
            break;

        const uint8_t* msg = data + pos;
        const size_t msgLen = (end - pos) + 1u;
        pos = end + 1u;

        // Match standard CZ SysEx header: F0 44 00 00 7x ...
        if (msgLen >= 263u && msg[1] == 0x44u && msg[2] == 0x00u && msg[3] == 0x00u &&
            (msg[4] & 0xF0u) == 0x70u) {
            size_t nibStart = 0;
            size_t nibCount = 0;
            // Forms encountered in the wild:
            // 1) F0 44 00 00 7n 20 dd [288 or 256 nibbles] F7 (296 or 264 bytes)
            // 2) F0 44 00 00 7n 30 [288 or 256 nibbles] F7    (295 or 263 bytes - reply to request)
            if ((msg[5] == 0x20u || msg[5] == 0x21u) && (msgLen == 296u || msgLen == 264u)) {
                nibStart = 7u;
                nibCount = msgLen - 8u;
            } else if (msg[5] == 0x30u && (msgLen == 295u || msgLen == 263u)) {
                nibStart = 6u;
                nibCount = msgLen - 7u;
            } else if (msgLen == 295u || msgLen == 263u) {
                nibStart = 6u;
                nibCount = msgLen - 7u;
            } else if (msgLen > 512u) {
                // Multi-tone bulk dump inside a single F0..F7 wrapper (256 or 288 nibbles per tone)
                const size_t body = msgLen - 7u;
                const size_t stride = (body % 288u == 0u) ? 288u : ((body % 256u == 0u) ? 256u : 0u);
                if (stride != 0u) {
                    const size_t num = body / stride;
                    for (size_t t = 0; t < num; ++t) {
                        RawCz1Tone raw{};
                        const uint8_t* p = msg + 6u + t * stride;
                        for (size_t b = 0; b < 128u; ++b)
                            raw.tone[b] = static_cast<uint8_t>((p[b * 2] & 0x0Fu) | ((p[b * 2 + 1] & 0x0Fu) << 4));
                        if (stride == 288u) {
                            for (size_t c = 0; c < 16u; ++c)
                                raw.name[c] = static_cast<char>((p[256 + c * 2] & 0x0Fu) | ((p[256 + c * 2 + 1] & 0x0Fu) << 4));
                        } else {
                            char nm[17];
                            std::snprintf(nm, sizeof(nm), "SYX TONE %02d", autoIdx);
                            sanitizeName16(nm, raw.name);
                        }
                        ++autoIdx;
                        outTones.push_back(raw);
                    }
                }
                continue;
            }

            if (nibCount == 256u || nibCount == 288u) {
                RawCz1Tone raw{};
                const uint8_t* p = msg + nibStart;
                for (size_t b = 0; b < 128u; ++b)
                    raw.tone[b] = static_cast<uint8_t>((p[b * 2] & 0x0Fu) | ((p[b * 2 + 1] & 0x0Fu) << 4));
                if (nibCount == 288u) {
                    for (size_t c = 0; c < 16u; ++c) {
                        char ch = static_cast<char>((p[256 + c * 2] & 0x0Fu) | ((p[256 + c * 2 + 1] & 0x0Fu) << 4));
                        const auto u = static_cast<unsigned char>(ch);
                        raw.name[c] = (u >= 0x20u && u <= 0x7Eu) ? ch : ' ';
                    }
                } else {
                    char nm[17];
                    std::snprintf(nm, sizeof(nm), "CZ TONE %02d", autoIdx);
                    sanitizeName16(nm, raw.name);
                }
                ++autoIdx;
                outTones.push_back(raw);
            }
        }
    }
    return !outTones.empty();
}

std::vector<Cz1Patch> buildCuratedStartupBank() {
    struct Seed {
        const char* name;
        uint8_t lineSel; int8_t oct; bool ring; bool noise;
        uint8_t detFine; uint8_t detNote;
        uint8_t w1a, w1b, w2a, w2b;
        uint8_t dcwAtk, dcwDec, dcwSus, dcwRel, dcwPk, dcwHold;
        uint8_t dcaAtk, dcaDec, dcaSus, dcaRel;
        uint8_t dcwVel, dcaVel, vibRate, vibDepth, vibDel;
        uint8_t dcwKf, dcaKf;
    };

    static constexpr Seed kSeeds[64] = {
        // Bank A: Flagship Phase Distortion Brass & Polysynths
        {"ROYAL PD BRASS",  2,  0, false, false,  6, 0,  4,0, 0,0,  86,44,68,42, 94,72,  92,54,88,46,  8,4, 52, 8,24, 5,2},
        {"VELO HORNS",      3,  0, false, false,  5, 0,  4,2, 0,1,  80,40,62,40, 90,64,  86,50,86,44, 10,5, 50,10,28, 6,2},
        {"OCTAVE FANFARE",  3,  0, false, false,  4,12,  0,4, 4,0,  88,46,72,44, 95,74,  94,56,90,45,  7,4, 53, 9,22, 5,2},
        {"RESO OBX POLY",   3,  0, false, false,  7, 0,  5,0, 0,0,  84,38,58,38, 88,58,  90,48,86,40,  9,4, 49, 7,26, 6,2},
        {"WARM PD SAW",     2,  0, false, false,  8, 0,  0,0, 0,0,  90,42,64,40, 86,66,  94,52,90,44,  7,3, 48, 6,30, 5,1},
        {"FIFTHS STAB",     3,  0, false, false,  4, 7,  2,5, 4,0,  95,52,44,48, 96,46,  97,56,76,48, 10,5, 51, 5,20, 6,3},
        {"SYNTH ENSEMBLE",  3,  0, false, false,  9, 0,  0,1, 4,0,  66,34,74,34, 84,74,  68,40,92,34,  6,3, 47,12,24, 4,1},
        {"BRIGHT COMP",     2,  0, false, false,  5, 0,  2,0, 2,0,  96,54,48,50, 94,48,  98,58,72,50,  9,5, 50, 4,30, 7,4},
        // Bank B: Lush Strings & Sweeping Phase Pads
        {"SILK STRINGS",    2,  0, false, false, 10, 0,  0,0, 0,0,  58,30,76,30, 82,76,  54,34,92,30,  5,3, 51,14,18, 4,1},
        {"RESO TRAP PAD",   3,  0, false, false,  8, 0,  7,0, 0,1,  48,26,70,28, 88,68,  46,32,90,28,  7,3, 46,12,24, 5,1},
        {"GLASS CATHEDRAL", 3,  1, false, false,  7, 0,  3,2, 6,0,  52,28,68,26, 86,66,  50,30,88,26,  6,4, 48,10,22, 6,2},
        {"AURORA SWEEP",    3,  0, false, false,  9, 0,  5,1, 7,0,  36,22,54,26, 94,52,  44,30,90,26,  8,3, 45,11,26, 5,1},
        {"CELLO SECTION",   2, -1, false, false,  6, 0,  0,4, 0,0,  62,34,70,34, 80,70,  58,38,90,34,  6,4, 49,13,16, 4,2},
        {"RING HALO PAD",   3,  0, true,  false,  5,12,  3,0, 1,0,  46,24,62,26, 82,60,  44,28,88,26,  7,3, 47, 9,24, 5,1},
        {"DREAM HORIZON",   3,  0, false, false, 11, 0,  1,4, 3,0,  42,24,66,24, 84,66,  40,28,92,24,  6,3, 44,10,28, 4,1},
        {"VELVET CHOIR",    3,  0, false, false,  8, 0,  6,0, 3,0,  54,28,64,28, 76,64,  52,32,90,28,  5,3, 50,14,16, 4,2},
        // Bank C: Electric Pianos, Clavs & Keys
        {"DYNO TINE EP",    3,  0, true,  false,  3,12,  3,0, 2,0,  98,52,36,48, 88,32,  99,46,56,46, 11,6, 48, 6,28, 7,5},
        {"STAGE ROADZ",     2,  0, false, false,  4, 0,  3,1, 3,0,  98,50,32,46, 80,28,  99,44,54,46, 10,6, 47, 8,24, 6,4},
        {"FUNK CLAVINET",   3,  0, false, false,  3, 0,  2,6, 4,0,  99,58,38,56, 97,36,  99,54,60,56, 11,6, 52, 0, 0, 8,5},
        {"DIGITAL GRAND",   2,  0, false, false,  3, 0,  2,0, 4,0,  99,54,28,48, 92,24,  99,46,40,48, 10,6, 50, 0, 0, 8,6},
        {"CRYSTAL CELESTA", 3,  1, true,  false,  2,12,  3,0, 1,0,  99,56,20,44, 86,18,  99,50,18,42,  9,6, 51, 5,20, 7,5},
        {"HARPSICHORD PD",  3,  0, false, false,  4,12,  4,2, 2,0,  99,60,34,54, 96,30,  99,52,44,54,  6,3, 50, 0, 0, 8,5},
        {"WURLI REED",      2,  0, false, false,  3, 0,  1,3, 2,0,  98,52,38,48, 84,34,  99,46,58,48, 10,6, 54, 9,18, 7,4},
        {"FM BELL EP",      3,  0, true,  false,  4,19,  3,0, 2,0,  98,50,30,44, 90,26,  99,44,50,44, 11,6, 48, 7,22, 7,4},
        // Bank D: Punchy Phase Distortion Basses
        {"SLAP RING BASS",  3, -1, true,  false,  2,12,  4,2, 3,0,  99,62,28,56, 98,24,  99,56,52,56, 12,6, 50, 0, 0, 7,5},
        {"RESO ACID BASS",  1, -1, false, false,  0, 0,  5,1, 0,0,  98,58,34,54, 99,32,  99,56,66,54, 12,5, 50, 0, 0, 6,4},
        {"RUBBER SUB BASS", 2, -1, false, false,  4, 0,  1,4, 0,0,  98,56,36,54, 88,30,  99,54,72,54, 10,5, 50, 0, 0, 5,4},
        {"SOLID HOUSE BS",  2, -1, false, false,  3, 0,  1,0, 2,0,  99,62,24,58, 92,20,  99,58,48,58, 10,5, 50, 0, 0, 6,5},
        {"FRETLESS JACO",   3, -1, false, false,  5, 0,  4,0, 3,0,  88,46,56,46, 86,52,  90,48,78,46,  9,5, 52,12,16, 6,3},
        {"CYBER SEQUENCER", 3, -1, false, false,  4,12,  2,6, 0,0,  99,64,30,58, 97,26,  99,60,54,58, 11,5, 50, 0, 0, 7,5},
        {"DEEP PULSE SUB",  2, -1, false, false,  3, 0,  2,1, 1,0,  96,52,40,52, 84,38,  98,52,78,52,  8,4, 50, 0, 0, 4,3},
        {"GROWL TRAP BASS", 3, -1, false, false,  6, 0,  7,1, 4,0,  97,56,44,54, 96,42,  99,54,74,54, 12,5, 50, 0, 0, 6,4},
        // Bank E: Organs, Winds & Acoustic Plucks
        {"CATHEDRAL PIPES", 3,  0, false, false,  4,12,  0,2, 1,8,  78,40,76,40, 88,76,  76,44,94,40,  3,2, 50, 6,24, 5,2},
        {"JAZZ DRAWBARS",   3,  0, false, false,  4,19,  3,1, 1,0,  96,50,68,54, 82,66,  98,52,90,54,  4,2, 56,12,10, 5,2},
        {"ROCK ROTARY ORG", 3,  0, false, false,  6,12,  1,4, 3,2,  96,52,74,52, 90,72,  98,52,92,52,  5,3, 60,16, 6, 6,2},
        {"SILVER FLUTE",    3,  1, false, true,   3, 0,  1,0, 3,0,  68,38,54,42, 74,52,  66,42,86,42,  6,4, 53,15,18, 4,2},
        {"PAN PIPES",       3,  1, false, true,   4, 0,  1,3, 0,0,  86,48,48,46, 78,46,  84,48,80,46,  7,5, 52,14,16, 5,3},
        {"ACOUSTIC NYLON",  3,  0, true,  false,  3, 0,  0,0, 3,0,  99,56,24,46, 90,20,  99,48,32,46, 10,6, 50, 6,26, 8,5},
        {"KOTO HARP",       2,  0, false, false,  4, 0,  2,5, 2,0,  99,58,18,48, 94,16,  99,50,22,48, 10,6, 51, 5,24, 8,5},
        {"RESO SITAR",      3,  0, false, false,  5, 0,  2,8, 2,8,  96,46,42,42, 95,40,  98,44,48,42,  9,5, 50, 8,20, 7,4},
        // Bank F: Expressive Solo & Sync/Resonance Leads
        {"RESO SAW LEAD",   3,  0, false, false,  6, 0,  5,1, 0,5,  94,48,70,46, 98,68,  96,52,90,46, 10,4, 53,14,16, 6,2},
        {"TRAPEZOID SYNC",  3,  0, false, false,  5, 0,  7,2, 5,1,  92,46,66,46, 99,64,  96,50,90,46, 11,4, 54,15,16, 7,2},
        {"CHICK FUSION LD", 2,  0, false, false,  5, 0,  1,3, 1,0,  96,50,62,48, 88,60,  98,52,88,48,  9,5, 53,14,14, 6,3},
        {"FIFTH POWER LD",  3,  0, false, false,  4, 7,  0,5, 5,1,  94,48,68,46, 96,66,  96,52,90,46,  9,4, 52,13,18, 6,2},
        {"RING MOD LEAD",   3,  0, true,  false,  3, 7,  4,0, 1,0,  94,48,64,46, 94,62,  96,52,88,46, 10,5, 53,14,16, 7,3},
        {"TRI RESO SING",   2,  0, false, false,  6, 0,  6,0, 6,0,  88,44,68,44, 96,66,  92,50,90,44, 10,4, 52,15,16, 6,2},
        {"SQUARE CHIP LD",  2,  0, false, false,  4, 0,  1,2, 1,0,  99,56,64,52, 86,62,  99,56,88,52,  7,4, 55,14,12, 5,2},
        {"DISTORTED SOLO",  3,  0, true,  false,  5,12,  5,2, 7,1,  96,50,74,48, 99,72,  98,52,90,48, 10,5, 54,16,14, 7,3},
        // Bank G: Bells, Mallets & Ring-Mod Metallics
        {"TUBULAR CHIMES",  3,  0, true,  false, 12,19,  0,5, 3,0,  99,48,18,36, 92,16,  99,40, 0,34, 10,6, 46, 5,20, 6,4},
        {"CRYSTAL MARIMBA", 3,  0, true,  false,  2,24,  3,0, 1,0,  99,64,12,56, 86,10,  99,58, 0,54, 10,6, 50, 0, 0, 7,5},
        {"VIBRAPHONE PD",   3,  0, true,  false,  4,24,  3,0, 3,0,  99,52,20,40, 82,16,  99,44,18,38,  9,6, 48,14, 6, 6,4},
        {"KALIMBA TINES",   3,  1, true,  false,  3,19,  1,0, 3,0,  99,62,14,52, 88,12,  99,56, 0,50, 10,6, 50, 0, 0, 7,5},
        {"TEMPLE GONG",     3, -1, true,  false, 28,17,  4,2, 6,0,  96,36,24,26, 96,20,  98,32,12,24, 11,6, 42, 8,16, 4,2},
        {"STEEL DRUM ISL",  3,  0, true,  false,  8,12,  2,4, 3,0,  98,58,18,50, 92,14,  99,52, 0,48, 10,6, 51, 6,16, 7,5},
        {"GLASS MUSICBOX",  3,  1, true,  false,  3,12,  3,0, 3,0,  99,58,10,44, 80, 8,  99,50, 0,42,  8,6, 50, 0, 0, 7,5},
        {"GLOCKENSPIEL",    3,  1, true,  false,  2,24,  1,3, 3,0,  99,60,12,46, 88,10,  99,52, 0,44,  9,6, 50, 0, 0, 8,5},
        // Bank H: Rhythmic Arps, Percussion & Sci-Fi Textures
        {"STARLIGHT ARP",   3,  0, false, false,  6,12,  5,2, 3,0,  99,58,28,50, 96,24,  99,52,36,50, 11,6, 50, 6,22, 7,4},
        {"COSMIC SWEEP",    3,  0, true,  false, 14, 7,  6,1, 7,0,  30,20,60,24, 98,58,  38,28,88,24,  9,4, 44,18,12, 5,1},
        {"SYNTH TOMS",      3,  0, false, true,   6, 0,  3,0, 5,0,  99,62, 0,56, 94, 0,  99,56, 0,54, 10,6, 50, 0, 0, 5,4},
        {"NOISE JET WIND",  3,  0, false, true,  10, 0,  4,5, 0,1,  40,24,68,26, 92,66,  42,30,86,26,  8,4, 78,34, 4, 4,1},
        {"LASER ZAP FX",    3,  1, true,  false, 16, 5,  5,0, 6,0,  99,54, 0,50, 99, 0,  99,50, 0,48, 10,6, 88,60, 0, 6,3},
        {"METALLIC ANVIL",  3,  0, true,  true,  34,13,  2,5, 4,1,  99,60, 0,46, 98, 0,  99,52, 0,44, 11,6, 50, 0, 0, 6,4},
        {"DEEP SPACE PAD",  3, -1, true,  false,  9, 7,  7,0, 6,0,  34,22,64,22, 92,62,  36,26,90,22,  7,3, 40,14,20, 4,1},
        {"RETRO 1986 POLY", 3,  0, false, false,  7, 0,  4,1, 5,0,  90,46,66,44, 94,64,  94,50,88,44,  9,5, 51,10,22, 6,3}
    };

    std::vector<Cz1Patch> out;
    out.reserve(64);
    for (int i = 0; i < 64; ++i) {
        const auto& s = kSeeds[i];
        Cz1Patch p = makeInitPatch();
        std::snprintf(p.name, sizeof(p.name), "%s", s.name);
        p.lineSelect   = s.lineSel;
        p.octave       = s.oct;
        p.ringMod      = s.ring;
        p.noiseMod     = s.noise;
        p.detuneNeg    = (i & 1) != 0;
        p.detuneOct    = static_cast<uint8_t>(s.detNote / 12u);
        p.detuneNote   = static_cast<uint8_t>(s.detNote % 12u);
        p.detuneFine   = s.detFine;
        p.vibratoWave  = (i == 59 || i == 60) ? 2 : 0;
        p.vibratoDelay = s.vibDel;
        p.vibratoRate  = s.vibRate;
        p.vibratoDepth = s.vibDepth;

        auto cfgLine = [&](Cz1Line& l, uint8_t wa, uint8_t wb, int rateSkew) {
            l.wave1 = wa;
            l.wave2 = wb;
            l.dcwKeyFollow = s.dcwKf;
            l.dcaKeyFollow = s.dcaKf;
            l.lineLevel    = 15;
            l.dcwVelocity  = s.dcwVel;
            l.dcaVelocity  = s.dcaVel;
            l.dcoVelocity  = 0;

            // Multi-stage 4-step expressive DCW & DCA envelopes (plus pitch transient on tom/zap)
            l.dcwEnv.rate  = { s.dcwAtk, static_cast<uint8_t>(std::clamp(int(s.dcwDec) + rateSkew, 10, 99)),
                               34, s.dcwRel, 50, 50, 50, 50 };
            l.dcwEnv.level = { s.dcwPk, s.dcwHold, s.dcwSus, 0, 0, 0, 0, 0 };
            l.dcwEnv.sustainStep = (s.dcwSus > 0) ? 2 : -1;
            l.dcwEnv.endStep = 3;

            l.dcaEnv.rate  = { s.dcaAtk, static_cast<uint8_t>(std::clamp(int(s.dcaDec) + rateSkew, 10, 99)),
                               s.dcaRel, 50, 50, 50, 50, 50 };
            l.dcaEnv.level = { 99, s.dcaSus, 0, 0, 0, 0, 0, 0 };
            l.dcaEnv.sustainStep = (s.dcaSus > 0) ? 1 : -1;
            l.dcaEnv.endStep = 2;

            if (i == 58 || i == 60) { // Synth Toms & Laser Zap pitch sweep
                l.dcoEnv.rate  = { 99, (i == 60 ? uint8_t(62) : uint8_t(52)), 50, 50, 50, 50, 50, 50 };
                l.dcoEnv.level = { (i == 60 ? uint8_t(84) : uint8_t(74)), 0, 0, 0, 0, 0, 0, 0 };
                l.dcoEnv.sustainStep = -1;
                l.dcoEnv.endStep = 1;
            }
        };

        cfgLine(p.line1, s.w1a, s.w1b, 0);
        cfgLine(p.line2, s.w2a, s.w2b, -3);
        out.push_back(p);
    }
    return out;
}

} // namespace cz1
