// SPDX-License-Identifier: MPL-2.0
#include "hw/Cz1Board.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(_M_X64) || defined(_M_IX86) || defined(__i386__) || defined(__x86_64__)
 #include <immintrin.h>
 #include <pmmintrin.h>
 #include <xmmintrin.h>
#endif

namespace cz1 {

Cz1Board::Cz1Board() {
    for (int i = 0; i < 64; ++i)
        volumeLut_[static_cast<size_t>(i)] = std::pow(2.0f, static_cast<float>(i) / 63.0f) - 1.0f;

    keyMatrix_.fill(0xFFu);
    keyMatrix_[11] = 0xEFu; // KC11 bit 4 = 0 -> Memory Protect OFF (MainROM 0x51BA)
    cartRam_.fill(0xFFu);
    midiTxBuf_.reserve(1024);
    wireBuses();
    prepare(48000.0);
}

void Cz1Board::prepare(double hostSampleRate) noexcept {
    hostSampleRate_ = std::max(8000.0, hostSampleRate);
    chorus_.prepare(Upd933::kNativeSampleRate);
    resampPhase_ = 0.0;
    prev40kL_ = prev40kR_ = curr40kL_ = curr40kR_ = 0.0f;
}

void Cz1Board::wireBuses() {
    mainCpu_.setFastMemory(mainRom_.data(), static_cast<uint32_t>(mainRom_.size()),
                           mainRam_.data(), 0x8000u, static_cast<uint32_t>(mainRam_.size()));
    subCpu_.setFastMemory(subRom_.data(), static_cast<uint32_t>(subRom_.size()),
                          subRam_.data(), 0x4000u, static_cast<uint32_t>(subRam_.size()));

    // Main CPU (uPD7810 @ 15 MHz)
    mainCpu_.onMemRead  = [this](uint16_t addr) { return mainMemRead(addr); };
    mainCpu_.onMemWrite = [this](uint16_t addr, uint8_t d) { mainMemWrite(addr, d); };
    mainCpu_.onPortRead = [this](CpuUpd7810::Port port) -> uint8_t {
        if (port == CpuUpd7810::Port::A) {
            uint8_t d = 0xFFu;
            // HD44780 drives data bus only when Enable (~PB.7) and RW (PB.6) are active
            if (((~mainPbOut_) & 0x80u) != 0 && (mainPbOut_ & 0x40u) != 0)
                d &= lcd_.readDataBus();
            // Cartridge drives data bus when /CART_OE (PB.2) is active-low
            if ((mainPbOut_ & 0x04u) == 0 && cartSlot_ != CartridgeSlot::None) {
                const uint16_t ca = static_cast<uint16_t>(cartAddr_ & 0x3FFFu);
                if (cartSlot_ == CartridgeSlot::Rc10)      d &= cartRc10_[ca];
                else if (cartSlot_ == CartridgeSlot::Rc30) d &= cartRc30_[ca];
                else                                       d &= cartRam_[ca];
            }
            return d;
        }
        if (port == CpuUpd7810::Port::B) {
            return static_cast<uint8_t>((syncFlag_ ? 0x01u : 0x00u) | 0xFEu);
        }
        if (port == CpuUpd7810::Port::C) {
            uint8_t v = 0xCFu;
            if (cont49_) v |= 0x10u;
            if (sync49_) v |= 0x20u;
            return v;
        }
        return 0xFFu;
    };
    mainCpu_.onPortWrite = [this](CpuUpd7810::Port port, uint8_t d) {
        if (port == CpuUpd7810::Port::A) {
            lcd_.setDataBus(d);
            mainPaOut_ = d;
            return;
        }
        if (port == CpuUpd7810::Port::B) {
            if ((d ^ mainPbOut_) & 0x04u)
                subCpu_.setIrqLine(CpuUpd7810::IrqLine::Int1, (d & 0x04u) != 0);

            // Writable RA-6 RAM cartridge strobe (RC-10 and RC-30 are read-only ROM cartridges)
            if ((d & 0x10u) != 0 && (mainPbOut_ & 0x10u) == 0 && (mainPbOut_ & 0x40u) != 0) {
                if (cartSlot_ == CartridgeSlot::CustomRam)
                    cartRam_[cartAddr_ & 0x3FFFu] = mainPaOut_;
            }

            const bool eHigh = ((~d) & 0x80u) != 0;
            const bool rw    = (d & 0x40u) != 0;
            const bool rs    = (d & 0x20u) != 0;
            lcd_.setPins(rs, rw, eHigh);

            const uint8_t prevPb = mainPbOut_;
            mainPbOut_ = d;
            // When MainCPU drops PB.1 from 1 -> 0 in INTF2 ISR, advance HLE keybed scanner to Byte 2
            if ((prevPb & 0x02u) != 0 && (d & 0x02u) == 0 && keyPhase_ == 2)
                sync49_ = 1;
            return;
        }
        if (port == CpuUpd7810::Port::C) {
            mainPcOut_ = d;
        }
    };
    mainCpu_.onAdcRead = [this](uint8_t ch) -> uint8_t {
        if (ch == 0) return anPitchWheel_;
        if (ch == 1) return anModWheel_;
        if (ch == 2) return anAftertouch_;
        return 0x80u;
    };
    mainCpu_.onSerialTxByte = [this](uint8_t b) {
        if (midiTxBuf_.size() < 32768u)
            midiTxBuf_.push_back(b);
        // Immediately satisfy serial TX empty interrupt so multi-byte MIDI/SysEx dumps run without blocking
        mainCpu_.state().irr |= CpuUpd7810::kIntFST;
    };

    // Sub CPU (uPD7810 @ 15 MHz)
    subCpu_.onMemRead  = [this](uint16_t addr) { return subMemRead(addr); };
    subCpu_.onMemWrite = [this](uint16_t addr, uint8_t d) { subMemWrite(addr, d); };
    subCpu_.onPortRead = [this](CpuUpd7810::Port port) -> uint8_t {
        if (port == CpuUpd7810::Port::B) {
            // Active-low /RQ0 on PB0 and /RQ1 on PB1
            uint8_t v = 0xFCu;
            if (!asic_[0].irqAsserted()) v |= 0x01u;
            if (!asic_[1].irqAsserted()) v |= 0x02u;
            return v;
        }
        if (port == CpuUpd7810::Port::C) {
            uint8_t v = 0xF9u;
            if (syncFlag_)               v |= 0x02u;
            if (mainPbOut_ & 0x08u)      v |= 0x04u;
            return v;
        }
        return 0xFFu;
    };
    subCpu_.onPortWrite = [this](CpuUpd7810::Port port, uint8_t d) {
        if (port == CpuUpd7810::Port::A) {
            if ((d & 0x80u) == 0)
                activeToneLed_ = static_cast<int>((d >> 4) & 0x07u);
            return;
        }
        if (port == CpuUpd7810::Port::B) {
            subPbOut_ = d;
            const bool idHigh  = (d & 0x20u) != 0;
            const bool cs0High = (d & 0x04u) != 0;
            const bool cs1High = (d & 0x08u) != 0;
            asicMute_ = (d & 0x40u) != 0;
            asic_[0].setIrqDisable(idHigh);
            asic_[1].setIrqDisable(idHigh);
            asic_[0].setChipSelect(cs0High);
            asic_[1].setChipSelect(cs1High);
            refreshSubAsicIrq();
            return;
        }
        if (port == CpuUpd7810::Port::C) {
            if ((d & 0x01u) == 0)
                activeBankLed_ = static_cast<int>((d >> 5) & 0x07u);
        }
    };

    asic_[0].onIrqChanged = [this](bool) { refreshSubAsicIrq(); };
    asic_[1].onIrqChanged = [this](bool) { refreshSubAsicIrq(); };
    asic_[0].setNoiseSeed(0x1ACEB00Cu);
    asic_[1].setNoiseSeed(0x5BD1E995u);
}

void Cz1Board::refreshSubAsicIrq() noexcept {
    const bool anyIrq = asic_[0].irqAsserted() || asic_[1].irqAsserted();
    subCpu_.setIrqLine(CpuUpd7810::IrqLine::Int2, anyIrq);
}

uint8_t Cz1Board::mainMemRead(uint16_t addr) const noexcept {
    if (addr < 0x8000u)
        return mainRom_[addr];
    if (addr < 0xA000u)
        return mainRam_[addr - 0x8000u];
    if (addr >= 0xC000u && addr < 0xE000u) {
        const uint8_t reg = static_cast<uint8_t>(addr & 0x0Fu);
        if (reg == 0x02u)
            return subToMain_;
        if (reg == 0x04u) {
            const uint8_t row = static_cast<uint8_t>(mainPaOut_ & 0x0Fu);
            if (row == 12u) {
                // bit 0: active-low cartridge sense (0 = inserted, 1 = empty)
                // bit 1: 1 = CZ-1 keyboard model (0 = MZ-1 rack)
                const uint8_t cartBit = (cartSlot_ != CartridgeSlot::None) ? 0x00u : 0x01u;
                return static_cast<uint8_t>(0xFCu | 0x02u | cartBit);
            }
            return keyMatrix_[row];
        }
        if (reg == 0x0Du) {
            auto* self = const_cast<Cz1Board*>(this);
            const uint8_t out = static_cast<uint8_t>(~self->keyCurByte_);
            if (self->keyPhase_ == 1) {
                // Load Byte 2 (velocity) immediately and keep sync49_ = 1 (PB.1 is held-key gate, not byte strobe!)
                if (self->keyTail_ != self->keyHead_) {
                    self->keyCurByte_ = self->keyFifo_[self->keyTail_];
                    self->keyTail_ = (self->keyTail_ + 1u) & (kKeyFifoSize - 1u);
                } else {
                    self->keyCurByte_ = 0;
                }
                self->keyPhase_ = 2;
                self->sync49_ = 1;
            } else if (self->keyPhase_ == 2) {
                if (self->keyTail_ != self->keyHead_) {
                    // Chain next 2-byte key packet while cont49_ stays 0 (0x714E loops back to 0x7110)
                    self->keyCurByte_ = self->keyFifo_[self->keyTail_];
                    self->keyTail_ = (self->keyTail_ + 1u) & (kKeyFifoSize - 1u);
                    self->keyPhase_ = 1;
                    self->cont49_ = 0;
                    self->sync49_ = 1;
                } else {
                    self->keyPhase_ = 0;
                    self->cont49_ = 1;
                    self->sync49_ = 1;
                    self->mainCpu_.setIrqLine(CpuUpd7810::IrqLine::Int2, false);
                }
            }
            return out;
        }
    }
    return 0xFFu;
}

void Cz1Board::mainMemWrite(uint16_t addr, uint8_t data) noexcept {
    if (addr >= 0x8000u && addr < 0xA000u) {
        mainRam_[addr - 0x8000u] = data;
        return;
    }
    if (addr >= 0xB000u && addr < 0xC000u) {
        volumeReg_ = data;
        return;
    }
    if (addr >= 0xC000u && addr < 0xE000u) {
        const uint8_t reg = static_cast<uint8_t>(addr & 0x0Fu);
        switch (reg) {
            case 0x00u:
                mainToSub_[0] = data;
                syncFlag_ = 1;
                return;
            case 0x01u:
                mainToSub_[1] = data;
                return;
            case 0x05u:
                syncFlag_ = 0;
                return;
            case 0x06u:
                mainCpu_.setIrqLine(CpuUpd7810::IrqLine::Int1, false);
                return;
            case 0x07u: case 0x08u: case 0x09u: case 0x0Au: case 0x0Bu:
                ledLatches_[reg - 0x07u] = data;
                return;
            case 0x0Cu:
                stereoReg_ = data;
                return;
            case 0x0Eu:
                cartAddr_ = static_cast<uint16_t>((cartAddr_ & 0x3F00u) | (uint8_t(~data)));
                return;
            case 0x0Fu:
                cartAddr_ = static_cast<uint16_t>((cartAddr_ & 0x00FFu) | ((uint16_t(~data) & 0x3Fu) << 8));
                return;
            default:
                return;
        }
    }
}

uint8_t Cz1Board::subMemRead(uint16_t addr) noexcept {
    if (addr < 0x4000u)
        return subRom_[addr];
    if (addr < 0x8000u)
        return subRam_[addr - 0x4000u];
    if (addr < 0xA000u)
        return static_cast<uint8_t>(asic_[0].read() & asic_[1].read());
    if (addr < 0xC000u)
        return mainToSub_[1];
    if (addr < 0xE000u) {
        syncFlag_ = 0;
        return mainToSub_[0];
    }
    return 0xFFu;
}

void Cz1Board::subMemWrite(uint16_t addr, uint8_t data) noexcept {
    if (addr >= 0x4000u && addr < 0x8000u) {
        subRam_[addr - 0x4000u] = data;
        return;
    }
    if (addr >= 0x8000u && addr < 0xA000u) {
        asic_[0].write(data);
        asic_[1].write(data);
        refreshSubAsicIrq();
        return;
    }
    if (addr >= 0xA000u && addr < 0xC000u) {
        subToMain_ = data;
        return;
    }
    if (addr >= 0xC000u && addr < 0xE000u) {
        mainCpu_.setIrqLine(CpuUpd7810::IrqLine::Int1, true);
    }
}

bool Cz1Board::loadRoms(const Cz1RomSet& roms, bool coldBootInitialize,
                        const uint8_t* preformattedNvram, size_t preformattedNvramLen) {
    if (!roms.hasSystemRoms())
        return false;
    mainRom_ = roms.mainRom;
    subRom_  = roms.subRom;
    hasRc10_ = roms.rc10Info.present;
    hasRc30_ = roms.rc30Info.present;
    if (hasRc10_) cartRc10_ = roms.cartRc10;
    if (hasRc30_) cartRc30_ = roms.cartRc30;
    if (roms.customCartInfo.present) cartRam_ = roms.cartCustom;

    romsLoaded_ = true;
    hasFormattedSnapshot_ = false;
    if (preformattedNvram != nullptr && preformattedNvramLen == (0x2000u + 0x4000u)) {
        std::memcpy(formattedMainRam_.data(), preformattedNvram, 0x2000u);
        std::memcpy(formattedSubRam_.data(), preformattedNvram + 0x2000u, 0x4000u);
        hasFormattedSnapshot_ = true;
    }
    reset(coldBootInitialize);
    return true;
}

void Cz1Board::selectCartridge(CartridgeSlot slot, const uint8_t* custom16k) {
    if (slot == CartridgeSlot::Rc10 && !hasRc10_) {
        cartSlot_ = CartridgeSlot::None;
        return;
    }
    if (slot == CartridgeSlot::Rc30 && !hasRc30_) {
        cartSlot_ = CartridgeSlot::None;
        return;
    }
    if (slot == CartridgeSlot::CustomRam && custom16k != nullptr)
        std::memcpy(cartRam_.data(), custom16k, 0x4000u);
    cartSlot_ = slot;
}

void Cz1Board::reset(bool runSystemInitialize) {
    mainCpu_.reset();
    subCpu_.reset();
    asic_[0].reset();
    asic_[1].reset();
    lcd_.reset();
    chorus_.reset();

    mainToSub_[0] = mainToSub_[1] = 0;
    subToMain_ = 0;
    syncFlag_ = 0;
    subCycleDebt_ = 0;
    mainPaOut_ = mainPbOut_ = mainPcOut_ = subPbOut_ = 0xFFu;
    keyMatrix_.fill(0xFFu);
    keyMatrix_[11] = 0xEFu; // KC11 bit 4 = 0 -> Memory Protect OFF (MainROM 0x51BA)
    ledLatches_.fill(0);
    anPitchWheel_ = 0x80u;
    anModWheel_ = 0x00u;
    anAftertouch_ = 0xFFu;
    volumeReg_ = 0x00u;
    stereoReg_ = 0x00u;
    asicMute_ = false;
    cartAddr_ = 0;

    keyHead_ = keyTail_ = 0;
    keyPhase_ = 0;
    cont49_ = 1;
    sync49_ = 1;
    keyHeld_.fill(false);
    midiRxHead_ = midiRxTail_ = 0;
    midiRxCooldownStates_ = 0;
    midiTxBuf_.clear();

    if (!romsLoaded_)
        return;

    if (runSystemInitialize) {
        if (hasFormattedSnapshot_) {
            mainRam_ = formattedMainRam_;
            subRam_  = formattedSubRam_;
            for (int chunk = 0; chunk < 24; ++chunk) {
                stepNativeSamples(4000);
                if (!asicMute_ && chunk >= 8)
                    break;
            }
            stepNativeSamples(4000);
            mainRam_[0x0040] &= static_cast<uint8_t>(~0x04u);
            mainCpu_.state().iram[0x40] &= static_cast<uint8_t>(~0x04u);
            midiTxBuf_.clear();
            return;
        }

        mainRam_.fill(0x00u);
        subRam_.fill(0x00u);

        // Hold INITIALIZE (KC7 bit 0) across power-on, then press YES (KC4 bit 1) to let the
        // authentic factory ROM format MainRAM + SubRAM (all 64 internal RAM tones + op memories)!
        setButton(Cz1Button::Initialize, true);
        stepNativeSamples(14000);
        setButton(Cz1Button::CursorRight, true); // YES
        stepNativeSamples(16000);
        setButton(Cz1Button::CursorRight, false);
        setButton(Cz1Button::Initialize, false);

        // Step past the ~1.5 s "SYSTEM INITIALIZED !!" banner until firmware enters normal play loop
        for (int chunk = 0; chunk < 40; ++chunk) {
            stepNativeSamples(4000);
            const std::string scr = lcd_.toString();
            if (scr.find("INITIALIZE") == std::string::npos && !asicMute_)
                break;
        }
        stepNativeSamples(4000);

        // Enable MIDI System Exclusive reception by default (MainROM 0x2FB2 checks (V:40h) bit 2 == 0)
        mainRam_[0x0040] &= static_cast<uint8_t>(~0x04u);
        mainCpu_.state().iram[0x40] &= static_cast<uint8_t>(~0x04u);

        formattedMainRam_ = mainRam_;
        formattedSubRam_  = subRam_;
        hasFormattedSnapshot_ = true;
        midiTxBuf_.clear();
    } else {
        for (int chunk = 0; chunk < 24; ++chunk) {
            stepNativeSamples(4000);
            if (!asicMute_ && chunk >= 8)
                break;
        }
        stepNativeSamples(4000);
        mainRam_[0x0040] &= static_cast<uint8_t>(~0x04u);
        mainCpu_.state().iram[0x40] &= static_cast<uint8_t>(~0x04u);
        midiTxBuf_.clear();
    }
}

void Cz1Board::pumpKeyScanner() noexcept {
    if (keyPhase_ != 0 || keyTail_ == keyHead_)
        return;
    // Wait until MainCPU has initialized its key ring buffer pointers at 0x8150..0x8153 and unmasked INTF2
    if ((mainCpu_.state().mkl & 0x10u) != 0 || mainCpu_.state().iff == 0)
        return;

    keyCurByte_ = keyFifo_[keyTail_];
    keyTail_ = (keyTail_ + 1u) & (kKeyFifoSize - 1u);
    keyPhase_ = 1;
    cont49_ = 0;
    sync49_ = 1;
    mainCpu_.setIrqLine(CpuUpd7810::IrqLine::Int2, false);
    mainCpu_.setIrqLine(CpuUpd7810::IrqLine::Int2, true);
}

void Cz1Board::pumpMidiRx() noexcept {
    if (midiRxCooldownStates_ > 0 || midiRxTail_ == midiRxHead_)
        return;
    // Deliver next MIDI byte once MainCPU enables UART RX (SMH bit 3) and unmasks INTSR (MKH bit 1 == 0)
    const auto& st = mainCpu_.state();
    if ((st.smh & 0x08u) == 0 || (st.mkh & 0x02u) != 0 || (st.irr & CpuUpd7810::kIntFSR) != 0)
        return;

    const uint8_t byte = midiRxBuf_[midiRxTail_];
    midiRxTail_ = (midiRxTail_ + 1u) & (kMidiRxCap - 1u);
    mainCpu_.injectSerialRxByte(byte);
    // 31,250 baud = 320 us/byte = 1,600 machine states @ 5 MHz (use 900 states for snappy SysEx while safe for ISR)
    midiRxCooldownStates_ = 900;
}

void Cz1Board::tickOne40kFrame(float& outL, float& outR) noexcept {
    if (!romsLoaded_) {
        outL = outR = 0.0f;
        return;
    }

    pumpKeyScanner();

    int mainStates = 0;
    while (mainStates < kStatesPer40kHz) {
        pumpMidiRx();
        const int dm = mainCpu_.step();
        mainStates += dm;
        if (midiRxCooldownStates_ > 0)
            midiRxCooldownStates_ = std::max(0, midiRxCooldownStates_ - dm);

        subCycleDebt_ += dm;
        while (subCycleDebt_ > 0)
            subCycleDebt_ -= subCpu_.step();
    }

    const int16_t raw0 = asic_[0].tickSample();
    const int16_t raw1 = asic_[1].tickSample();
    if (asicMute_) {
        outL = outR = 0.0f;
        return;
    }

    const float vca = volumeLut_[static_cast<size_t>((~volumeReg_) & 0x3Fu)];
    constexpr float kNorm = 1.0f / 18000.0f;
    const float s0 = static_cast<float>(raw0) * kNorm * vca;
    const float s1 = static_cast<float>(raw1) * kNorm * vca;

    // 0xC00C stereo_w:
    // bit 0: chip #0 routing (0 = center, 1 = hard left)
    // bit 1: chip #1 routing (0 = center, 1 = hard right)
    // bit 2: center stereo chorus (0 = ON, 1 = OFF)
    float center = 0.0f, dirL = 0.0f, dirR = 0.0f;
    if (stereoReg_ & 0x01u) dirL += s0; else center += s0;
    if (stereoReg_ & 0x02u) dirR += s1; else center += s1;
    const bool chorusOn = (stereoReg_ & 0x04u) == 0;

    float rawL = 0.0f, rawR = 0.0f;
    chorus_.processSample(center, dirL, dirR, chorusOn, 0.70f, rawL, rawR);

    constexpr float kDcR = 0.99945f;
    dcOutL_ = rawL - dcInL_ + kDcR * dcOutL_;
    dcInL_  = rawL;
    dcOutR_ = rawR - dcInR_ + kDcR * dcOutR_;
    dcInR_  = rawR;

    outL = dcOutL_;
    outR = dcOutR_;
}

void Cz1Board::stepNativeSamples(int numNativeSamples) noexcept {
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < numNativeSamples; ++i)
        tickOne40kFrame(l, r);
    prev40kL_ = curr40kL_ = l;
    prev40kR_ = curr40kR_ = r;
}

