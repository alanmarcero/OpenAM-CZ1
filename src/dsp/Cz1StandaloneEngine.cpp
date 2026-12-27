// SPDX-License-Identifier: MPL-2.0
#include "dsp/Cz1StandaloneEngine.h"

#include <algorithm>
#include <cmath>

namespace cz1 {

namespace {

constexpr double kControlRateHz = 5000.0; // Every 8 native 40 kHz samples (~0.2 ms step latency)
constexpr uint32_t kControlDividerMask = 7u;

uint8_t encodeDcaRate7(uint8_t r99) noexcept {
    return static_cast<uint8_t>((std::min<uint32_t>(r99, 99u) * 119u) / 99u);
}

uint8_t encodeDcwRate7(uint8_t r99) noexcept {
    const uint32_t r = std::min<uint32_t>(r99, 99u);
    return (r == 0u) ? 0u : static_cast<uint8_t>(std::min<uint32_t>(127u, 8u + (r * 119u) / 99u));
}

uint8_t encodeDcoRate7(uint8_t r99) noexcept {
    return static_cast<uint8_t>((std::min<uint32_t>(r99, 99u) * 127u) / 99u);
}

uint8_t encodeDcoLevel7(uint8_t lv99) noexcept {
    const uint8_t lv = std::min<uint8_t>(lv99, 99u);
    return (lv < 64u) ? lv : static_cast<uint8_t>(lv + 4u);
}

uint32_t expectedUpdTarget(int envKind, uint8_t hwLevel7) noexcept {
    if (envKind == 0)
        return static_cast<uint32_t>(hwLevel7 & 0x7Fu) << (Upd933::kEnvDcaShift + 2);
    if (envKind == 1)
        return static_cast<uint32_t>(hwLevel7 & 0x7Fu) << (Upd933::kEnvDcwShift + 3);
    uint32_t t = static_cast<uint32_t>(hwLevel7 & 0x3Fu) << (Upd933::kEnvDcoShift + 5);
    if (hwLevel7 & 0x40u)
        t <<= 5;
    return t;
}

float evalVibratoWave(uint8_t waveKind, double phase01) noexcept {
    const float p = static_cast<float>(phase01 - std::floor(phase01));
    switch (waveKind & 3u) {
        case 1:  return 2.0f * p - 1.0f;                 // Saw Up
        case 2:  return 1.0f - 2.0f * p;                 // Saw Down
        case 3:  return (p < 0.5f) ? 1.0f : -1.0f;       // Square
        default: return (p < 0.5f) ? (4.0f * p - 1.0f)   // Triangle
                                   : (3.0f - 4.0f * p);
    }
}

constexpr std::array<uint32_t, Cz1StandaloneEngine::kNumAsics> kAsicNoiseSeeds = {
    0x1ACEB00Cu, 0x5EED9331u, 0x3C6EF372u, 0xA54FF53Au, 0x9B05688Cu, 0x5BE0CD19u
};

float deterministicDrift(int voiceIdx) noexcept {
    static constexpr float kTrims[Cz1StandaloneEngine::kMaxVoices] = {
        -0.72f,  0.54f, -0.31f,  0.88f, -0.61f,  0.42f, -0.85f,  0.67f,
         0.29f, -0.78f,  0.63f, -0.44f,  0.91f, -0.23f,  0.48f, -0.69f,
        -0.52f,  0.81f, -0.17f,  0.37f, -0.90f,  0.58f, -0.39f,  0.74f
    };
    return kTrims[static_cast<size_t>(voiceIdx) % static_cast<size_t>(Cz1StandaloneEngine::kMaxVoices)];
}

} // namespace

Cz1StandaloneEngine::Cz1StandaloneEngine()
    : patch_(makeInitPatch()) {
    for (int chip = 0; chip < kNumAsics; ++chip)
        asic_[static_cast<size_t>(chip)].setNoiseSeed(kAsicNoiseSeeds[static_cast<size_t>(chip)]);
    prepare(48000.0);
}

int Cz1StandaloneEngine::line1HwVoice(int pair0to3) noexcept {
    static constexpr int kOdd[4] = { 5, 7, 1, 3 };
    return kOdd[pair0to3 & 3];
}

int Cz1StandaloneEngine::line2HwVoice(int pair0to3) noexcept {
    static constexpr int kEven[4] = { 0, 2, 4, 6 };
    return kEven[pair0to3 & 3];
}

void Cz1StandaloneEngine::prepare(double sampleRate) noexcept {
    hostSampleRate_ = (std::isfinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        ? sampleRate
        : 48000.0;
    chorus_.prepare(Upd933::kNativeSampleRate);
    reset();
}

void Cz1StandaloneEngine::reset() noexcept {
    for (int chip = 0; chip < kNumAsics; ++chip) {
        asic_[static_cast<size_t>(chip)].reset();
        asic_[static_cast<size_t>(chip)].setNoiseSeed(kAsicNoiseSeeds[static_cast<size_t>(chip)]);
    }
    activeChipMask_ = 0u;
    chorus_.reset();

    for (int i = 0; i < kMaxVoices; ++i) {
        voices_[static_cast<size_t>(i)] = PolyVoice{};
        voices_[static_cast<size_t>(i)].driftCents = deterministicDrift(i) * 4.5f;
    }
    monoStackSize_ = 0;
    hasLastMonoNote_ = false;
    sustainDown_ = false;
    pitchBendNorm_ = 0.0f;
    modWheelNorm_ = 0.0f;
    aftertouchNorm_ = 0.0f;
    controlCounter_ = 0;
    resampPhase_ = 0.0;
    prev40kL_ = prev40kR_ = curr40kL_ = curr40kR_ = 0.0f;
    dcInL_ = dcOutL_ = dcInR_ = dcOutR_ = 0.0f;
    telemetry_ = LiveTelemetry{};

    for (int chip = 0; chip < kNumAsics; ++chip)
        refreshWaveformsForChip(chip);
}

void Cz1StandaloneEngine::setTuningCallback(std::function<double(int midiNote)> noteToHzFn) {
    customNoteToHz_ = std::move(noteToHzFn);
}

void Cz1StandaloneEngine::setPolyLimit(int maxVoices) noexcept {
    polyLimit_ = std::clamp(maxVoices, 1, kMaxVoices);
}

void Cz1StandaloneEngine::setPatch(const Cz1Patch& patch) noexcept {
    const bool soloChanged = (patch.soloMode != patch_.soloMode);
    patch_ = patch;
    for (int chip = 0; chip < kNumAsics; ++chip)
        refreshWaveformsForChip(chip);
    if (soloChanged && patch_.soloMode) {
        for (int i = 1; i < kMaxVoices; ++i) {
            if (voices_[static_cast<size_t>(i)].active)
                releaseVoice(i);
        }
    }
}

void Cz1StandaloneEngine::refreshWaveformsForChip(int chip) noexcept {
    if (chip < 0 || chip >= kNumAsics)
        return;
    Upd933& u = asic_[static_cast<size_t>(chip)];
    const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);

    const Cz1Line& l1Src = (ls == 1) ? patch_.line2 : patch_.line1;
    const Cz1Line& l2Src = (ls == 2) ? patch_.line1 : patch_.line2;

    const uint16_t w1Word = static_cast<uint16_t>(
        encodeWaveformWord(l1Src.wave1, l1Src.wave2, false, false, false) & 0xFFC0u);
    const uint16_t w2Word = static_cast<uint16_t>(
        encodeWaveformWord(l2Src.wave1, l2Src.wave2, false, false, false) & 0xFFC0u);

    uint16_t modBits = 0u;
    if (ls == 3) {
        if (patch_.ringMod)
            modBits |= 0x0020u;
        if (patch_.noiseMod)
            modBits |= 0x0018u;
    }

    for (int pair = 0; pair < 4; ++pair) {
        u.writeRegister16(static_cast<uint8_t>(0x68 | line1HwVoice(pair)), w1Word);
        u.writeRegister16(static_cast<uint8_t>(0x68 | line2HwVoice(pair)),
                          static_cast<uint16_t>(w2Word | modBits));
    }
}

double Cz1StandaloneEngine::noteToHz(double fractionalMidiNote) const noexcept {
    const double shifted = fractionalMidiNote + static_cast<double>(patch_.octave) * 12.0
                         + static_cast<double>(masterTuneCents_) / 100.0;
    const double a4 = std::clamp<double>(a4Hz_, 400.0, 480.0);
    if (customNoteHz_ != nullptr) {
        const double clamped = std::clamp(shifted, 0.0, 127.0);
        const int baseInt = static_cast<int>(std::floor(clamped));
        const int nextInt = std::min(127, baseInt + 1);
        const double frac = clamped - static_cast<double>(baseInt);
        const double f0 = std::max(1.0, (*customNoteHz_)[static_cast<size_t>(baseInt)]);
        const double f1 = std::max(1.0, (*customNoteHz_)[static_cast<size_t>(nextInt)]);
        const double ratio = customHzApplyA4_ ? (a4 / 440.0) : 1.0;
        return f0 * std::pow(f1 / f0, frac) * ratio;
    }
    if (customNoteToHz_) {
        const int baseInt = std::clamp(static_cast<int>(std::floor(shifted)), 0, 127);
        const int nextInt = std::min(127, baseInt + 1);
        const double frac = shifted - static_cast<double>(baseInt);
        const double f0 = std::max(1.0, customNoteToHz_(baseInt));
        const double f1 = std::max(1.0, customNoteToHz_(nextInt));
        return f0 * std::pow(f1 / f0, frac);
    }
    return a4 * std::pow(2.0, (shifted - 69.0) / 12.0);
}

void Cz1StandaloneEngine::updateVoicePitches(int vIdx, float vibSemis) noexcept {
    const auto& pv = voices_[static_cast<size_t>(vIdx)];
    const int chip = vIdx / kVoicesPerAsic;
    const int pair = vIdx % kVoicesPerAsic;
    Upd933& u = asic_[static_cast<size_t>(chip)];

    const int effBendRange = (bendRangeOverride_ >= 0)
        ? std::clamp(bendRangeOverride_, 0, 24)
        : std::clamp<int>(patch_.bendRange, 0, 24);
    const double bendSemis = static_cast<double>(pitchBendNorm_) * static_cast<double>(effBendRange);
    const double driftSemis = static_cast<double>(pv.driftCents * vintageDrift_) / 100.0;

    const double line1Note = pv.currentNote + bendSemis + static_cast<double>(vibSemis) + driftSemis;
    const double freq1 = noteToHz(line1Note);
    const double upd1 = 62.0 + 12.0 * std::log2(std::max(1.0, freq1) / 442.0);
    const uint16_t pitch1 = static_cast<uint16_t>(std::clamp<long>(std::lround(upd1 * 512.0), 1L, 65535L));
    u.writeRegister16(static_cast<uint8_t>(0x60 | line1HwVoice(pair)), pitch1);

    const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);
    double detuneSemis = 0.0;
    if (ls == 2 || ls == 3) {
        detuneSemis = static_cast<double>(patch_.detuneOct) * 12.0
                    + static_cast<double>(patch_.detuneNote)
                    + static_cast<double>(std::min<uint8_t>(patch_.detuneFine, 60u)) / 60.0;
        if (patch_.detuneNeg)
            detuneSemis = -detuneSemis;
    }
    const double line2Note = line1Note + detuneSemis - driftSemis * 0.5;
    const double freq2 = noteToHz(line2Note);
    const double upd2 = 62.0 + 12.0 * std::log2(std::max(1.0, freq2) / 442.0);
    const uint16_t pitch2 = static_cast<uint16_t>(std::clamp<long>(std::lround(upd2 * 512.0), 1L, 65535L));
    u.writeRegister16(static_cast<uint8_t>(0x60 | line2HwVoice(pair)), pitch2);
}

