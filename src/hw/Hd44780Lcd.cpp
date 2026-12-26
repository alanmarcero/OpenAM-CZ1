// SPDX-License-Identifier: MPL-2.0
#include "hw/Hd44780Lcd.h"

namespace cz1 {

Hd44780Lcd::Hd44780Lcd() {
    reset();
}

void Hd44780Lcd::reset() noexcept {
    ddram_.fill(0x20);
    cgram_.fill(0x00);
    dbOut_ = 0xFF;
    dbReadLatched_ = 0x00;
    rs_ = false;
    rw_ = false;
    enable_ = false;
    eightBitMode_ = true;
    nibblePhase_ = false;
    highNibble_ = 0;
    inCgram_ = false;
    addr_ = 0;
    addrStep_ = 1;
    displayOn_ = false;
    cursorOn_ = false;
    blinkOn_ = false;
    ++revision_;
}

void Hd44780Lcd::setPins(bool rs, bool rw, bool enableHigh) noexcept {
    const bool rising  = (!enable_ && enableHigh);
    const bool falling = (enable_ && !enableHigh);
    rs_ = rs;
    rw_ = rw;
    enable_ = enableHigh;

    if (rising && rw_) {
        const uint8_t full = execRead(rs_);
        if (eightBitMode_) {
            dbReadLatched_ = full;
        } else {
            dbReadLatched_ = nibblePhase_ ? static_cast<uint8_t>(full << 4)
                                          : static_cast<uint8_t>(full & 0xF0);
            nibblePhase_ = !nibblePhase_;
        }
        return;
    }

    if (falling && !rw_) {
        if (eightBitMode_) {
            execWrite(rs_, dbOut_);
            return;
        }
        if (!nibblePhase_) {
            highNibble_ = static_cast<uint8_t>(dbOut_ & 0xF0);
            nibblePhase_ = true;
            return;
        }
        nibblePhase_ = false;
        execWrite(rs_, static_cast<uint8_t>(highNibble_ | ((dbOut_ >> 4) & 0x0F)));
    }
}

uint8_t Hd44780Lcd::execRead(bool rs) noexcept {
    if (!rs)
        return static_cast<uint8_t>(addr_ & 0x7Fu); // busy flag = 0 (ready)
    const uint8_t v = inCgram_ ? cgram_[addr_ & 0x3Fu] : ddram_[addr_ & 0x7Fu];
    stepAddress();
    return v;
}

void Hd44780Lcd::stepAddress() noexcept {
    if (inCgram_) {
        addr_ = static_cast<uint8_t>((addr_ + addrStep_) & 0x3Fu);
        return;
    }
    addr_ = static_cast<uint8_t>((addr_ + addrStep_) & 0x7Fu);
}

void Hd44780Lcd::execWrite(bool rs, uint8_t val) noexcept {
    if (rs) {
        if (inCgram_)
            cgram_[addr_ & 0x3Fu] = val;
        else
            ddram_[addr_ & 0x7Fu] = val;
        stepAddress();
        ++revision_;
        return;
    }

    if (val & 0x80u) { // Set DDRAM address
        inCgram_ = false;
        addr_ = static_cast<uint8_t>(val & 0x7Fu);
        ++revision_;
        return;
    }
    if (val & 0x40u) { // Set CGRAM address
        inCgram_ = true;
        addr_ = static_cast<uint8_t>(val & 0x3Fu);
        return;
    }
    if (val & 0x20u) { // Function set
        const bool next8 = (val & 0x10u) != 0;
        if (next8 != eightBitMode_) {
            eightBitMode_ = next8;
            nibblePhase_ = false;
        }
        return;
    }
    if (val & 0x10u) { // Cursor / display shift
        if ((val & 0x08u) == 0)
            addr_ = static_cast<uint8_t>((addr_ + ((val & 0x04u) ? 1 : -1)) & 0x7Fu);
        ++revision_;
        return;
    }
    if (val & 0x08u) { // Display on/off control
        displayOn_ = (val & 0x04u) != 0;
        cursorOn_  = (val & 0x02u) != 0;
        blinkOn_   = (val & 0x01u) != 0;
        ++revision_;
        return;
    }
    if (val & 0x04u) { // Entry mode set
        addrStep_ = (val & 0x02u) ? 1 : -1;
        return;
    }
    if (val & 0x02u) { // Return home
        inCgram_ = false;
        addr_ = 0;
        ++revision_;
        return;
    }
    if (val & 0x01u) { // Clear display
        ddram_.fill(0x20);
        inCgram_ = false;
        addr_ = 0;
        addrStep_ = 1;
        ++revision_;
    }
}

void Hd44780Lcd::render32(std::array<char, 32>& outChars) const noexcept {
    if (!displayOn_) {
        outChars.fill(' ');
        return;
    }
    auto mapChar = [](uint8_t c) noexcept -> char {
        if (c >= 0x20 && c <= 0x7D)
            return static_cast<char>(c);
        if (c == 0x7E)
            return '>';
        if (c == 0x7F)
            return '<';
        if (c < 8)
            return '*';
        return ' ';
    };
    for (size_t i = 0; i < 16; ++i) {
        outChars[i]      = mapChar(ddram_[i]);
        outChars[16 + i] = mapChar(ddram_[0x40 + i]);
    }
}

int Hd44780Lcd::cursorPos32() const noexcept {
    if (inCgram_)
        return -1;
    if (addr_ < 16)
        return static_cast<int>(addr_);
    if (addr_ >= 0x40 && addr_ < 0x50)
        return 16 + static_cast<int>(addr_ - 0x40);
    return -1;
}

} // namespace cz1