void Cz1Board::renderFrames(float* outL, float* outR, int numFrames) noexcept {
    if (numFrames <= 0)
        return;
    if (!romsLoaded_) {
        std::fill_n(outL, numFrames, 0.0f);
        std::fill_n(outR, numFrames, 0.0f);
        return;
    }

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
        outL[i] = prev40kL_ + (curr40kL_ - prev40kL_) * frac;
        outR[i] = prev40kR_ + (curr40kR_ - prev40kR_) * frac;
    }
}

void Cz1Board::setButton(Cz1Button btn, bool pressed) noexcept {
    if (btn == Cz1Button::PresetSelect) {
        // On CZ-1, PRESET vs INTERNAL vs CARTRIDGE cycles or uses Cartridge/Bank buttons;
        // if Cartridge mode is active, tapping Cartridge exits to Preset/Internal.
        if (pressed && (ledLatches_[2] & 0x20u) != 0)
            setButton(Cz1Button::CartridgeSelect, true);
        else if (!pressed)
            setButton(Cz1Button::CartridgeSelect, false);
        return;
    }
    if (btn == Cz1Button::InternalSelect) {
        setButton(Cz1Button::BankE, pressed);
        return;
    }

    const uint8_t idx = static_cast<uint8_t>(btn);
    if (idx >= 64u)
        return;
    // Buttons 0..63 map 6-per-row across KC0..KC10 (rows 0..10, bits 0..5), and 60..63 map to KC11 bits 0..3
    uint8_t row = 0;
    uint8_t bit = 0;
    if (idx < 66u) {
        row = static_cast<uint8_t>(idx / 6u);
        bit = static_cast<uint8_t>(idx % 6u);
    }
    if (row >= 12u)
        return;
    if (pressed)
        keyMatrix_[row] &= static_cast<uint8_t>(~(1u << bit));
    else
        keyMatrix_[row] |= static_cast<uint8_t>(1u << bit);
}