void Cz1StandaloneEngine::programEnvStage(int vIdx, int lineIdx, int envKind,
                                          uint8_t stage, bool forceReleaseZero) noexcept {
    auto& pv = voices_[static_cast<size_t>(vIdx)];
    auto& rt = pv.env[lineIdx][envKind];
    const int chip = vIdx / kVoicesPerAsic;
    const int pair = vIdx % kVoicesPerAsic;
    const int hwVoice = (lineIdx == 0) ? line1HwVoice(pair) : line2HwVoice(pair);
    Upd933& u = asic_[static_cast<size_t>(chip)];

    const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);
    const bool lineEnabled = (lineIdx == 0) ? (ls != 1u) : (ls >= 2u);
    const Cz1Line& line = (lineIdx == 0)
        ? ((ls == 1u) ? patch_.line2 : patch_.line1)
        : ((ls == 2u) ? patch_.line1 : patch_.line2);
    const Cz1Env8& spec = (envKind == 0) ? line.dcaEnv : ((envKind == 1) ? line.dcwEnv : line.dcoEnv);

    const uint8_t clampedEnd = std::min<uint8_t>(spec.endStep, 7u);
    const uint8_t st = std::min<uint8_t>(stage, clampedEnd);
    rt.stage = st;

    const uint8_t r99 = spec.rate[st];
    uint8_t hwRate7 = 0;
    if (envKind == 0) hwRate7 = encodeDcaRate7(r99);
    else if (envKind == 1) hwRate7 = encodeDcwRate7(r99);
    else hwRate7 = encodeDcoRate7(r99);

    uint8_t lv99 = spec.level[st];
    // On CZ hardware, the final END stage of DCA always decays to silence (0).
    if (forceReleaseZero || (envKind == 0 && st == clampedEnd && rt.released))
        lv99 = 0;

    uint8_t hwLevel7 = 0;
    if (!lineEnabled || (envKind == 0 && line.lineLevel == 0)) {
        hwLevel7 = 0;
        hwRate7 = 119;
    } else if (lv99 == 0) {
        hwLevel7 = 0;
    } else if (envKind == 0) {
        int base = std::min<int>(127, int(lv99) + 28);
        const int levelAtten = int(15u - std::min<uint8_t>(line.lineLevel, 15u)) * 3;
        const int velAtten   = 127 - int(rt.velScale7);
        base = std::clamp(base - levelAtten - velAtten - int(rt.kfAtten7), 1, 127);
        hwLevel7 = static_cast<uint8_t>(base);
    } else if (envKind == 1) {
        int base = int((uint32_t(lv99) * 127u + 49u) / 99u);
        base = (base * int(rt.velScale7)) / 127;
        base = std::max(0, base - int(rt.kfAtten7));
        if (aftertouchNorm_ > 0.001f && base > 0)
            base = std::min(127, base + int(std::lround(aftertouchNorm_ * 12.0f)));
        hwLevel7 = static_cast<uint8_t>(std::clamp(base, 0, 127));
    } else {
        const int scaledLv = (int(lv99) * int(rt.velScale7) + 63) / 127;
        hwLevel7 = encodeDcoLevel7(static_cast<uint8_t>(std::clamp(scaledLv, 0, 99)));
    }

    const uint32_t currentVal = (envKind == 0)
        ? u.dcaEnv(hwVoice).current
        : ((envKind == 1) ? u.dcwEnv(hwVoice).current : u.dcoEnv(hwVoice).current);
    const uint32_t targetVal = expectedUpdTarget(envKind, hwLevel7);
    const uint16_t dirBit = (targetVal < currentVal) ? 0x8000u : 0x0000u;

    const bool holdSustain = (!rt.released && spec.sustainStep >= 0
                              && int(st) == int(spec.sustainStep) && st < clampedEnd);
    const uint16_t susBit = holdSustain ? 0x0080u : 0x0000u;

    const uint8_t regBase = (envKind == 0) ? 0x00u : ((envKind == 1) ? 0x20u : 0x10u);
    const uint16_t word = static_cast<uint16_t>(dirBit | (uint16_t(hwRate7 & 0x7Fu) << 8)
                                              | susBit | uint16_t(hwLevel7 & 0x7Fu));
    u.writeRegister16(static_cast<uint8_t>(regBase | hwVoice), word);
    rt.finished = (!lineEnabled);
}

