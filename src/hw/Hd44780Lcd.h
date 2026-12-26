// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace cz1 {

// Clean-room HD44780 16x2 character LCD controller supporting 8-bit and 4-bit parallel buses.
class Hd44780Lcd {
public:
    Hd44780Lcd();

    void reset() noexcept;

    void setDataBus(uint8_t db) noexcept { dbOut_ = db; }
    uint8_t readDataBus() const noexcept { return dbReadLatched_; }

    void setPins(bool rs, bool rw, bool enableHigh) noexcept;

    // Extract visible 16x2 ASCII characters (row 0 = [0..15], row 1 = [16..31]).
    void render32(std::array<char, 32>& outChars) const noexcept;
    std::string toString() const {
        std::array<char, 32> c{};
        render32(c);
        return std::string(c.data(), 16) + "\n" + std::string(c.data() + 16, 16);
    }

    int cursorPos32() const noexcept;
    bool cursorVisible() const noexcept { return displayOn_ && cursorOn_; }
    bool cursorBlink() const noexcept { return displayOn_ && blinkOn_; }
    uint32_t revision() const noexcept { return revision_; }

    const std::array<uint8_t, 128>& ddram() const noexcept { return ddram_; }
    const std::array<uint8_t, 64>& cgram() const noexcept { return cgram_; }

private:
    void execWrite(bool rs, uint8_t val) noexcept;
    uint8_t execRead(bool rs) noexcept;
    void stepAddress() noexcept;

    std::array<uint8_t, 128> ddram_{};
    std::array<uint8_t, 64> cgram_{};

    uint8_t dbOut_ = 0xFF;
    uint8_t dbReadLatched_ = 0x00;
    bool rs_ = false;
    bool rw_ = false;
    bool enable_ = false;

    bool eightBitMode_ = true;
    bool nibblePhase_ = false;
    uint8_t highNibble_ = 0;

    bool inCgram_ = false;
    uint8_t addr_ = 0;
    int8_t addrStep_ = 1;
    bool displayOn_ = false;
    bool cursorOn_ = false;
    bool blinkOn_ = false;
    uint32_t revision_ = 1;
};

} // namespace cz1
