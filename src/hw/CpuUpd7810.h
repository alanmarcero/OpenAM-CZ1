// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <functional>

namespace cz1 {

// Clean-room cycle-accurate uPD7810 / uPD7811 (uCOM-87AD) 8/16-bit microprocessor core.
class CpuUpd7810 {
public:
    // PSW flag bits
    static constexpr uint8_t kFlagCY = 0x01;
    static constexpr uint8_t kFlagL0 = 0x04;
    static constexpr uint8_t kFlagL1 = 0x08;
    static constexpr uint8_t kFlagHC = 0x10;
    static constexpr uint8_t kFlagSK = 0x20;
    static constexpr uint8_t kFlagZ  = 0x40;

    // Interrupt Request Register (IRR) bit masks
    static constexpr uint16_t kIntFNMI  = 0x0001;
    static constexpr uint16_t kIntFT0   = 0x0002;
    static constexpr uint16_t kIntFT1   = 0x0004;
    static constexpr uint16_t kIntF1    = 0x0008;
    static constexpr uint16_t kIntF2    = 0x0010;
    static constexpr uint16_t kIntFE0   = 0x0020;
    static constexpr uint16_t kIntFE1   = 0x0040;
    static constexpr uint16_t kIntFEIN  = 0x0080;
    static constexpr uint16_t kIntFAD   = 0x0100;
    static constexpr uint16_t kIntFSR   = 0x0200;
    static constexpr uint16_t kIntFST   = 0x0400;
    static constexpr uint16_t kIntER    = 0x0800;
    static constexpr uint16_t kIntOV    = 0x1000;

    // Interrupt Test Flag (ITF) bit masks
    static constexpr uint16_t kItfAN4   = 0x0001;
    static constexpr uint16_t kItfAN5   = 0x0002;
    static constexpr uint16_t kItfAN6   = 0x0004;
    static constexpr uint16_t kItfAN7   = 0x0008;
    static constexpr uint16_t kItfSB    = 0x0010;

    enum class Port : uint8_t {
        A = 0,
        B = 1,
        C = 2,
        D = 3,
        F = 4,
        T = 5
    };

    enum class IrqLine : uint8_t {
        Nmi = 0,
        Int1 = 1,
        Int2 = 2
    };

    struct State {
        uint16_t pc = 0;
        uint16_t ppc = 0;
        uint16_t sp = 0;
        uint8_t psw = 0;
        uint8_t iff = 0;
        uint8_t iffPending = 0;
        uint8_t halt = 0;

        // Primary registers: VA (V=hi, A=lo), BC (B=hi, C=lo), DE (D=hi, E=lo), HL (H=hi, L=lo), EA
        uint8_t v = 0, a = 0;
        uint8_t b = 0, c = 0;
        uint8_t d = 0, e = 0;
        uint8_t h = 0, l = 0;
        uint16_t ea = 0;

        // Alternate registers
        uint16_t va2 = 0;
        uint16_t bc2 = 0;
        uint16_t de2 = 0;
        uint16_t hl2 = 0;
        uint16_t ea2 = 0;

        // Timers & Event Counter
        uint8_t cnt0 = 0, cnt1 = 0;
        uint8_t tm0 = 0, tm1 = 0;
        uint16_t ecnt = 0, ecpt = 0;
        uint16_t etm0 = 0, etm1 = 0;

        // Mode & Special Function Registers
        uint8_t ma = 0xFF, mb = 0xFF, mc = 0xFF, mcc = 0x00, mm = 0x08, mf = 0xFF, mt = 0x00;
        uint8_t tmm = 0xFF, etmm = 0xFF, eom = 0x00;
        uint8_t sml = 0x00, smh = 0x00;
        uint8_t anm = 0x00, panm = 0xFF;
        uint8_t mkl = 0xFF, mkh = 0xFF, zcm = 0x00;

        // Port latches
        uint8_t paOut = 0, pbOut = 0, pcOut = 0, pdOut = 0, pfOut = 0;
        uint8_t paPullups = 0xFF, pbPullups = 0xFF, pcPullups = 0xFF, pdPullups = 0xFF, pfPullups = 0xFF;

        // ADC result registers CR0..CR3
        std::array<uint8_t, 4> cr{};