void Cz1Board::tapButton(Cz1Button btn, int hold40kSamples, int post40kSamples) noexcept {
    setButton(btn, true);
    stepNativeSamples(hold40kSamples);
    setButton(btn, false);
    stepNativeSamples(post40kSamples);
}

void Cz1Board::keyOn(uint8_t midiNote, uint8_t velocity) noexcept {
    if (velocity == 0) {
        keyOff(midiNote);
        return;
    }
    const uint8_t clamped = std::clamp<uint8_t>(midiNote, 17u, 113u);
    keyHeld_[clamped & 0x7Fu] = true;
    const size_t next1 = (keyHead_ + 1u) & (kKeyFifoSize - 1u);
    const size_t next2 = (next1 + 1u) & (kKeyFifoSize - 1u);
    if (next1 == keyTail_ || next2 == keyTail_)
        return;

    const uint8_t b1 = static_cast<uint8_t>(0x80u | ((0x71u - clamped) & 0x7Fu));
    const uint8_t b2 = static_cast<uint8_t>(std::clamp<int>(velocity >> 1, 1, 63));
    keyFifo_[keyHead_] = b1;
    keyFifo_[next1]    = b2;
    keyHead_ = next2;
}

void Cz1Board::keyOff(uint8_t midiNote) noexcept {
    const uint8_t clamped = std::clamp<uint8_t>(midiNote, 17u, 113u);
    keyHeld_[clamped & 0x7Fu] = false;
    const size_t next1 = (keyHead_ + 1u) & (kKeyFifoSize - 1u);
    const size_t next2 = (next1 + 1u) & (kKeyFifoSize - 1u);
    if (next1 == keyTail_ || next2 == keyTail_)
        return;

    const uint8_t b1 = static_cast<uint8_t>((0x71u - clamped) & 0x7Fu);
    keyFifo_[keyHead_] = b1;
    keyFifo_[next1]    = 0x00u;
    keyHead_ = next2;
}