int Cz1StandaloneEngine::allocateVoice(int midiNote) noexcept {
    if (patch_.soloMode || polyLimit_ <= 1)
        return 0;

    const int limit = std::min(polyLimit_, kMaxVoices);

    // 1. Retrigger same note if already active
    for (int i = 0; i < limit; ++i) {
        if (voices_[static_cast<size_t>(i)].active && voices_[static_cast<size_t>(i)].midiNote == midiNote)
            return i;
    }
    // 2. Pick completely inactive voice
    for (int i = 0; i < limit; ++i) {
        if (!voices_[static_cast<size_t>(i)].active)
            return i;
    }
    // 3. Pick oldest released voice
    int bestRel = -1;
    uint64_t bestRelAge = UINT64_MAX;
    for (int i = 0; i < limit; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        if (!v.keyDown && !v.sustained && v.age < bestRelAge) {
            bestRelAge = v.age;
            bestRel = i;
        }
    }
    if (bestRel >= 0)
        return bestRel;

    // 4. Steal oldest held voice
    int oldest = 0;
    uint64_t oldestAge = UINT64_MAX;
    for (int i = 0; i < limit; ++i) {
        if (voices_[static_cast<size_t>(i)].age < oldestAge) {
            oldestAge = voices_[static_cast<size_t>(i)].age;
            oldest = i;
        }
    }
    return oldest;
}