        // Serial UART state
        uint8_t txb = 0, rxb = 0;
        uint8_t txd = 1, rxd = 1, sck = 0;
        uint16_t txs = 0, rxs = 0xFFFF;
        uint8_t txcnt = 0, rxcnt = 0, txbuf = 0, edges = 0;

        // Timer pins & prescalers
        uint8_t ti = 0, to = 0, ci = 0;
        uint8_t lv0 = 0, lv1 = 0, co0 = 0, co1 = 0;
        int32_t ovc0 = 0, ovc1 = 0, ovce = 0, ovcf = 0, ovcs = 0;

        // ADC timing state
        uint16_t adcnt = 0;
        uint8_t adtot = 0, tmpcr = 0;
        uint8_t shdone = 0, adout = 0, adin = 0, adrange = 0;

        // Interrupt latches & line states
        uint16_t irr = 0;
        uint16_t itf = 0;
        uint8_t nmiLine = 0;
        uint8_t int1Line = 0;
        uint8_t int2Phys = 1; // inverted physical INT2 state

        // Internal 256-byte RAM mapped at 0xFF00..0xFFFF when MM bit 3 is set
        std::array<uint8_t, 256> iram{};
    };

    using MemReadFn  = std::function<uint8_t(uint16_t addr)>;
    using MemWriteFn = std::function<void(uint16_t addr, uint8_t val)>;
    using PortReadFn = std::function<uint8_t(Port port)>;
    using PortWriteFn = std::function<void(Port port, uint8_t val)>;
    using AdcReadFn  = std::function<uint8_t(uint8_t channel)>;
    using LineWriteFn = std::function<void(int state)>;
    using LineReadFn  = std::function<int()>;

    CpuUpd7810();

    void reset();

    // Execute at least `targetCycles` machine states (1 machine state = 3 XTAL clocks on uPD7810).
    // Returns actual machine states executed.
    int execute(int targetCycles);

    // Execute a single instruction (or 1 state if halted) and return machine states consumed.
    int step();

    void setIrqLine(IrqLine line, bool asserted) noexcept;
    void setSckLine(int state);
    void setCiLine(int state);

    // Fast byte-level UART injection helper (also supports bit-exact RXD/SCK streaming).
    void injectSerialRxByte(uint8_t byte) noexcept;

    State& state() noexcept { return s_; }
    const State& state() const noexcept { return s_; }

    // 16-bit register pair helpers
    uint16_t regVA() const noexcept { return static_cast<uint16_t>((uint16_t(s_.v) << 8) | s_.a); }
    uint16_t regBC() const noexcept { return static_cast<uint16_t>((uint16_t(s_.b) << 8) | s_.c); }
    uint16_t regDE() const noexcept { return static_cast<uint16_t>((uint16_t(s_.d) << 8) | s_.e); }
    uint16_t regHL() const noexcept { return static_cast<uint16_t>((uint16_t(s_.h) << 8) | s_.l); }
    void setRegVA(uint16_t w) noexcept { s_.v = static_cast<uint8_t>(w >> 8); s_.a = static_cast<uint8_t>(w & 0xFF); }
    void setRegBC(uint16_t w) noexcept { s_.b = static_cast<uint8_t>(w >> 8); s_.c = static_cast<uint8_t>(w & 0xFF); }
    void setRegDE(uint16_t w) noexcept { s_.d = static_cast<uint8_t>(w >> 8); s_.e = static_cast<uint8_t>(w & 0xFF); }
    void setRegHL(uint16_t w) noexcept { s_.h = static_cast<uint8_t>(w >> 8); s_.l = static_cast<uint8_t>(w & 0xFF); }

    void setFastMemory(const uint8_t* rom, uint32_t romSize,
                       uint8_t* ram = nullptr, uint16_t ramBase = 0, uint32_t ramSize = 0) noexcept {
        fastRom_ = rom;
        fastRomSize_ = (rom != nullptr) ? romSize : 0u;
        fastRam_ = ram;
        fastRamBase_ = ramBase;
        fastRamSize_ = (ram != nullptr) ? ramSize : 0u;
    }

    uint8_t readMem(uint16_t addr) const {
        if (addr >= 0xFF00u && (s_.mm & 0x08u) != 0u)
            return s_.iram[addr & 0xFFu];
        if (addr < fastRomSize_)
            return fastRom_[addr];
        const uint32_t ramOff = static_cast<uint32_t>(addr) - fastRamBase_;
        if (ramOff < fastRamSize_)
            return fastRam_[ramOff];
        if (onMemRead)
            return onMemRead(addr);
        return 0xFFu;
    }