void Cz1Board::setPitchBend14(int value14) noexcept {
    const int clamped = std::clamp(value14, 0, 16383);
    anPitchWheel_ = static_cast<uint8_t>(clamped >> 6);
}

void Cz1Board::setModWheel7(int value7) noexcept {
    const int clamped = std::clamp(value7, 0, 127);
    anModWheel_ = static_cast<uint8_t>((clamped * 255) / 127);
}

void Cz1Board::setAftertouch7(int value7) noexcept {
    const int clamped = std::clamp(value7, 0, 127);
    anAftertouch_ = static_cast<uint8_t>(255 - (clamped * 255) / 127);
}

void Cz1Board::setSustainPedal(bool down) noexcept {
    if (down)
        keyMatrix_[11] &= static_cast<uint8_t>(~0x20u);
    else
        keyMatrix_[11] |= 0x20u;
}

void Cz1Board::setMemoryProtect(bool protectOn) noexcept {
    // Verified at MainROM 0x51BA (ONI A, 10h): bit 4 == 1 is PROTECTED, bit 4 == 0 is WRITABLE
    if (protectOn)
        keyMatrix_[11] |= 0x10u;
    else
        keyMatrix_[11] &= static_cast<uint8_t>(~0x10u);
}

void Cz1Board::allNotesOff() noexcept {
    setSustainPedal(false);
    for (uint8_t n = 17; n <= 113; ++n) {
        if (keyHeld_[n])
            keyOff(n);
    }
    // Also send MIDI All Notes Off on basic channel 1 so any MIDI-triggered voices release
    const uint8_t cc123[3] = { 0xB0u, 123u, 0u };
    pushMidiBytes(cc123, 3);
}