void Cz1StandaloneEngine::triggerVoice(int vIdx, int midiNote, int velocity, bool legato) noexcept {
    auto& pv = voices_[static_cast<size_t>(vIdx)];
    const bool wasActive = pv.active;

    pv.active = true;
    pv.keyDown = true;
    pv.sustained = false;
    pv.midiNote = std::clamp(midiNote, 0, 127);
    pv.velocity = std::clamp(velocity, 1, 127);
    pv.age = ++voiceCounter_;
    pv.targetNote = static_cast<double>(pv.midiNote);

    if (patch_.glideTime > 0 && hasLastMonoNote_) {
        if (!wasActive || !legato)
            pv.currentNote = lastMonoNote_;
    } else {
        pv.currentNote = pv.targetNote;
    }
    lastMonoNote_ = pv.targetNote;
    hasLastMonoNote_ = true;
    lastTriggeredVoice_ = vIdx;

    const int chip = vIdx / kVoicesPerAsic;
    const int pair = vIdx % kVoicesPerAsic;
    activeChipMask_ |= static_cast<uint8_t>(1u << chip);

    if (!legato || !wasActive) {
        pv.vibPhase = 0.0;
        pv.vibDelayEnv = (patch_.vibratoDelay == 0) ? 1.0f : 0.0f;

        // Phase-coherent reset on non-legato strike if voice was previously idle
        if (!wasActive) {
            asic_[static_cast<size_t>(chip)].writeRegister16(static_cast<uint8_t>(0x98 | line1HwVoice(pair)), 0u);
            asic_[static_cast<size_t>(chip)].writeRegister16(static_cast<uint8_t>(0x98 | line2HwVoice(pair)), 0u);
        }

        const float velNorm = static_cast<float>(pv.velocity) / 127.0f;
        const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);

        for (int li = 0; li < 2; ++li) {
            const Cz1Line& line = (li == 0)
                ? ((ls == 1u) ? patch_.line2 : patch_.line1)
                : ((ls == 2u) ? patch_.line1 : patch_.line2);

            const float dcaSens = static_cast<float>(std::min<uint8_t>(line.dcaVelocity, 15u)) / 15.0f;
            const float dcwSens = static_cast<float>(std::min<uint8_t>(line.dcwVelocity, 15u)) / 15.0f;
            const float dcoSens = static_cast<float>(std::min<uint8_t>(line.dcoVelocity, 15u)) / 15.0f;

            // DCA velocity: 127 = 0 attenuation; lower values subtract dB steps in Upd933 volumeTable
            const int dcaAtten = static_cast<int>(std::lround((1.0f - std::sqrt(velNorm)) * dcaSens * 52.0f));
            pv.env[li][0].velScale7 = static_cast<uint8_t>(std::clamp(127 - dcaAtten, 1, 127));
            pv.env[li][0].kfAtten7  = static_cast<uint8_t>(std::clamp<int>(
                int(std::lround(std::max(0, pv.midiNote - 48) * float(std::min<uint8_t>(line.dcaKeyFollow, 9u)) * 0.085f)),
                0, 48));

            // DCW velocity & key follow
            pv.env[li][1].velScale7 = static_cast<uint8_t>(std::clamp<int>(
                int(std::lround(127.0f * (1.0f - dcwSens * 0.82f * (1.0f - velNorm)))), 8, 127));
            const float dcwKfNorm = static_cast<float>(encodeDcwKeyFollowHw(line.dcwKeyFollow, false)) / 255.0f;
            pv.env[li][1].kfAtten7 = static_cast<uint8_t>(std::clamp<int>(
                int(std::lround(std::max(0, pv.midiNote - 36) * dcwKfNorm * 0.82f)), 0, 96));

            // DCO pitch velocity
            pv.env[li][2].velScale7 = static_cast<uint8_t>(std::clamp<int>(
                int(std::lround(127.0f * (1.0f - dcoSens * (1.0f - velNorm)))), 0, 127));
            pv.env[li][2].kfAtten7 = 0;

            for (int ek = 0; ek < 3; ++ek) {
                pv.env[li][ek].released = false;
                pv.env[li][ek].finished = false;
                programEnvStage(vIdx, li, ek, 0, false);
            }
        }
    }

    updateVoicePitches(vIdx, 0.0f);
}