    void writeMem(uint16_t addr, uint8_t val) {
        if (addr >= 0xFF00u && (s_.mm & 0x08u) != 0u) {
            s_.iram[addr & 0xFFu] = val;
            return;
        }
        const uint32_t ramOff = static_cast<uint32_t>(addr) - fastRamBase_;
        if (ramOff < fastRamSize_) {
            fastRam_[ramOff] = val;
            return;
        }
        if (onMemWrite)
            onMemWrite(addr, val);
    }

    // Bus & peripheral callbacks
    MemReadFn onMemRead;
    MemWriteFn onMemWrite;
    PortReadFn onPortRead;
    PortWriteFn onPortWrite;
    AdcReadFn onAdcRead;
    LineWriteFn onTxdWrite;
    LineReadFn onRxdRead;
    LineWriteFn onToWrite;
    LineWriteFn onCo0Write;
    LineWriteFn onCo1Write;
    std::function<void(uint8_t byte)> onSerialTxByte;

private:
    State s_{};
    const uint8_t* fastRom_ = nullptr;
    uint32_t fastRomSize_ = 0;
    uint8_t* fastRam_ = nullptr;
    uint32_t fastRamBase_ = 0;
    uint32_t fastRamSize_ = 0;

    uint8_t fetch8() {
        const uint8_t v = readMem(s_.pc);
        s_.pc = static_cast<uint16_t>(s_.pc + 1u);
        return v;
    }

    uint16_t fetch16() {
        const uint8_t lo = fetch8();
        const uint8_t hi = fetch8();
        return static_cast<uint16_t>((uint16_t(hi) << 8) | lo);
    }
    uint16_t workingAddr(uint8_t offset) const noexcept {
        return static_cast<uint16_t>((uint16_t(s_.v) << 8) | offset);
    }

    void push8(uint8_t v);
    void push16(uint16_t w);
    uint8_t pop8();
    uint16_t pop16();

    uint8_t& reg8ByIndex(uint8_t idx) noexcept;
    uint8_t readPort(Port p);
    void writePort(Port p, uint8_t data);
    uint8_t readPortC();
    void writePortC(uint8_t data);

    uint8_t readSpecial4C(uint8_t op2);
    void writeSpecial4D(uint8_t op2, uint8_t val);
    bool decodeSpecial64(uint8_t op2, uint8_t& outSfrCode) const noexcept;
    uint8_t readSpecial64(uint8_t sfrCode);
    void writeSpecial64(uint8_t sfrCode, uint8_t val);

    void writeSmh(uint8_t data);
    void writeEom(uint8_t data);
    void writeTxb(uint8_t data);

    void setZ(uint16_t val) noexcept;
    void zhcAdd8(uint8_t after, uint8_t before, uint8_t carry) noexcept;
    void zhcSub8(uint8_t after, uint8_t before, uint8_t carry) noexcept;
    void zhcSubWide(uint32_t after, uint32_t before, uint8_t carry, uint32_t zeroMask) noexcept;
    void zhcAdd16(uint16_t after, uint16_t before, uint8_t carry) noexcept;
    void zhcSub16(uint16_t after, uint16_t before, uint8_t carry) noexcept;

    uint8_t aluOp8(uint8_t opKind, uint8_t lhs, uint8_t rhs, bool& writeBack);
    void aluOp16(uint8_t opKind, uint16_t rhs);

    int execBase(uint8_t op);
    int exec48(uint8_t op2);
    int exec4C(uint8_t op2);
    int exec4D(uint8_t op2);
    int exec60(uint8_t op2);
    int exec64(uint8_t op2);
    int exec70(uint8_t op2);
    int exec74(uint8_t op2);
    int skipInstruction(uint8_t op);

    void handleTimers(int cycles);
    void handleTimer0(int cycles, int clkDiv);
    void handleTimer1(int cycles, int clkDiv);
    void toOutputChange(uint8_t state);
    void co0OutputChange();
    void co1OutputChange();
    void etimerCount();
    void updateSio(int cycles);
    void sioOutput();
    void sioInput();
    void checkInterrupts();
};

} // namespace cz1