void Cz1Board::allSoundOff() noexcept {
    allNotesOff();
    // Silence all 16 ASIC DCA envelopes immediately while letting firmware catch up
    for (int c = 0; c < 2; ++c) {
        for (uint8_t v = 0; v < 8; ++v)
            asic_[static_cast<size_t>(c)].writeRegister16(v, 0xFF80u); // instant down to 0 + sustain
    }
    chorus_.reset();
    prev40kL_ = prev40kR_ = curr40kL_ = curr40kR_ = 0.0f;
    dcInL_ = dcOutL_ = dcInR_ = dcOutR_ = 0.0f;
}

void Cz1Board::pushMidiBytes(const uint8_t* bytes, size_t len) noexcept {
    if (bytes == nullptr)
        return;
    for (size_t i = 0; i < len; ++i) {
        const size_t next = (midiRxHead_ + 1u) & (kMidiRxCap - 1u);
        if (next == midiRxTail_)
            break;
        midiRxBuf_[midiRxHead_] = bytes[i];
        midiRxHead_ = next;
    }
}

void Cz1Board::popMidiOutBytes(std::vector<uint8_t>& out) noexcept {
    out.clear();
    out.swap(midiTxBuf_);
}

RawCz1Tone Cz1Board::readActiveEditTone() const noexcept {
    // Verified at MainROM 0x173F..0x1748: Edit buffer lives at MainRAM 0x8880 (offset 0x0880) + name at 0x8D50 (0x0D50)
    RawCz1Tone t{};
    std::memcpy(t.tone.data(), mainRam_.data() + 0x0880u, 128u);
    std::memcpy(t.name.data(), mainRam_.data() + 0x0D50u, 16u);
    return t;
}

void Cz1Board::writeInternalRamTone(int slot0to63, const RawCz1Tone& tone) noexcept {
    const size_t idx = static_cast<size_t>(std::clamp(slot0to63, 0, 63));
    std::memcpy(subRam_.data() + idx * 128u, tone.tone.data(), 128u);
    std::memcpy(mainRam_.data() + 0x0900u + idx * 16u, tone.name.data(), 16u);
}

RawCz1Tone Cz1Board::readInternalRamTone(int slot0to63) const noexcept {
    const size_t idx = static_cast<size_t>(std::clamp(slot0to63, 0, 63));
    RawCz1Tone t{};
    std::memcpy(t.tone.data(), subRam_.data() + idx * 128u, 128u);
    std::memcpy(t.name.data(), mainRam_.data() + 0x0900u + idx * 16u, 16u);
    return t;
}

void Cz1Board::applyToneViaSysex(const RawCz1Tone& tone) noexcept {
    // Also mirror directly into Edit Buffer (0x8880 / 0x8D50) and send 0x60 edit-buffer SysEx
    const uint8_t basicCh = static_cast<uint8_t>(mainRam_[0x0041] & 0x0Fu);
    const auto syx = encodeSingleSysex(tone, 0x60u, basicCh, true);
    pushMidiBytes(syx.data(), syx.size());
}

std::vector<uint8_t> Cz1Board::saveNvram() const {
    std::vector<uint8_t> out(0x2000u + 0x4000u);
    std::memcpy(out.data(), mainRam_.data(), 0x2000u);
    std::memcpy(out.data() + 0x2000u, subRam_.data(), 0x4000u);
    return out;
}

bool Cz1Board::loadNvram(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len != (0x2000u + 0x4000u))
        return false;
    std::memcpy(mainRam_.data(), data, 0x2000u);
    std::memcpy(subRam_.data(), data + 0x2000u, 0x4000u);
    return true;
}

bool Cz1Board::hasActiveAudio() const noexcept {
    if (asicMute_)
        return false;
    for (int c = 0; c < 2; ++c) {
        for (int v = 0; v < 8; ++v) {
            const auto& dca = asic_[static_cast<size_t>(c)].dcaEnv(v);
            if ((dca.current >> Upd933::kEnvDcaShift) > 1u)
                return true;
            if (dca.current != dca.target && (dca.target >> Upd933::kEnvDcaShift) > 1u)
                return true;
        }
    }
    return false;
}

int Cz1Board::activeVoiceCount() const noexcept {
    int count = 0;
    for (int v = 0; v < 4; ++v) {
        const uint32_t a0 = std::max(asic_[0].dcaEnv(v * 2 + 1).current, asic_[0].dcaEnv(v * 2).current);
        const uint32_t a1 = std::max(asic_[1].dcaEnv(v * 2 + 1).current, asic_[1].dcaEnv(v * 2).current);
        if ((a0 >> Upd933::kEnvDcaShift) > 1u)
            ++count;
        if ((a1 >> Upd933::kEnvDcaShift) > 1u)
            ++count;
    }
    return count;
}

std::array<float, 8> Cz1Board::voiceLevels() const noexcept {
    std::array<float, 8> lv{};
    for (int v = 0; v < 4; ++v) {
        // Each ASIC holds 4 dual-line voices (odd = Line 1, even = Line 2)
        const uint32_t a0 = std::max(asic_[0].dcaEnv(v * 2 + 1).current, asic_[0].dcaEnv(v * 2).current);
        const uint32_t a1 = std::max(asic_[1].dcaEnv(v * 2 + 1).current, asic_[1].dcaEnv(v * 2).current);
        lv[static_cast<size_t>(v)]     = std::clamp(static_cast<float>(a0 >> Upd933::kEnvDcaShift) / 511.0f, 0.0f, 1.0f);
        lv[static_cast<size_t>(4 + v)] = std::clamp(static_cast<float>(a1 >> Upd933::kEnvDcaShift) / 511.0f, 0.0f, 1.0f);
    }
    return lv;
}

MultiBoardPool& MultiBoardPool::instance() noexcept {
    static MultiBoardPool pool;
    return pool;
}

MultiBoardPool::~MultiBoardPool() {
    // Never join threads in a static destructor at DLL unload to avoid Windows loader-lock deadlocks.
    stop_.store(true, std::memory_order_release);
    cv_.notify_all();
    size_t i = 0;
    while (i < workers_.size()) {
        if (workers_[i].joinable())
            workers_[i].detach();
        ++i;
    }
}