void Cz1StandaloneEngine::releaseVoice(int vIdx) noexcept {
    auto& pv = voices_[static_cast<size_t>(vIdx)];
    if (!pv.active)
        return;
    pv.keyDown = false;
    pv.sustained = false;

    const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);
    for (int li = 0; li < 2; ++li) {
        const Cz1Line& line = (li == 0)
            ? ((ls == 1u) ? patch_.line2 : patch_.line1)
            : ((ls == 2u) ? patch_.line1 : patch_.line2);
        for (int ek = 0; ek < 3; ++ek) {
            auto& rt = pv.env[li][ek];
            if (rt.released)
                continue;
            rt.released = true;
            const Cz1Env8& spec = (ek == 0) ? line.dcaEnv : ((ek == 1) ? line.dcwEnv : line.dcoEnv);
            const uint8_t clampedEnd = std::min<uint8_t>(spec.endStep, 7u);
            if (spec.sustainStep >= 0 && int(spec.sustainStep) < int(clampedEnd)
                && int(rt.stage) <= int(spec.sustainStep)) {
                programEnvStage(vIdx, li, ek, static_cast<uint8_t>(spec.sustainStep + 1), false);
            } else {
                programEnvStage(vIdx, li, ek, clampedEnd, ek == 0);
            }
        }
    }
}

void Cz1StandaloneEngine::noteOn(int midiNote, int velocity) noexcept {
    const int note = std::clamp(midiNote, 0, 127);
    if (velocity <= 0) {
        noteOff(note);
        return;
    }

    if (patch_.soloMode || polyLimit_ <= 1) {
        // Push onto mono note stack
        for (int i = 0; i < monoStackSize_; ++i) {
            if (monoStack_[static_cast<size_t>(i)] == static_cast<uint8_t>(note)) {
                for (int j = i; j + 1 < monoStackSize_; ++j) {
                    monoStack_[static_cast<size_t>(j)] = monoStack_[static_cast<size_t>(j + 1)];
                    monoVel_[static_cast<size_t>(j)]   = monoVel_[static_cast<size_t>(j + 1)];
                }
                --monoStackSize_;
                break;
            }
        }
        if (monoStackSize_ < static_cast<int>(monoStack_.size())) {
            monoStack_[static_cast<size_t>(monoStackSize_)] = static_cast<uint8_t>(note);
            monoVel_[static_cast<size_t>(monoStackSize_)]   = static_cast<uint8_t>(std::clamp(velocity, 1, 127));
            ++monoStackSize_;
        }
        const bool legato = voices_[0].active && voices_[0].keyDown;
        triggerVoice(0, note, velocity, legato);
        return;
    }

    const int vIdx = allocateVoice(note);
    triggerVoice(vIdx, note, velocity, false);
}

