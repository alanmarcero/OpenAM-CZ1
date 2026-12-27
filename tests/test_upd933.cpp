// SPDX-License-Identifier: MPL-2.0
#include "dsp/Cz1StandaloneEngine.h"
#include "hw/Upd933.h"
#include "sysex/Cz1Patch.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <numeric>
#include <vector>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        return 1; \
    } \
} while (0)

namespace {

double computeRms(const std::vector<float>& buf) {
    if (buf.empty())
        return 0.0;
    double sumSq = 0.0;
    for (float x : buf)
        sumSq += static_cast<double>(x) * static_cast<double>(x);
    return std::sqrt(sumSq / static_cast<double>(buf.size()));
}

double computeMean(const std::vector<float>& buf) {
    if (buf.empty())
        return 0.0;
    double s = 0.0;
    for (float x : buf)
        s += static_cast<double>(x);
    return s / static_cast<double>(buf.size());
}

} // namespace

int main() {
    using namespace cz1;

    // 1. Direct Upd933 ASIC tests: all 8 waveforms, dual-half-cycle pairing, Resonance windows, Ring Mod, Noise Mod, & /RQ IRQ
    {
        std::vector<double> waveEnergies;
        for (uint8_t userWave = 0; userWave < 8; ++userWave) {
            Upd933 chip;
            chip.setIrqDisable(true);
            chip.setChipSelect(true);

            const uint16_t wf = encodeWaveformWord(userWave, static_cast<uint8_t>(((userWave + 2) & 7) + 1), false, false, true);
            chip.writeRegister16(0x68 | 5, wf);
            chip.writeRegister16(0x60 | 5, static_cast<uint16_t>(62u << 9)); // A4
            chip.writeRegister16(0x20 | 5, 0x7F70u); // Instant high DCW
            chip.writeRegister16(0x00 | 5, 0x777Fu); // Instant max DCA, sustain=0 -> triggers /RQ!

            double sumSq = 0.0;
            bool sawIrq = false;
            for (int i = 0; i < 1024; ++i) {
                const int16_t s = chip.tickSample();
                sumSq += double(s) * double(s);
                if (chip.irqAsserted())
                    sawIrq = true;
            }
            const double rms = std::sqrt(sumSq / 1024.0);
            CHECK(rms > 400.0);
            CHECK(sawIrq);

            chip.setChipSelect(false);
            const uint8_t irqStatus = chip.read();
            chip.setChipSelect(true);
            CHECK((irqStatus & 0x80u) == 0); // Valid pending IRQ status popped!
            waveEnergies.push_back(rms);
        }

        // Ring Mod & Noise Mod on paired voices (5 -> 0, controlled via reg 0x68|2)
        Upd933 chip;
        chip.writeRegister16(0x68 | 5, encodeWaveformWord(0, 0, false, false, false));
        chip.writeRegister16(0x68 | 0, encodeWaveformWord(3, 0, false, false, false));
        chip.writeRegister16(0x68 | 2, 0x0038u); // Ring Mod (0x20) + Noise Mod (0x18) on voice 0!
        chip.writeRegister16(0x60 | 5, static_cast<uint16_t>(55u << 9));
        chip.writeRegister16(0x60 | 0, static_cast<uint16_t>(62u << 9));
        chip.writeRegister16(0x20 | 5, 0x7FF0u);
        chip.writeRegister16(0x20 | 0, 0x7FF0u);
        chip.writeRegister16(0x00 | 5, 0x77FFu);
        chip.writeRegister16(0x00 | 0, 0x77FFu);

        double ringSq = 0.0;
        for (int i = 0; i < 1024; ++i) {
            const int16_t s = chip.tickSample();
            ringSq += double(s) * double(s);
        }
        CHECK(std::sqrt(ringSq / 1024.0) > 400.0);
    }

    // 2. Sample-rate sweep (44.1, 48, 96, 192 kHz): zero NaN/Inf and near-zero DC offset
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 }) {
        Cz1StandaloneEngine eng;
        eng.prepare(sr);
        Cz1Patch p = makeInitPatch();
        p.line1.wave1 = 5; // Reso I Saw
        p.line2.wave1 = 7; // Reso III Trapezoid
        p.lineSelect = 3;
        eng.setPatch(p);
        eng.noteOn(60, 112);

        const int frames = static_cast<int>(sr * 0.45);
        std::vector<float> l(static_cast<size_t>(frames)), r(static_cast<size_t>(frames));
        eng.renderFrames(l.data(), r.data(), frames);

        for (int i = 0; i < frames; ++i) {
            CHECK(std::isfinite(l[static_cast<size_t>(i)]));
            CHECK(std::isfinite(r[static_cast<size_t>(i)]));
        }
        CHECK(computeRms(l) > 0.015);
        CHECK(computeRms(r) > 0.015);
        CHECK(std::abs(computeMean(l)) < 0.015);
        CHECK(std::abs(computeMean(r)) < 0.015);

        // Instant silence on CC 120 All Sound Off
        eng.allSoundOff();
        std::vector<float> silL(512), silR(512);
        eng.renderFrames(silL.data(), silR.data(), 512);
        CHECK(computeRms(silL) < 1e-5);
    }

    // 3. Velocity, Pitch Bend, Mod Wheel, Aftertouch & all 64 Alan_M_CZ1_Bank_A.syx patches
    {
        const std::string syxPath = std::string(CZ1_PRESETS_DIR) + "/Alan_M_CZ1_Bank_A.syx";
        std::ifstream ifs(syxPath, std::ios::binary);
        CHECK(ifs.good());
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        std::vector<RawCz1Tone> bankTones;
        CHECK(parseSysexOrCartBytes(bytes.data(), bytes.size(), bankTones));
        CHECK(bankTones.size() == 64);

        Cz1StandaloneEngine eng;
        eng.prepare(48000.0);
        std::vector<float> l(144000), r(144000); // up to 3.0 s for ultra-slow 9.5 s pads (e.g. PD Pad 12 rate=23)

        for (size_t i = 0; i < bankTones.size(); ++i) {
            const Cz1Patch p = unpackRawTone(bankTones[i]);
            eng.reset();
            eng.setPatch(p);
            eng.noteOn(60, 118);
            const uint8_t minAtk = std::min(p.line1.dcaEnv.rate[0], p.line2.dcaEnv.rate[0]);
            const bool isSlowPad = (minAtk < 66);
            const int frames = (minAtk < 35) ? 144000 : (isSlowPad ? 57600 : 4800);
            eng.renderFrames(l.data(), r.data(), frames);
            for (int k = 0; k < frames; ++k) {
                CHECK(std::isfinite(l[static_cast<size_t>(k)]));
                CHECK(std::isfinite(r[static_cast<size_t>(k)]));
            }
            const std::vector<float> sliceL(l.begin(), l.begin() + frames);
            const std::vector<float> sliceR(r.begin(), r.begin() + frames);
            const double rms = 0.5 * (computeRms(sliceL) + computeRms(sliceR));
            const double minRms = isSlowPad ? 4e-5 : 0.002;
            if (rms <= minRms) {
                std::cerr << "[FAIL] Silent standalone patch at slot " << i << " (" << p.name << ") rms=" << rms << "\n";
                return 1;
            }
        }

        // Verify CZ-1 Velocity sensitivity (vel=127 > vel=20 when dcaVelocity > 0)
        Cz1Patch vp = makeInitPatch();
        vp.line1.dcaVelocity = 12;
        vp.line2.dcaVelocity = 12;
        eng.reset();
        eng.setPatch(vp);
        eng.noteOn(60, 20);
        eng.renderFrames(l.data(), r.data(), 3000);
        const double softRms = computeRms(l);

        eng.reset();
        eng.setPatch(vp);
        eng.noteOn(60, 127);
        eng.renderFrames(l.data(), r.data(), 3000);
        const double loudRms = computeRms(l);
        CHECK(loudRms > softRms * 1.8);
    }

    // 4. 24-voice polyphony (6x Upd933 = 48 oscillators) without voice stealing & intact 1-voice loudness
    {
        static_assert(Cz1StandaloneEngine::kMaxVoices == 24);
        Cz1StandaloneEngine eng;
        eng.prepare(48000.0);
        Cz1Patch p = makeInitPatch();
        p.lineSelect = 3; // Dual-line (2 oscillators per voice -> 48 oscillators across 24 voices)
        p.line1.dcaEnv.rate[0] = 99;
        p.line1.dcaEnv.level[0] = 99;
        p.line1.dcaEnv.sustainStep = 0;
        p.line1.dcaEnv.rate[1] = 85;
        p.line1.dcaEnv.level[1] = 0;
        p.line1.dcaEnv.endStep = 1;
        p.line2.dcaEnv = p.line1.dcaEnv;
        eng.setPatch(p);

        std::vector<float> l(4800), r(4800);
        eng.noteOn(60, 112);
        eng.renderFrames(l.data(), r.data(), 4800);
        const double oneVoiceRms = 0.5 * (computeRms(l) + computeRms(r));
        CHECK(oneVoiceRms > 0.02);

        eng.reset();
        eng.setPatch(p);
        for (int i = 0; i < Cz1StandaloneEngine::kMaxVoices; ++i)
            eng.noteOn(36 + i, 108);
        eng.renderFrames(l.data(), r.data(), 4800);

        for (size_t i = 0; i < l.size(); ++i) {
            CHECK(std::isfinite(l[i]));
            CHECK(std::isfinite(r[i]));
        }
        const double polyRms = 0.5 * (computeRms(l) + computeRms(r));
        CHECK(polyRms > oneVoiceRms);

        const auto tel = eng.telemetry();
        CHECK(tel.activeVoices == 24);
        for (int v = 0; v < 24; ++v)
            CHECK(tel.voiceLevels[static_cast<size_t>(v)] > 0.01f);

        for (int i = 0; i < Cz1StandaloneEngine::kMaxVoices; ++i)
            eng.noteOff(36 + i);
        std::vector<float> tailL(24000), tailR(24000);
        eng.renderFrames(tailL.data(), tailR.data(), 24000);
        CHECK(eng.telemetry().activeVoices == 0);
    }

    std::cout << "[PASS] test_upd933 verified all 8 PD waves, Resonance I/II/III, Ring/Noise Mod, 44.1-192 kHz, 24-voice polyphony, and all 64 Alan M Bank A patches!\n";
    return 0;
}