void MultiBoardPool::acquire() {
    std::lock_guard<std::mutex> lk(lifecycleMtx_);
    if (refCount_++ > 0)
        return;

    stop_.store(false, std::memory_order_release);
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned avail = (hw == 0u) ? 2u : (hw - 1u);
    const unsigned count = std::min<unsigned>(2u, avail);
    workers_.reserve(count);
    unsigned i = 0;
    while (i < count) {
        workers_.emplace_back([this]() { workerLoop(); });
        ++i;
    }
}

void MultiBoardPool::release() noexcept {
    std::lock_guard<std::mutex> lk(lifecycleMtx_);
    if (refCount_ <= 0)
        return;
    --refCount_;
    if (refCount_ > 0)
        return;

    {
        std::lock_guard<std::mutex> wlk(workMtx_);
        stop_.store(true, std::memory_order_release);
    }
    cv_.notify_all();

    size_t i = 0;
    while (i < workers_.size()) {
        if (workers_[i].joinable())
            workers_[i].join();
        ++i;
    }
    workers_.clear();
}

void MultiBoardPool::workerLoop() noexcept {
#if defined(_M_X64) || defined(_M_IX86) || defined(__i386__) || defined(__x86_64__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    uint64_t seenEpoch = 0;
    while (!stop_.load(std::memory_order_acquire)) {
        bool didWork = false;
        size_t s = 0;
        while (s < kMaxSlots) {
            auto& slot = slots_[s];
            ++s;
            if (!slot.active.load(std::memory_order_acquire))
                continue;
            slot.workersInSlot.fetch_add(1, std::memory_order_acq_rel);
            if (slot.active.load(std::memory_order_acquire)) {
                while (true) {
                    const int idx = slot.next.fetch_add(1, std::memory_order_acq_rel);
                    if (idx >= slot.count)
                        break;
                    const auto ui = static_cast<size_t>(idx);
                    slot.boards[ui]->renderFrames(slot.outL[ui], slot.outR[ui], slot.slice);
                    slot.done.fetch_add(1, std::memory_order_acq_rel);
                    didWork = true;
                }
            }
            slot.workersInSlot.fetch_sub(1, std::memory_order_acq_rel);
        }
        if (didWork)
            continue;

        std::unique_lock<std::mutex> lk(workMtx_);
        cv_.wait(lk, [this, seenEpoch]() {
            return stop_.load(std::memory_order_acquire) || workEpoch_ != seenEpoch;
        });
        seenEpoch = workEpoch_;
    }
}

void MultiBoardPool::renderParallel(Cz1Board* primary, float* primL, float* primR,
                                    Cz1Board* const* secBoards, float* const* secL, float* const* secR,
                                    int numSec, int sliceFrames) noexcept {
    Slot* claimed = nullptr;
    if (!stop_.load(std::memory_order_acquire)) {
        size_t s = 0;
        while (s < kMaxSlots) {
            if (!slots_[s].inUse.exchange(true, std::memory_order_acq_rel)) {
                claimed = &slots_[s];
                break;
            }
            ++s;
        }
    }

    if (claimed == nullptr) {
        primary->renderFrames(primL, primR, sliceFrames);
        int i = 0;
        while (i < numSec) {
            secBoards[i]->renderFrames(secL[i], secR[i], sliceFrames);
            ++i;
        }
        return;
    }

    int i = 0;
    while (i < numSec) {
        const auto ui = static_cast<size_t>(i);
        claimed->boards[ui] = secBoards[i];
        claimed->outL[ui] = secL[i];
        claimed->outR[ui] = secR[i];
        ++i;
    }
    claimed->slice = sliceFrames;
    claimed->count = numSec;
    claimed->next.store(0, std::memory_order_relaxed);
    claimed->done.store(0, std::memory_order_relaxed);
    claimed->active.store(true, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lk(workMtx_);
        ++workEpoch_;
    }
    if (numSec > 1)
        cv_.notify_all();
    if (numSec <= 1)
        cv_.notify_one();

    primary->renderFrames(primL, primR, sliceFrames);

    while (true) {
        const int idx = claimed->next.fetch_add(1, std::memory_order_acq_rel);
        if (idx >= numSec)
            break;
        const auto ui = static_cast<size_t>(idx);
        claimed->boards[ui]->renderFrames(claimed->outL[ui], claimed->outR[ui], sliceFrames);
        claimed->done.fetch_add(1, std::memory_order_acq_rel);
    }

    claimed->active.store(false, std::memory_order_release);
    int spins = 0;
    while (claimed->done.load(std::memory_order_acquire) < numSec
           || claimed->workersInSlot.load(std::memory_order_acquire) > 0) {
#if defined(_M_X64) || defined(_M_IX86) || defined(__i386__) || defined(__x86_64__)
        _mm_pause();
#elif defined(__aarch64__)
        __asm__ __volatile__("yield" ::: "memory");
#endif
        if (++spins > 4096)
            std::this_thread::yield();
    }
    claimed->inUse.store(false, std::memory_order_release);
}

Cz1BoardRack::Cz1BoardRack() {
    MultiBoardPool::instance().acquire();
    for (auto& b : boards_)
        b = std::make_unique<Cz1Board>();
    noteOwner_.fill(-1);
}

Cz1BoardRack::~Cz1BoardRack() {
    MultiBoardPool::instance().release();
}

void Cz1BoardRack::wakeSecondaryBoards(int graceFrames) noexcept {
    if (!isReady())
        return;
    for (int b = 1; b < kNumBoards; ++b)
        tailFrames_[static_cast<size_t>(b)] = std::max(tailFrames_[static_cast<size_t>(b)], graceFrames);
}

void Cz1BoardRack::prepare(double hostSampleRate) noexcept {
    hostSampleRate_ = std::max(8000.0, hostSampleRate);
    syncGraceFrames_    = std::max(256, static_cast<int>(hostSampleRate_ * 0.08));
    releaseGraceFrames_ = std::max(512, static_cast<int>(hostSampleRate_ * 0.25));
    chorusTailFrames_   = std::max(256, static_cast<int>(hostSampleRate_ * 0.05));
    pendingKeyOnFrames_ = std::max(128, static_cast<int>(hostSampleRate_ * 0.02));
    for (auto& b : boards_)
        b->prepare(hostSampleRate_);
}

bool Cz1BoardRack::loadRoms(const Cz1RomSet& roms, bool coldBootInitialize) {
    noteOwner_.fill(-1);
    noteAge_.fill(0u);
    heldCount_.fill(0);
    pendingKeyOns_.fill(0);
    pendingDecayFrames_.fill(0);
    tailFrames_.fill(0);
    sustainedBoard_.fill(false);
    sustainDown_ = false;
    rrCursor_ = 0;

    if (!boards_[0]->loadRoms(roms, coldBootInitialize))
        return false;

    const auto initNvram = boards_[0]->saveNvram();
    for (int b = 1; b < kNumBoards; ++b) {
        if (!boards_[static_cast<size_t>(b)]->loadRoms(roms, coldBootInitialize,
                                                       initNvram.data(), initNvram.size())) {
            return false;
        }
    }
    return true;
}

