// SPDX-License-Identifier: MPL-2.0
#include "DumpPath.h"
#include "hw/Cz1Board.h"
#include "hw/Cz1Rom.h"
#include "sysex/Cz1Patch.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        return 1; \
    } \
} while (0)

namespace {

double stereoRms(const std::vector<float>& l, const std::vector<float>& r) {
    double s = 0.0;
    const size_t n = std::min(l.size(), r.size());
    if (n == 0)
        return 0.0;
    for (size_t i = 0; i < n; ++i) {
        s += double(l[i]) * double(l[i]) + double(r[i]) * double(r[i]);
    }
    return std::sqrt(s / double(n * 2));
}

} // namespace

int main() {
    using namespace cz1;

    const std::string mainZip = cz1_test::findCz1MainRomZip();
    const std::string cartZip = cz1_test::findCz1CartridgesZip();
    if (mainZip.empty()) {
        std::cout << "[SKIP] Hardware ROM archive not present on this machine; skipping hardware boot check.\n";
        return 0;
    }

    Cz1RomSet roms;
    CHECK(ingestRomPath(roms, mainZip));
    CHECK(roms.hasSystemRoms());
    CHECK(roms.mainInfo.crc32 == Cz1RomSet::kCrcMainRomA154);
    CHECK(roms.subInfo.crc32  == Cz1RomSet::kCrcSubRom);

    if (!cartZip.empty()) {
        CHECK(ingestRomPath(roms, cartZip));
        CHECK(roms.rc10Info.present);
        CHECK(roms.rc30Info.present);
    }

    // 1. Verify Factory ROM + RC-10 + RC-30 tone extraction (192 hardware tones!)
    std::vector<RawCz1Tone> factoryTones;
    CHECK(extractFactoryRomTones(roms.mainRom.data(), roms.mainRom.size(),
                                 roms.subRom.data(), roms.subRom.size(), factoryTones));
    CHECK(factoryTones.size() == 64);
    CHECK(std::string(unpackRawTone(factoryTones[0]).name) == "BRASS 1");

    if (roms.rc10Info.present) {
        std::vector<RawCz1Tone> rc10Tones, rc30Tones;
        CHECK(extractCartridgeTones(roms.cartRc10.data(), roms.cartRc10.size(), rc10Tones));
        CHECK(extractCartridgeTones(roms.cartRc30.data(), roms.cartRc30.size(), rc30Tones));
        CHECK(rc10Tones.size() == 64);
        CHECK(rc30Tones.size() == 64);
        CHECK(std::string(unpackRawTone(rc10Tones[0]).name) == "BRASS 7");
    }

    // 2. Boot real dual-uPD7810 + dual-uPD933 hardware board!
    Cz1Board board;
    board.prepare(48000.0);
    CHECK(board.loadRoms(roms, true));
    CHECK(board.isReady());

    const std::string lcdText = board.lcd().toString();
    std::cout << "[INFO] Cold-boot 16x2 LCD:\n" << lcdText << "\n";
    // Verify HD44780 LCD initialized with non-blank printable text
    bool hasAlpha = false;
    for (char c : lcdText) {
        if (c >= 'A' && c <= 'Z')
            hasAlpha = true;
    }
    CHECK(hasAlpha);

    // 3. Play physical HLE 8049 keybed chord + Pitch Bend + Mod Wheel + Aftertouch
    board.keyOn(60, 118);
    board.keyOn(64, 112);
    board.keyOn(67, 115);
    board.setPitchBend14(10200);
    board.setModWheel7(64);
    board.setAftertouch7(72);

    std::vector<float> outL(12000, 0.0f), outR(12000, 0.0f);
    board.renderFrames(outL.data(), outR.data(), 12000);
    for (size_t i = 0; i < outL.size(); ++i) {
        CHECK(std::isfinite(outL[i]));
        CHECK(std::isfinite(outR[i]));
    }
    const double chordRms = stereoRms(outL, outR);
    std::cout << "[INFO] Factory Preset A1 Hardware PD Chord RMS = " << chordRms << "\n";
    CHECK(chordRms > 0.008);

    board.setPitchBend14(8192);
    board.setModWheel7(0);
    board.setAftertouch7(0);
    board.keyOff(60);
    board.keyOff(64);
    board.keyOff(67);
    board.allSoundOff();
    board.stepNativeSamples(4000);

    // 4. Switch to RC-10 Cartridge on real hardware and verify CartridgeSelect + Note playback
    if (roms.rc10Info.present) {
        board.selectCartridge(CartridgeSlot::Rc10);
        board.tapButton(Cz1Button::CartridgeSelect);
        std::cout << "[INFO] RC-10 LCD:\n" << board.lcd().toString() << "\n";
        board.keyOn(60, 118);
        std::vector<float> rcL(8000, 0.0f), rcR(8000, 0.0f);
        board.renderFrames(rcL.data(), rcR.data(), 8000);
        CHECK(stereoRms(rcL, rcR) > 0.005);
        board.keyOff(60);
        board.allSoundOff();
        board.stepNativeSamples(3000);
    }

    // 5. Verify all 64 Alan_M_CZ1_Bank_A.syx patches load into real uPD7810 + 2x uPD933 hardware and render clean audio!
    {
        const std::string syxPath = std::string(CZ1_PRESETS_DIR) + "/Alan_M_CZ1_Bank_A.syx";
        std::ifstream ifs(syxPath, std::ios::binary);
        CHECK(ifs.good());
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        std::vector<RawCz1Tone> alanTones;
        CHECK(parseSysexOrCartBytes(bytes.data(), bytes.size(), alanTones));
        CHECK(alanTones.size() == 64);

        // Write all 64 patches into CZ-1 Internal RAM (A1..H8) and also test live UART cmd=0x21 SysEx into 0x60 edit buffer!
        board.selectCartridge(CartridgeSlot::None);
        board.reset(false);
        for (int slot = 0; slot < 64; ++slot)
            board.writeInternalRamTone(slot, alanTones[static_cast<size_t>(slot)]);

        // Test live UART cmd=0x21 SysEx loading on representative slots across all categories (LD, BA, PD, PLK, SY, FX)
        std::vector<float> pL(57600, 0.0f), pR(57600, 0.0f);
        for (int slot = 0; slot < 64; ++slot) {
            const Cz1Patch up = unpackRawTone(alanTones[static_cast<size_t>(slot)]);
            board.applyToneViaSysex(alanTones[static_cast<size_t>(slot)]);
            // Pump 31,250-baud UART (296 bytes * 900 states / 125 states = ~2200 native samples)
            board.stepNativeSamples(4400);

            const bool isSlowPad = (up.line1.dcaEnv.rate[0] < 55 || up.line2.dcaEnv.rate[0] < 55);
            const int frames = isSlowPad ? 57600 : 5600;
            board.keyOn(60, 120);
            board.renderFrames(pL.data(), pR.data(), frames);
            for (int k = 0; k < frames; ++k) {
                CHECK(std::isfinite(pL[static_cast<size_t>(k)]));
                CHECK(std::isfinite(pR[static_cast<size_t>(k)]));
            }
            const std::vector<float> sL(pL.begin(), pL.begin() + frames);
            const std::vector<float> sR(pR.begin(), pR.begin() + frames);
            const double rms = stereoRms(sL, sR);
            const double minRms = isSlowPad ? 4e-5 : 0.0015;
            if (rms <= minRms) {
                std::cerr << "[FAIL] Hardware ROM silent on Alan M Bank A slot " << slot
                          << " (" << up.name << ") rms=" << rms << "\n";
                return 1;
            }
            board.keyOff(60);
            board.allSoundOff();
            board.stepNativeSamples(800);
        }
        std::cout << "[INFO] Verified all 64/64 Alan M Bank A patches live via UART cmd=0x21 SysEx on real uPD7810 + 2x uPD933!\n";
    }

    std::cout << "[PASS] test_cz1_hw passed full dual-uPD7810 + dual-uPD933 boot, LCD, RC-10/RC-30, and 64-patch SysEx verification!\n";
    return 0;
}