void Cz1StandaloneEngine::noteOff(int midiNote) noexcept {
    const int note = std::clamp(midiNote, 0, 127);

    if (patch_.soloMode || polyLimit_ <= 1) {
        for (int i = 0; i < monoStackSize_; ++i) {
            if (monoStack_[static_cast<size_t>(i)] == static_cast<uint8_t>(note)) {
                for (int j = i; j + 1 < monoStackSize_; ++j) {
                    monoStack_[static_cast<size_t>(j)] = monoStack_[static_cast<size_t>(j + 1)];
                    monoVel_[static_cast<size_t>(j)]   = monoVel_[static_cast<size_t>(j + 1)];
                }
                --monoStackSize_;
                break;
            }
        }
        if (monoStackSize_ > 0) {
            const int prevNote = monoStack_[static_cast<size_t>(monoStackSize_ - 1)];
            const int prevVel  = monoVel_[static_cast<size_t>(monoStackSize_ - 1)];
            triggerVoice(0, prevNote, prevVel, true);
            return;
        }
        if (voices_[0].active) {
            if (sustainDown_) {
                voices_[0].keyDown = false;
                voices_[0].sustained = true;
            } else {
                releaseVoice(0);
            }
        }
        return;
    }

    for (int i = 0; i < kMaxVoices; ++i) {
        auto& pv = voices_[static_cast<size_t>(i)];
        if (pv.active && pv.keyDown && pv.midiNote == note) {
            if (sustainDown_) {
                pv.keyDown = false;
                pv.sustained = true;
            } else {
                releaseVoice(i);
            }
        }
    }
}

void Cz1StandaloneEngine::setSustainPedal(bool down) noexcept {
    if (sustainDown_ == down)
        return;
    sustainDown_ = down;
    if (!sustainDown_) {
        for (int i = 0; i < kMaxVoices; ++i) {
            auto& pv = voices_[static_cast<size_t>(i)];
            if (pv.active && pv.sustained && !pv.keyDown)
                releaseVoice(i);
        }
    }
}

void Cz1StandaloneEngine::setPitchBend14(int value14) noexcept {
    const int clamped = std::clamp(value14, 0, 16383);
    pitchBendNorm_ = (clamped >= 8192)
        ? static_cast<float>(clamped - 8192) / 8191.0f
        : static_cast<float>(clamped - 8192) / 8192.0f;
}

void Cz1StandaloneEngine::setModWheel7(int value7) noexcept {
    modWheelNorm_ = static_cast<float>(std::clamp(value7, 0, 127)) / 127.0f;
}

void Cz1StandaloneEngine::setAftertouch7(int value7) noexcept {
    aftertouchNorm_ = static_cast<float>(std::clamp(value7, 0, 127)) / 127.0f;
}

void Cz1StandaloneEngine::allNotesOff() noexcept {
    sustainDown_ = false;
    monoStackSize_ = 0;
    for (int i = 0; i < kMaxVoices; ++i) {
        if (voices_[static_cast<size_t>(i)].active)
            releaseVoice(i);
    }
}

void Cz1StandaloneEngine::allSoundOff() noexcept {
    sustainDown_ = false;
    monoStackSize_ = 0;
    for (int i = 0; i < kMaxVoices; ++i) {
        voices_[static_cast<size_t>(i)].active = false;
        voices_[static_cast<size_t>(i)].keyDown = false;
        voices_[static_cast<size_t>(i)].sustained = false;
    }
    for (int chip = 0; chip < kNumAsics; ++chip) {
        asic_[static_cast<size_t>(chip)].reset();
        asic_[static_cast<size_t>(chip)].setNoiseSeed(kAsicNoiseSeeds[static_cast<size_t>(chip)]);
        refreshWaveformsForChip(chip);
    }
    activeChipMask_ = 0u;
    chorus_.reset();
    prev40kL_ = prev40kR_ = curr40kL_ = curr40kR_ = 0.0f;
    dcInL_ = dcOutL_ = dcInR_ = dcOutR_ = 0.0f;
    telemetry_ = LiveTelemetry{};
}