void Cz1BoardRack::selectCartridge(CartridgeSlot slot, const uint8_t* custom16k) {
    for (auto& b : boards_)
        b->selectCartridge(slot, custom16k);
    wakeSecondaryBoards(syncGraceFrames_);
}

void Cz1BoardRack::setSoloMode(bool solo) noexcept {
    if (soloMode_ == solo)
        return;
    soloMode_ = solo;
    if (!soloMode_)
        return;
    // Release any held notes owned by secondary boards so mono solo lives cleanly on Board 0.
    for (size_t n = 17; n <= 113; ++n) {
        if (noteOwner_[n] > 0)
            keyOff(static_cast<uint8_t>(n));
    }
}

void Cz1BoardRack::setPolyLimit(int maxVoices) noexcept {
    polyLimit_ = std::clamp(maxVoices, 1, kMaxVoices);
}

bool Cz1BoardRack::isSecondaryBoardAwake(int idx) const noexcept {
    if (idx <= 0 || idx >= kNumBoards)
        return false;
    const size_t bi = static_cast<size_t>(idx);
    const auto& brd = *boards_[bi];
    return heldCount_[bi] > 0
        || (sustainDown_ && sustainedBoard_[bi])
        || brd.hasPendingInput()
        || brd.hasActiveAudio()
        || tailFrames_[bi] > 0;
}

void Cz1BoardRack::decayPendingKeyOns(int boardIdx, int numFrames) noexcept {
    const size_t bi = static_cast<size_t>(boardIdx);
    if (pendingDecayFrames_[bi] <= 0)
        return;
    pendingDecayFrames_[bi] = std::max(0, pendingDecayFrames_[bi] - numFrames);
    if (pendingDecayFrames_[bi] == 0)
        pendingKeyOns_[bi] = 0;
}

void Cz1BoardRack::updateSecondaryBoardSleep(int boardIdx, int numFrames) noexcept {
    decayPendingKeyOns(boardIdx, numFrames);
    const size_t bi = static_cast<size_t>(boardIdx);
    const auto& brd = *boards_[bi];
    if (heldCount_[bi] > 0 || (sustainDown_ && sustainedBoard_[bi])) {
        tailFrames_[bi] = std::max(tailFrames_[bi], releaseGraceFrames_);
        return;
    }
    if (brd.hasPendingInput()) {
        tailFrames_[bi] = std::max(tailFrames_[bi], syncGraceFrames_);
        return;
    }
    if (brd.hasActiveAudio()) {
        tailFrames_[bi] = std::max(tailFrames_[bi], chorusTailFrames_);
        return;
    }
    tailFrames_[bi] = std::max(0, tailFrames_[bi] - numFrames);
}

void Cz1BoardRack::keyOn(uint8_t midiNote, uint8_t velocity) noexcept {
    if (velocity == 0) {
        keyOff(midiNote);
        return;
    }
    const uint8_t clamped = std::clamp<uint8_t>(midiNote, 17u, 113u);
    const int effLimit = soloMode_ ? 1 : std::clamp(polyLimit_, 1, kMaxVoices);
    const int usableBoards = (effLimit <= 1)
        ? 1
        : std::clamp((effLimit + kVoicesPerBoard - 1) / kVoicesPerBoard, 1, kNumBoards);

    const int prevOwner = noteOwner_[clamped];
    if (prevOwner >= 0 && prevOwner < kNumBoards)
        keyOff(clamped);

    int target = -1;
    if (effLimit <= 1) {
        target = 0;
    } else if (prevOwner >= 0 && prevOwner < usableBoards) {
        target = prevOwner;
    } else {
        int totalHeld = 0;
        for (int b = 0; b < kNumBoards; ++b)
            totalHeld += heldCount_[static_cast<size_t>(b)];
        if (totalHeld >= effLimit) {
            int oldestNote = -1;
            uint64_t oldestAge = UINT64_MAX;
            for (size_t n = 17; n <= 113; ++n) {
                if (noteOwner_[n] >= 0 && noteAge_[n] < oldestAge) {
                    oldestAge = noteAge_[n];
                    oldestNote = static_cast<int>(n);
                }
            }
            if (oldestNote >= 0) {
                const int stolenBoard = noteOwner_[static_cast<size_t>(oldestNote)];
                keyOff(static_cast<uint8_t>(oldestNote));
                if (stolenBoard < usableBoards)
                    target = stolenBoard;
            }
        }
        // Prefer Board 0..N while free capacity exists so Boards 1..2 sleep during <=8 voice play.
        for (int b = 0; target < 0 && b < usableBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            const int busy = std::max(heldCount_[bi], boards_[bi]->activeVoiceCount() + pendingKeyOns_[bi]);
            if (busy < kVoicesPerBoard)
                target = b;
        }
        // When all usable boards are saturated, pick least-busy with round-robin tie-breaking.
        if (target < 0) {
            target = rrCursor_ % usableBoards;
            int minHeld = heldCount_[static_cast<size_t>(target)];
            for (int step = 1; step < usableBoards; ++step) {
                const int cand = (rrCursor_ + step) % usableBoards;
                if (heldCount_[static_cast<size_t>(cand)] < minHeld) {
                    minHeld = heldCount_[static_cast<size_t>(cand)];
                    target = cand;
                }
            }
            rrCursor_ = (target + 1) % usableBoards;
        }
    }

    const size_t ti = static_cast<size_t>(target);
    boards_[ti]->keyOn(clamped, velocity);
    noteOwner_[clamped] = static_cast<int8_t>(target);
    noteAge_[clamped] = ++noteSeq_;
    ++heldCount_[ti];
    ++pendingKeyOns_[ti];
    pendingDecayFrames_[ti] = pendingKeyOnFrames_;
    if (sustainDown_)
        sustainedBoard_[ti] = true;
    if (target > 0)
        tailFrames_[ti] = std::max(tailFrames_[ti], releaseGraceFrames_);
}

void Cz1BoardRack::keyOff(uint8_t midiNote) noexcept {
    const uint8_t clamped = std::clamp<uint8_t>(midiNote, 17u, 113u);
    const int owner = noteOwner_[clamped];
    if (owner < 0 || owner >= kNumBoards)
        return;

    const size_t oi = static_cast<size_t>(owner);
    boards_[oi]->keyOff(clamped);
    noteOwner_[clamped] = -1;
    heldCount_[oi] = std::max(0, heldCount_[oi] - 1);
    if (owner > 0) {
        if (sustainDown_)
            sustainedBoard_[oi] = true;
        tailFrames_[oi] = std::max(tailFrames_[oi], releaseGraceFrames_);
    }
}

void Cz1BoardRack::setPitchBend14(int value14) noexcept {
    for (auto& b : boards_)
        b->setPitchBend14(value14);
}

void Cz1BoardRack::setModWheel7(int value7) noexcept {
    for (auto& b : boards_)
        b->setModWheel7(value7);
}

void Cz1BoardRack::setAftertouch7(int value7) noexcept {
    for (auto& b : boards_)
        b->setAftertouch7(value7);
}

void Cz1BoardRack::setSustainPedal(bool down) noexcept {
    sustainDown_ = down;
    for (int b = 0; b < kNumBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        boards_[bi]->setSustainPedal(down);
        if (down && heldCount_[bi] > 0) {
            sustainedBoard_[bi] = true;
        } else if (!down && sustainedBoard_[bi]) {
            sustainedBoard_[bi] = false;
            if (b > 0)
                tailFrames_[bi] = std::max(tailFrames_[bi], releaseGraceFrames_);
        }
    }
}

void Cz1BoardRack::allNotesOff() noexcept {
    sustainDown_ = false;
    noteOwner_.fill(-1);
    boards_[0]->allNotesOff();
    heldCount_[0] = 0;
    sustainedBoard_[0] = false;
    for (int b = 1; b < kNumBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        const bool wasActive = isSecondaryBoardAwake(b);
        heldCount_[bi] = 0;
        sustainedBoard_[bi] = false;
        if (wasActive) {
            boards_[bi]->allNotesOff();
            tailFrames_[bi] = std::max(tailFrames_[bi], releaseGraceFrames_);
        } else {
            boards_[bi]->setSustainPedal(false);
        }
    }
}

void Cz1BoardRack::allSoundOff() noexcept {
    for (int b = 0; b < kNumBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        const bool wasActive = (b == 0) || isSecondaryBoardAwake(b);
        if (wasActive)
            boards_[bi]->allSoundOff();
        else
            boards_[bi]->setSustainPedal(false);
        heldCount_[bi] = 0;
        pendingKeyOns_[bi] = 0;
        pendingDecayFrames_[bi] = 0;
        sustainedBoard_[bi] = false;
        tailFrames_[bi] = (b > 0 && wasActive) ? syncGraceFrames_ : 0;
    }
    noteOwner_.fill(-1);
    sustainDown_ = false;
}

void Cz1BoardRack::pushMidiBytes(const uint8_t* bytes, size_t len) noexcept {
    if (bytes == nullptr || len == 0)
        return;
    for (auto& b : boards_)
        b->pushMidiBytes(bytes, len);
    wakeSecondaryBoards(syncGraceFrames_);
}

void Cz1BoardRack::popMidiOutBytes(std::vector<uint8_t>& out) noexcept {
    boards_[0]->popMidiOutBytes(out);
    for (int b = 1; b < kNumBoards; ++b)
        boards_[static_cast<size_t>(b)]->discardMidiOutBytes();
}

void Cz1BoardRack::writeInternalRamTone(int slot0to63, const RawCz1Tone& tone) noexcept {
    for (auto& b : boards_)
        b->writeInternalRamTone(slot0to63, tone);
}

void Cz1BoardRack::applyToneViaSysex(const RawCz1Tone& tone) noexcept {
    for (auto& b : boards_)
        b->applyToneViaSysex(tone);
    wakeSecondaryBoards(syncGraceFrames_);
}

bool Cz1BoardRack::loadNvram(const uint8_t* data, size_t len) noexcept {
    bool ok = true;
    for (auto& b : boards_)
        ok = b->loadNvram(data, len) && ok;
    return ok;
}

void Cz1BoardRack::stepNativeSamples(int numNativeSamples) noexcept {
    if (numNativeSamples <= 0 || !isReady())
        return;
    boards_[0]->stepNativeSamples(numNativeSamples);
    const int equivFrames = std::max(1, static_cast<int>(
        static_cast<double>(numNativeSamples) * (hostSampleRate_ / Upd933::kNativeSampleRate)));
    decayPendingKeyOns(0, equivFrames);
    for (int b = 1; b < kNumBoards; ++b) {
        if (!isSecondaryBoardAwake(b))
            continue;
        boards_[static_cast<size_t>(b)]->stepNativeSamples(numNativeSamples);
        boards_[static_cast<size_t>(b)]->discardMidiOutBytes();
        updateSecondaryBoardSleep(b, equivFrames);
    }
}

void Cz1BoardRack::renderFrames(float* outL, float* outR, int numFrames) noexcept {
    if (numFrames <= 0)
        return;
    if (!isReady()) {
        std::fill_n(outL, numFrames, 0.0f);
        std::fill_n(outR, numFrames, 0.0f);
        return;
    }

    std::array<int, kNumBoards - 1> awakeIdx{};
    std::array<Cz1Board*, kNumBoards - 1> secBoards{};
    std::array<float*, kNumBoards - 1> secL{};
    std::array<float*, kNumBoards - 1> secR{};
    int numSec = 0;
    int b = 1;
    while (b < kNumBoards) {
        if (isSecondaryBoardAwake(b)) {
            const auto si = static_cast<size_t>(numSec);
            awakeIdx[si] = b;
            secBoards[si] = boards_[static_cast<size_t>(b)].get();
            secL[si] = mixL_[si].data();
            secR[si] = mixR_[si].data();
            ++numSec;
        }
        ++b;
    }

    if (numSec == 0) {
        boards_[0]->renderFrames(outL, outR, numFrames);
        decayPendingKeyOns(0, numFrames);
        return;
    }

    int offset = 0;
    while (offset < numFrames) {
        const int slice = std::min(kMixChunkFrames, numFrames - offset);
        MultiBoardPool::instance().renderParallel(
            boards_[0].get(), outL + offset, outR + offset,
            secBoards.data(), secL.data(), secR.data(), numSec, slice);
        int si = 0;
        while (si < numSec) {
            const auto usi = static_cast<size_t>(si);
            int i = 0;
            while (i < slice) {
                const auto ui = static_cast<size_t>(i);
                outL[offset + i] += mixL_[usi][ui];
                outR[offset + i] += mixR_[usi][ui];
                ++i;
            }
            ++si;
        }
        offset += slice;
    }

    decayPendingKeyOns(0, numFrames);
    int si = 0;
    while (si < numSec) {
        const int bi = awakeIdx[static_cast<size_t>(si)];
        boards_[static_cast<size_t>(bi)]->discardMidiOutBytes();
        updateSecondaryBoardSleep(bi, numFrames);
        ++si;
    }
}

std::array<float, Cz1BoardRack::kMaxVoices> Cz1BoardRack::voiceLevels() const noexcept {
    std::array<float, kMaxVoices> out{};
    for (int b = 0; b < kNumBoards; ++b) {
        if (b > 0 && !isSecondaryBoardAwake(b))
            continue;
        const auto lv = boards_[static_cast<size_t>(b)]->voiceLevels();
        std::copy(lv.begin(), lv.end(), out.begin() + b * kVoicesPerBoard);
    }
    return out;
}

} // namespace cz1