void Cz1StandaloneEngine::updateControlTick() noexcept {
    const double vibHz = 0.18 + static_cast<double>(encodeVibratoRateHw(patch_.vibratoRate)) * (13.8 / 22496.0);
    const double vibInc = vibHz / kControlRateHz;
    const float vibDelaySec = (patch_.vibratoDelay == 0)
        ? 0.0f
        : (0.02f + static_cast<float>(encodeVibratoDelayHw(patch_.vibratoDelay)) * (3.2f / 639.0f));
    const float vibDelayStep = (vibDelaySec <= 0.0005f)
        ? 1.0f
        : static_cast<float>(1.0 / (static_cast<double>(vibDelaySec) * kControlRateHz));
    const float baseVibSemis = (patch_.vibratoDepth == 0)
        ? 0.0f
        : (static_cast<float>(encodeVibratoDepthHw(patch_.vibratoDepth)) / 768.0f) * 2.0f;

    const double glideCoeff = (patch_.glideTime == 0)
        ? 1.0
        : (1.0 - std::exp(-1.0 / (kControlRateHz * (0.004 + std::pow(patch_.glideTime / 99.0, 2.2) * 1.4))));

    const uint8_t ls = static_cast<uint8_t>(patch_.lineSelect & 3u);
    int activeCount = 0;
    uint8_t nextChipMask = 0u;

    for (int vIdx = 0; vIdx < kMaxVoices; ++vIdx) {
        auto& pv = voices_[static_cast<size_t>(vIdx)];
        if (!pv.active) {
            telemetry_.voiceLevels[static_cast<size_t>(vIdx)] = 0.0f;
            continue;
        }

        // Portamento / Glide
        if (std::abs(pv.targetNote - pv.currentNote) > 1e-4)
            pv.currentNote += (pv.targetNote - pv.currentNote) * glideCoeff;
        else
            pv.currentNote = pv.targetNote;

        // Vibrato LFO + Mod Wheel + Aftertouch
        pv.vibPhase += vibInc;
        if (pv.vibPhase >= 1.0)
            pv.vibPhase -= std::floor(pv.vibPhase);
        pv.vibDelayEnv = std::min(1.0f, pv.vibDelayEnv + vibDelayStep);

        const float lfo = evalVibratoWave(patch_.vibratoWave, pv.vibPhase);
        const float totalVibDepth = baseVibSemis * pv.vibDelayEnv
                                  + modWheelNorm_ * 0.65f
                                  + aftertouchNorm_ * 0.42f;
        updateVoicePitches(vIdx, lfo * totalVibDepth);

        // Advance all 6 8-stage envelopes when Upd933 reaches current stage target
        const int chip = vIdx / kVoicesPerAsic;
        const int pair = vIdx % kVoicesPerAsic;
        Upd933& u = asic_[static_cast<size_t>(chip)];

        for (int li = 0; li < 2; ++li) {
            const bool lineEnabled = (li == 0) ? (ls != 1u) : (ls >= 2u);
            if (!lineEnabled) {
                for (int ek = 0; ek < 3; ++ek)
                    pv.env[li][ek].finished = true;
                continue;
            }
            const int hwVoice = (li == 0) ? line1HwVoice(pair) : line2HwVoice(pair);
            const Cz1Line& line = (li == 0)
                ? ((ls == 1u) ? patch_.line2 : patch_.line1)
                : ((ls == 2u) ? patch_.line1 : patch_.line2);

            for (int ek = 0; ek < 3; ++ek) {
                auto& rt = pv.env[li][ek];
                if (rt.finished)
                    continue;
                const auto& hwEnv = (ek == 0) ? u.dcaEnv(hwVoice) : ((ek == 1) ? u.dcwEnv(hwVoice) : u.dcoEnv(hwVoice));
                if (hwEnv.current != hwEnv.target)
                    continue;

                const Cz1Env8& spec = (ek == 0) ? line.dcaEnv : ((ek == 1) ? line.dcwEnv : line.dcoEnv);
                const uint8_t clampedEnd = std::min<uint8_t>(spec.endStep, 7u);
                const bool holdingSus = (!rt.released && spec.sustainStep >= 0
                                         && int(rt.stage) == int(spec.sustainStep) && rt.stage < clampedEnd);
                if (holdingSus)
                    continue;

                if (rt.stage < clampedEnd) {
                    programEnvStage(vIdx, li, ek, static_cast<uint8_t>(rt.stage + 1u), false);
                } else if (ek == 0 && hwEnv.current != 0u) {
                    // Ensure DCA always ramps cleanly to 0 at END
                    programEnvStage(vIdx, li, 0, clampedEnd, true);
                } else {
                    rt.finished = true;
                }
            }
        }

        const uint32_t dca1 = u.dcaEnv(line1HwVoice(pair)).current >> Upd933::kEnvDcaShift;
        const uint32_t dca2 = u.dcaEnv(line2HwVoice(pair)).current >> Upd933::kEnvDcaShift;
        const uint32_t peakDca = std::max(dca1, dca2);
        telemetry_.voiceLevels[static_cast<size_t>(vIdx)] =
            std::clamp(static_cast<float>(peakDca) / 511.0f, 0.0f, 1.0f);

        if (pv.env[0][0].finished && pv.env[1][0].finished && peakDca == 0u && !pv.keyDown && !pv.sustained) {
            pv.active = false;
            telemetry_.voiceLevels[static_cast<size_t>(vIdx)] = 0.0f;
        } else {
            ++activeCount;
            nextChipMask |= static_cast<uint8_t>(1u << chip);
        }
    }

    activeChipMask_ = nextChipMask;
    telemetry_.activeVoices = activeCount;
    const int leadIdx = std::clamp(lastTriggeredVoice_, 0, kMaxVoices - 1);
    const auto& lead = voices_[static_cast<size_t>(leadIdx)];
    if (lead.active) {
        telemetry_.activeEnvStage[0] = static_cast<int8_t>(lead.env[0][2].stage); // DCO 1
        telemetry_.activeEnvStage[1] = static_cast<int8_t>(lead.env[0][1].stage); // DCW 1
        telemetry_.activeEnvStage[2] = static_cast<int8_t>(lead.env[0][0].stage); // DCA 1
        telemetry_.activeEnvStage[3] = static_cast<int8_t>(lead.env[1][2].stage); // DCO 2
        telemetry_.activeEnvStage[4] = static_cast<int8_t>(lead.env[1][1].stage); // DCW 2
        telemetry_.activeEnvStage[5] = static_cast<int8_t>(lead.env[1][0].stage); // DCA 2
        const int chip = leadIdx / kVoicesPerAsic;
        const int pair = leadIdx % kVoicesPerAsic;
        telemetry_.latestDcwNorm1 = std::clamp(
            static_cast<float>(asic_[static_cast<size_t>(chip)].dcwEnv(line1HwVoice(pair)).current >> Upd933::kEnvDcwShift) / 1016.0f,
            0.0f, 1.0f);
        telemetry_.latestDcwNorm2 = std::clamp(
            static_cast<float>(asic_[static_cast<size_t>(chip)].dcwEnv(line2HwVoice(pair)).current >> Upd933::kEnvDcwShift) / 1016.0f,
            0.0f, 1.0f);
    } else {
        telemetry_.activeEnvStage.fill(-1);
    }
}

void Cz1StandaloneEngine::tickOne40kFrame(float& outL, float& outR) noexcept {
    if ((controlCounter_++ & kControlDividerMask) == 0u)
        updateControlTick();

    float sumEven = 0.0f;
    float sumOdd  = 0.0f;
    for (int chip = 0; chip < kNumAsics; ++chip) {
        if ((activeChipMask_ & static_cast<uint8_t>(1u << chip)) == 0u)
            continue;
        const float s = static_cast<float>(asic_[static_cast<size_t>(chip)].tickSample()) * (1.0f / 16384.0f);
        if ((chip & 1) == 0)
            sumEven += s;
        else
            sumOdd += s;
    }

    const float spread = std::clamp(voiceSpread_, 0.0f, 1.0f) * 0.35f;
    const float center = (sumEven + sumOdd) * (1.0f - spread);
    const float dirL   = sumEven * spread * 1.4f;
    const float dirR   = sumOdd  * spread * 1.4f;

    float rawL = 0.0f, rawR = 0.0f;
    chorus_.processSample(center, dirL, dirR, patch_.chorusOn,
                          std::clamp(patch_.chorusDepth, 0.0f, 1.0f), rawL, rawR);

    // 3.5 Hz DC-blocking high-pass filter @ 40 kHz
    constexpr float kDcR = 0.99945f;
    dcOutL_ = rawL - dcInL_ + kDcR * dcOutL_;
    dcInL_  = rawL;
    dcOutR_ = rawR - dcInR_ + kDcR * dcOutR_;
    dcInR_  = rawR;

    outL = dcOutL_;
    outR = dcOutR_;
}

void Cz1StandaloneEngine::renderFrames(float* outL, float* outR, int numFrames) noexcept {
    if (outL == nullptr || numFrames <= 0)
        return;
    if (outR == nullptr)
        outR = outL;

    const double step = Upd933::kNativeSampleRate / hostSampleRate_;
    for (int i = 0; i < numFrames; ++i) {
        resampPhase_ += step;
        while (resampPhase_ >= 1.0) {
            resampPhase_ -= 1.0;
            prev40kL_ = curr40kL_;
            prev40kR_ = curr40kR_;
            tickOne40kFrame(curr40kL_, curr40kR_);
        }
        const float frac = static_cast<float>(resampPhase_);
        const float l = prev40kL_ + (curr40kL_ - prev40kL_) * frac;
        const float r = prev40kR_ + (curr40kR_ - prev40kR_) * frac;
        outL[i] = std::isfinite(l) ? l : 0.0f;
        outR[i] = std::isfinite(r) ? r : 0.0f;
    }
}

} // namespace cz1
